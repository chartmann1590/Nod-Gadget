#include "board.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_touch_cst9217.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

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

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_panel_io;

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
        // No INT pin on purpose: with one set, esp_lvgl_port only reads touch
        // on an interrupt. The CST9217 driver is meant to be polled.
        .int_gpio_num = GPIO_NUM_NC,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            // The touch panel is mounted rotated 180 degrees from the display
            // (Waveshare's BSP for this board mirrors both axes too).
            .swap_xy = 0,
            .mirror_x = 1,
            .mirror_y = 1,
        },
    };
    esp_lcd_touch_handle_t touch = NULL;
    ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_cst9217(touch_io, &touch_config, &touch));

    s_panel = panel;
    s_panel_io = io;
    *out_panel = panel;
    *out_io = io;
    *out_touch = touch;
    ESP_LOGI(TAG, "display + touch ready");
    return ESP_OK;
}

// The panel driver's own sleep also cuts the chip off completely, and coming back
// from that takes most of a second. This is the ordinary sleep.
static int64_t s_panel_slept, s_panel_woke;

static void panel_command(int cmd) { esp_lcd_panel_io_tx_param(s_panel_io, 0x02 << 24 | cmd << 8, NULL, 0); }

static void wait_since(int64_t when, int ms)
{
    int64_t left = when + ms * 1000 - esp_timer_get_time();
    if (left > 0) vTaskDelay(pdMS_TO_TICKS(left / 1000 + 1));
}

void board_screen_sleep(void)
{
    esp_lcd_panel_disp_on_off(s_panel, false);
    wait_since(s_panel_woke, 120);
    panel_command(LCD_CMD_SLPIN);
    s_panel_slept = esp_timer_get_time();
}

void board_screen_wake(void)
{
    wait_since(s_panel_slept, 120);
    panel_command(LCD_CMD_SLPOUT);
    s_panel_woke = esp_timer_get_time();
    vTaskDelay(pdMS_TO_TICKS(10));
}

void board_screen_show(void)
{
    wait_since(s_panel_woke, 120);
    esp_lcd_panel_disp_on_off(s_panel, true);
}

// Called with the screen's lock held, so never by two tasks at once.
void board_power_save(bool on)
{
    static esp_pm_lock_handle_t speed, awake;
    static bool saving;
    if (!speed) {
        ESP_ERROR_CHECK(esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "screen", &speed));
        ESP_ERROR_CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "screen", &awake));
        esp_pm_lock_acquire(speed);
        esp_pm_lock_acquire(awake);
        esp_pm_config_t cfg = {.max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, .min_freq_mhz = 40, .light_sleep_enable = true};
        ESP_ERROR_CHECK(esp_pm_configure(&cfg));
    }
    if (on == saving) return;
    saving = on;
    if (on) {
        esp_pm_lock_release(speed);
        esp_pm_lock_release(awake);
    } else {
        esp_pm_lock_acquire(speed);
        esp_pm_lock_acquire(awake);
    }
}

// ---- AXP2101 power chip: battery gauge and PWR key ----
static bool axp_xfer(const uint8_t *tx, size_t tx_len, uint8_t *rx)
{
    static i2c_master_dev_handle_t dev;
    if (!dev) {
        i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = BOARD_AXP2101_ADDR,
            .scl_speed_hz = 400000,
        };
        if (!s_i2c_bus || i2c_master_bus_add_device(s_i2c_bus, &cfg, &dev) != ESP_OK) return false;
    }
    return (rx ? i2c_master_transmit_receive(dev, tx, tx_len, rx, 1, 100)
               : i2c_master_transmit(dev, tx, tx_len, 100)) == ESP_OK;
}

int board_battery_percent(void)
{
    uint8_t value;
    return axp_xfer((uint8_t[]){0xA4}, 1, &value) && value <= 100 ? value : -1;
}

static void axp_set_field(uint8_t reg, uint8_t mask, uint8_t value)
{
    uint8_t v;
    if (axp_xfer(&reg, 1, &v)) axp_xfer((uint8_t[]){reg, (v & ~mask) | value}, 2, NULL);
}

static void axp_set_bit(uint8_t reg, uint8_t bit, bool on)
{
    uint8_t v;
    if (axp_xfer(&reg, 1, &v)) axp_xfer((uint8_t[]){reg, on ? v | bit : v & ~bit}, 2, NULL);
}

int board_battery_mv(void)
{
    uint8_t high, low;
    if (!axp_xfer((uint8_t[]){0x34}, 1, &high) || !axp_xfer((uint8_t[]){0x35}, 1, &low)) return 0;
    return (high & 0x3F) << 8 | low;
}

void board_power_dump(void)
{
    static const uint8_t regs[] = {0x00, 0x01, 0x14, 0x15, 0x16, 0x18, 0x30, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B,
                                   0x50, 0x61, 0x62, 0x63, 0x64, 0x48, 0x49, 0x4A, 0xA2, 0xA4};
    axp_set_bit(0x30, 0x0C, true); // also measure USB (38, 39) and system (3A, 3B) voltage
    vTaskDelay(pdMS_TO_TICKS(100));
    for (int i = 0; i < sizeof(regs); i++) {
        uint8_t v = 0;
        bool ok = axp_xfer(&regs[i], 1, &v);
        ESP_LOGI(TAG, "power chip %02X = %02X%s", regs[i], v, ok ? "" : " (no answer)");
    }
}

// Saving power upsets the USB port, and with a cable in there is no need to.
bool board_usb_power(void)
{
    uint8_t status;
    return axp_xfer((uint8_t[]){0x00}, 1, &status) && status & 0x20;
}

bool board_usb_weak(void)
{
    uint8_t usb, limited;
    return axp_xfer((uint8_t[]){0x00}, 1, &usb) && usb & 0x20 && axp_xfer((uint8_t[]){0x01}, 1, &limited) && limited & 0x08;
}

bool board_charging(void)
{
    uint8_t status;
    return axp_xfer((uint8_t[]){0x01}, 1, &status) && ((status >> 5) & 3) == 1;
}

// The top button goes to this chip, which latches presses and releases in
// register 0x49. Left alone it also cuts the power on a long hold.
#define TOP_PRESS 0x02
#define TOP_RELEASE 0x01


void board_top_init(void)
{
    axp_set_bit(0x41, TOP_PRESS, true);
    axp_set_bit(0x41, TOP_RELEASE, true);
    axp_xfer((uint8_t[]){0x49, TOP_PRESS | TOP_RELEASE}, 2, NULL); // forget the press that turned us on
    // The top button only wakes and talks. Without this a long message would
    // switch the gadget off; the bottom button is the way to do that.
    axp_set_bit(0x22, 0x02, false); // off after a few seconds
    axp_set_bit(0x10, 0x04, false); // off after 16 s

    // Charging as in Waveshare's example for this board. The chip starts at
    // 200 mA and stops at 4.1 V, which never fills the battery.
    axp_set_field(0x62, 0x1F, 0x0A); // 400 mA
    axp_set_field(0x64, 0x07, 0x03); // 4.2 V
}

bool board_top_pressed(void)
{
    static bool down, tap;
    uint8_t v;
    if (tap) return tap = down = false;
    if (!axp_xfer((uint8_t[]){0x49}, 1, &v) || !(v &= TOP_PRESS | TOP_RELEASE)) return down;
    axp_xfer((uint8_t[]){0x49, v}, 2, NULL); // write 1 to clear
    if (v == (TOP_PRESS | TOP_RELEASE)) { // both since the last look: a quick tap
        tap = !down;
        return down = true;
    }
    return down = v == TOP_PRESS;
}

void board_power_off(void)
{
    uint8_t v;
    if (axp_xfer((uint8_t[]){0x10}, 1, &v)) axp_xfer((uint8_t[]){0x10, v | 0x01}, 2, NULL);
}

bool board_bottom_pressed(void)
{
    static bool configured;
    if (!configured) {
        gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << BOARD_BOTTOM_GPIO,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&cfg);
        configured = true;
    }
    return gpio_get_level(BOARD_BOTTOM_GPIO) == 0;
}
