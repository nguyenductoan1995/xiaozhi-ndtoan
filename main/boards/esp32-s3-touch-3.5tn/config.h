#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>
#include <driver/spi_master.h>

#define AUDIO_INPUT_SAMPLE_RATE 24000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

// Audio I2S pins - match board pinout
#define AUDIO_I2S_GPIO_MCLK GPIO_NUM_NC
#define AUDIO_I2S_GPIO_WS GPIO_NUM_2
#define AUDIO_I2S_GPIO_BCLK GPIO_NUM_42
#define AUDIO_I2S_GPIO_DIN GPIO_NUM_NC
#define AUDIO_I2S_GPIO_DOUT GPIO_NUM_41

#define AUDIO_CODEC_PA_PIN      GPIO_NUM_NC
#define AUDIO_CODEC_I2C_SDA_PIN GPIO_NUM_NC
#define AUDIO_CODEC_I2C_SCL_PIN GPIO_NUM_NC
#define AUDIO_CODEC_ES8311_ADDR ES8311_CODEC_DEFAULT_ADDR

#define BUILTIN_LED_GPIO        GPIO_NUM_NC
#define BOOT_BUTTON_GPIO        GPIO_NUM_0
#define VOLUME_UP_BUTTON_GPIO   GPIO_NUM_NC
#define VOLUME_DOWN_BUTTON_GPIO GPIO_NUM_NC

// Display QSPI pins
#define DISPLAY_SPI_MODE        0
#define DISPLAY_CS_PIN          GPIO_NUM_45  // TFT_CS
#define DISPLAY_CLK_PIN         GPIO_NUM_47  // TFT_SCK
#define DISPLAY_DATA0_PIN       GPIO_NUM_21 // TFT_SDA0
#define DISPLAY_DATA1_PIN       GPIO_NUM_48 // TFT_SDA1
#define DISPLAY_DATA2_PIN       GPIO_NUM_40 // TFT_SDA2
#define DISPLAY_DATA3_PIN       GPIO_NUM_39 // TFT_SDA3

#define DISPLAY_RST_PIN         GPIO_NUM_NC  // TFT_RST not used
#define DISPLAY_TE_PIN          GPIO_NUM_38 // TFT_TE (Tear Effect)
#define DISPLAY_DC_PIN          GPIO_NUM_8  // DC pin (shared with touch SCL)

#define DISPLAY_WIDTH           320
#define DISPLAY_HEIGHT          480
#define DISPLAY_TRANS_SIZE      (DISPLAY_WIDTH * 10)

#define DISPLAY_MIRROR_X        false
#define DISPLAY_MIRROR_Y        false
#define DISPLAY_SWAP_XY         false
#define DISPLAY_RGB_ORDER       LCD_RGB_ELEMENT_ORDER_RGB
#define DISPLAY_INVERT_COLOR    false

#define DISPLAY_OFFSET_X        0
#define DISPLAY_OFFSET_Y        0

#define LV_DISPLAY_ROTATION LV_DISPLAY_ROTATION_0

// Backlight pin
#define DISPLAY_BACKLIGHT_PIN   GPIO_NUM_1   // TFT_BLK
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false

#define PMIC_ENABLE 0
#define TOUCH_ENABLE 1

// Touch screen pins
#define TOUCH_I2C_SCL_PIN       GPIO_NUM_8   // TOUCH_SCL (shared with DISPLAY_DC_PIN)
#define TOUCH_I2C_SDA_PIN       GPIO_NUM_4   // TOUCH_SDA
// NOTE: For this JC3248W535EN/AXS15231B touch panel, the reference demo uses no INT/RST pins (both = -1).
// If INT is set to a floating GPIO, LVGL port may enable interrupt/event mode and create phantom touches.
#define TOUCH_INT_PIN           GPIO_NUM_NC  // TOUCH_INT (not used)
#define TOUCH_RST_PIN           GPIO_NUM_NC  // TOUCH_RST (not used)

// SD Card pins (if available)
#define SD_MMC_CLK_PIN          GPIO_NUM_12  // SD_MMC_CLK
#define SD_MMC_CMD_PIN          GPIO_NUM_11  // SD_MMC_CMD
#define SD_MMC_D0_PIN           GPIO_NUM_13  // SD_MMC_D0

// SD card mount configuration (VFS FAT)
// This board exposes SDMMC pins; enable SDMMC mount by default.
#ifndef SDCARD_MOUNT_POINT
#define SDCARD_MOUNT_POINT              "/sdcard"
#endif
#ifndef SDCARD_SDMMC_ENABLED
#define SDCARD_SDMMC_ENABLED            1
#endif
#ifndef SDCARD_SDSPI_ENABLED
#define SDCARD_SDSPI_ENABLED            0
#endif
#ifndef SDCARD_SDMMC_BUS_WIDTH
#define SDCARD_SDMMC_BUS_WIDTH          1
#endif
#ifndef SDCARD_SDMMC_CLK_PIN
#define SDCARD_SDMMC_CLK_PIN            SD_MMC_CLK_PIN
#endif
#ifndef SDCARD_SDMMC_CMD_PIN
#define SDCARD_SDMMC_CMD_PIN            SD_MMC_CMD_PIN
#endif
#ifndef SDCARD_SDMMC_D0_PIN
#define SDCARD_SDMMC_D0_PIN             SD_MMC_D0_PIN
#endif

// Battery ADC pin
#define BAT_ADC_PIN             GPIO_NUM_5   // BAT_ADC_PIN
#define BATTERY_ADC_CHANNEL     ADC_CHANNEL_4  // GPIO 5 on ESP32-S3 maps to ADC1_CHANNEL_4
#define FULL_BATTERY_VOLTAGE    4100  // mV
#define EMPTY_BATTERY_VOLTAGE   3200  // mV

#define THEME_DEFAULT "dark"

// Camera pins - Not configured
#define CAM_PIN_PWDN    GPIO_NUM_NC
#define CAM_PIN_RESET   GPIO_NUM_NC
#define CAM_PIN_VSYNC   GPIO_NUM_NC
#define CAM_PIN_HREF    GPIO_NUM_NC
#define CAM_PIN_PCLK    GPIO_NUM_NC
#define CAM_PIN_XCLK    GPIO_NUM_NC
#define CAM_PIN_SIOD    GPIO_NUM_NC
#define CAM_PIN_SIOC    GPIO_NUM_NC
#define CAM_PIN_D0      GPIO_NUM_NC
#define CAM_PIN_D1      GPIO_NUM_NC
#define CAM_PIN_D2      GPIO_NUM_NC
#define CAM_PIN_D3      GPIO_NUM_NC
#define CAM_PIN_D4      GPIO_NUM_NC
#define CAM_PIN_D5      GPIO_NUM_NC
#define CAM_PIN_D6      GPIO_NUM_NC
#define CAM_PIN_D7      GPIO_NUM_NC


#endif // _BOARD_CONFIG_H_
