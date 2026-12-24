#include "board.h"

#include <math.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_touch_cst9217.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "board";
static i2c_master_bus_handle_t s_i2c_bus;

esp_err_t board_i2c_init(void)
{
    if (s_i2c_bus) return ESP_OK;
    i2c_master_bus_config_t cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_i2c_bus);
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_i2c_bus;
}

esp_err_t board_display_init(esp_lcd_panel_handle_t *out_panel,
                             esp_lcd_panel_io_handle_t *out_io,
                             esp_lcd_touch_handle_t *out_touch)
{
    ESP_ERROR_CHECK(board_i2c_init());

    // ---- AMOLED panel over QSPI ----
    spi_bus_config_t buscfg = CO5300_PANEL_BUS_QSPI_CONFIG(
        BOARD_LCD_QSPI_CLK,
        BOARD_LCD_QSPI_DATA0, BOARD_LCD_QSPI_DATA1,
        BOARD_LCD_QSPI_DATA2, BOARD_LCD_QSPI_DATA3,
        BOARD_LCD_HRES * BOARD_LCD_VRES * 2);
    ESP_ERROR_CHECK(spi_bus_initialize(BOARD_LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_config =
        CO5300_PANEL_IO_QSPI_CONFIG(BOARD_LCD_CS, NULL, NULL);
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_LCD_HOST, &io_config, &io));

    co5300_vendor_config_t vendor_config = {
        .flags = {
            .use_qspi_interface = 1,
        },
    };
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = BOARD_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor_config,
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(io, &panel_config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    // The 466x466 CO5300 module in this case has a 6 px column offset;
    // Waveshare's BSP sets exactly this gap.
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 6, 0));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    // ---- Touch (CST9217 on the shared I2C bus) ----
    esp_lcd_panel_io_handle_t touch_io = NULL;
    esp_lcd_panel_io_i2c_config_t touch_io_config = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
    touch_io_config.scl_speed_hz = 400000; // CST9217 macro leaves it 0; IDF 5.5 requires a real speed (matches AXP2101 on same bus)
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(s_i2c_bus, &touch_io_config, &touch_io));

    esp_lcd_touch_config_t touch_config = {
        .x_max = BOARD_LCD_HRES,
        .y_max = BOARD_LCD_VRES,
        .rst_gpio_num = BOARD_TOUCH_RST,
        .int_gpio_num = BOARD_TOUCH_INT,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    esp_lcd_touch_handle_t touch = NULL;
    ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_cst9217(touch_io, &touch_config, &touch));

    *out_panel = panel;
    *out_io = io;
    *out_touch = touch;
    ESP_LOGI(TAG, "display + touch ready");
    return ESP_OK;
}

// ---- AXP2101 battery gauge (register 0xA4 = battery percentage) ----
int board_battery_percent(void)
{
    if (!s_i2c_bus) return -1;
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_AXP2101_ADDR,
        .scl_speed_hz = 400000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &dev) != ESP_OK) return -1;
    uint8_t reg = 0xA4, value = 0;
    esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, &value, 1, 100);
    i2c_master_bus_rm_device(dev);
    if (err != ESP_OK || value > 100) return -1;
    return value;
}

// ---- QMI8658 accelerometer (accel output starts at reg 0x35, little-endian) ----
// The chip powers up with its sensors DISABLED (CTRL7 = 0) and address
// auto-increment off, so it must be configured before the first read:
// CTRL1 (0x02) = 0x60 auto-increment on, CTRL2 (0x03) = 0x15 selects
// +/-4 g full scale (8192 LSB/g, matching the scale below) at ODR code 5,
// CTRL7 (0x08) = 0x01 enables the accelerometer only. Values per the
// QMI8658 datasheet register map; same sequence as known-good drivers.
static esp_err_t qmi8658_init(i2c_master_dev_handle_t dev)
{
    static const uint8_t cfg[][2] = {
        {0x08, 0x00}, // CTRL7: sensors off while configuring
        {0x02, 0x60}, // CTRL1: address auto-increment on
        {0x03, 0x15}, // CTRL2: accel +/-4 g, ODR code 5
        {0x08, 0x01}, // CTRL7: accelerometer on
    };
    for (size_t i = 0; i < sizeof(cfg) / sizeof(cfg[0]); i++) {
        esp_err_t err = i2c_master_transmit(dev, cfg[i], 2, 100);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

esp_err_t board_imu_accel(float *x, float *y, float *z)
{
    if (!s_i2c_bus) return ESP_FAIL;
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_QMI8658_ADDR,
        .scl_speed_hz = 400000,
    };
    i2c_master_dev_handle_t dev = NULL;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &dev), TAG, "imu add");
    static bool imu_ready;
    if (!imu_ready) {
        esp_err_t ierr = qmi8658_init(dev);
        if (ierr != ESP_OK) {
            i2c_master_bus_rm_device(dev);
            return ierr;
        }
        imu_ready = true;
    }
    uint8_t reg = 0x35;
    uint8_t raw[6] = {0};
    esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, raw, sizeof(raw), 100);
    i2c_master_bus_rm_device(dev);
    if (err != ESP_OK) return err;
    int16_t ax = (int16_t)(raw[1] << 8 | raw[0]);
    int16_t ay = (int16_t)(raw[3] << 8 | raw[2]);
    int16_t az = (int16_t)(raw[5] << 8 | raw[4]);
    // Full scale +/-4 g = 8192 LSB/g (set in qmi8658_init above).
    *x = ax / 8192.0f * 1000.0f;
    *y = ay / 8192.0f * 1000.0f;
    *z = az / 8192.0f * 1000.0f;
    return ESP_OK;
}

bool board_ptt_pressed(void)
{
    static bool configured;
    if (!configured) {
        gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << BOARD_PTT_GPIO,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&cfg);
        configured = true;
    }
    return gpio_get_level(BOARD_PTT_GPIO) == 0;
}
