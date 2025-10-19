#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

// Minimal audio rates for dummy codec
#define AUDIO_INPUT_SAMPLE_RATE  16000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

// ESP32-S3-Zero specifics (from Waveshare docs)
// Built-in WS2812 on GPIO21 (unused here)

// Boot button on GPIO0
#define BOOT_BUTTON_GPIO        GPIO_NUM_0

// No display, no backlight
#define DISPLAY_WIDTH   0
#define DISPLAY_HEIGHT  0

#endif // _BOARD_CONFIG_H_


