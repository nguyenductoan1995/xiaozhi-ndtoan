#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include "lvgl.h"

#define AUDIO_INPUT_SAMPLE_RATE 24000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

// Audio I2S pins mapped from DEMO_MP3
#define AUDIO_I2S_GPIO_MCLK GPIO_NUM_NC  // MCK not used in DEMO_MP3
#define AUDIO_I2S_GPIO_WS GPIO_NUM_2     // LRCK from DEMO_MP3 (AUDIO_I2S_LRCK_IO)
#define AUDIO_I2S_GPIO_BCLK GPIO_NUM_42 // BCK from DEMO_MP3 (AUDIO_I2S_BCK_IO)
#define AUDIO_I2S_GPIO_DIN GPIO_NUM_41   // DO from DEMO_MP3 (AUDIO_I2S_DO_IO)
#define AUDIO_I2S_GPIO_DOUT GPIO_NUM_41  // Same as DIN for output

#define AUDIO_CODEC_PA_PIN      GPIO_NUM_NC
#define AUDIO_CODEC_I2C_SDA_PIN GPIO_NUM_NC  // Touch SDA from DEMO_MP3
#define AUDIO_CODEC_I2C_SCL_PIN GPIO_NUM_NC  // Touch SCL from DEMO_MP3
#define AUDIO_CODEC_ES8311_ADDR ES8311_CODEC_DEFAULT_ADDR

#define BUILTIN_LED_GPIO        GPIO_NUM_NC
#define BOOT_BUTTON_GPIO        GPIO_NUM_0
#define VOLUME_UP_BUTTON_GPIO   GPIO_NUM_NC
#define VOLUME_DOWN_BUTTON_GPIO GPIO_NUM_NC

// Display QSPI pins mapped from DEMO_MP3
#define DISPLAY_SPI_MODE        0
#define DISPLAY_CS_PIN          GPIO_NUM_45  // TFT_CS from DEMO_MP3
#define DISPLAY_CLK_PIN         GPIO_NUM_47 // TFT_SCK from DEMO_MP3
#define DISPLAY_DATA0_PIN       GPIO_NUM_21 // TFT_SDA0 from DEMO_MP3
#define DISPLAY_DATA1_PIN       GPIO_NUM_48 // TFT_SDA1 from DEMO_MP3
#define DISPLAY_DATA2_PIN       GPIO_NUM_40 // TFT_SDA2 from DEMO_MP3
#define DISPLAY_DATA3_PIN       GPIO_NUM_39 // TFT_SDA3 from DEMO_MP3

#define DISPLAY_RST_PIN         GPIO_NUM_NC  // TFT_RST = -1 in DEMO_MP3
#define DISPLAY_TE_PIN           GPIO_NUM_38 // TFT_TE from DEMO_MP3



#define DISPLAY_WIDTH           480
#define DISPLAY_HEIGHT          320
#define DISPLAY_TRANS_SIZE      (DISPLAY_WIDTH * 10)

#define DISPLAY_MIRROR_X        false
#define DISPLAY_MIRROR_Y        false
#define DISPLAY_SWAP_XY         false
#define DISPLAY_RGB_ORDER       LCD_RGB_ELEMENT_ORDER_RGB
#define DISPLAY_INVERT_COLOR    false

#define DISPLAY_OFFSET_X        0
#define DISPLAY_OFFSET_Y        0

#define LV_DISPLAY_ROTATION LV_DISPLAY_ROTATION_90

// Backlight pin mapped from DEMO_MP3
#define DISPLAY_BACKLIGHT_PIN   GPIO_NUM_1   // TFT_BLK from DEMO_MP3
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false

#define PMIC_ENABLE 0
#define TOUCH_ENABLE 1

// Touch screen pins mapped from DEMO_MP3
#define TOUCH_I2C_SCL_PIN       GPIO_NUM_8   // TOUCH_PIN_NUM_I2C_SCL from DEMO_MP3
#define TOUCH_I2C_SDA_PIN       GPIO_NUM_4   // TOUCH_PIN_NUM_I2C_SDA from DEMO_MP3
#define TOUCH_INT_PIN           GPIO_NUM_3   // TOUCH_PIN_NUM_INT from DEMO_MP3
#define TOUCH_RST_PIN           GPIO_NUM_NC  // TOUCH_PIN_NUM_RST = -1 in DEMO_MP3

// SD Card pins mapped from DEMO_MP3
#define SD_MMC_CLK_PIN          GPIO_NUM_12  // SD_MMC_CLK from DEMO_MP3
#define SD_MMC_CMD_PIN          GPIO_NUM_11  // SD_MMC_CMD from DEMO_MP3
#define SD_MMC_D0_PIN           GPIO_NUM_13  // SD_MMC_D0 from DEMO_MP3

// Battery ADC pin mapped from DEMO_MP3
#define BAT_ADC_PIN             GPIO_NUM_5   // BAT_ADC_PIN from DEMO_MP3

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
