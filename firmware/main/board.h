#pragma once
// Board support for the Waveshare ESP32-S3-Touch-AMOLED-1.75C.
//
// PIN CHECK DONE 2026-12-23 (see docs/PIN-CHECK.md): every value below was
// verified against Waveshare's official BSP for this exact board
// (waveshare/esp32_s3_touch_amoled_1_75c, Waveshare-ESP32-components repo)
// and the official schematic PDF. The reset and I2S pins originally here
// were the non-C 1.75 board's and have been corrected. Nothing in the rest
// of the firmware hard-codes a pin.

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"

#define BOARD_LCD_HRES 466
#define BOARD_LCD_VRES 466

// QSPI AMOLED (CO5300)
#define BOARD_LCD_QSPI_CLK GPIO_NUM_38
#define BOARD_LCD_QSPI_DATA0 GPIO_NUM_4
#define BOARD_LCD_QSPI_DATA1 GPIO_NUM_5
#define BOARD_LCD_QSPI_DATA2 GPIO_NUM_6
#define BOARD_LCD_QSPI_DATA3 GPIO_NUM_7
#define BOARD_LCD_CS GPIO_NUM_12
#define BOARD_LCD_RST GPIO_NUM_1
#define BOARD_LCD_HOST SPI2_HOST
// LCD TE (tearing effect) is on GPIO_NUM_13; not used by this build.

// Shared I2C bus: touch (CST9217), codec (ES8311), PMU (AXP2101), IMU (QMI8658)
#define BOARD_I2C_PORT I2C_NUM_0
#define BOARD_I2C_SDA GPIO_NUM_15
#define BOARD_I2C_SCL GPIO_NUM_14
#define BOARD_TOUCH_INT GPIO_NUM_11
#define BOARD_TOUCH_RST GPIO_NUM_2

// I2S audio, shared bus: ES8311 = speaker DAC, ES7210 = microphone ADC
#define BOARD_I2S_PORT I2S_NUM_0
#define BOARD_I2S_MCLK GPIO_NUM_16
#define BOARD_I2S_BCLK GPIO_NUM_9
#define BOARD_I2S_WS GPIO_NUM_45
#define BOARD_I2S_DOUT GPIO_NUM_8  // ESP32 out -> ES8311 (speaker)
#define BOARD_I2S_DIN GPIO_NUM_10  // ES7210 out -> ESP32 in (dual mics)
#define BOARD_PA_PIN GPIO_NUM_46
// QMI8658 INT1 is on GPIO_NUM_21; the firmware polls the IMU, no IRQ used.
// The PWR side button goes to the AXP2101 (PWRON), not to an ESP32 GPIO;
// BOOT (GPIO0, below) is the only button wired to the ESP32.

// Push-to-talk side button (BOOT button doubles as PTT in this build)
#define BOARD_PTT_GPIO GPIO_NUM_0

#define BOARD_AXP2101_ADDR 0x34
#define BOARD_QMI8658_ADDR 0x6B

// Initialise the shared I2C bus (call once, before display/touch/audio).
esp_err_t board_i2c_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);

// Initialise the CO5300 panel + CST9217 touch; returns handles for LVGL port.
esp_err_t board_display_init(esp_lcd_panel_handle_t *out_panel,
                             esp_lcd_panel_io_handle_t *out_io,
                             esp_lcd_touch_handle_t *out_touch);

// Battery percentage 0..100 from the AXP2101, or -1 when unavailable.
int board_battery_percent(void);

// Read QMI8658 accelerometer (mg). Returns ESP_OK on success.
esp_err_t board_imu_accel(float *x, float *y, float *z);

// True while the PTT side button is held.
bool board_ptt_pressed(void);
