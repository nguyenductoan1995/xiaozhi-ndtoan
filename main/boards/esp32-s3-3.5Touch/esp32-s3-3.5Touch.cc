#include "wifi_board.h"
#include "codecs/dummy_audio_codec.h"
#include "display/lcd_display.h"
#include "system_reset.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "settings.h"
#include "custom_lcd_display.h"

#include <esp_log.h>
#include <driver/i2c_master.h>
#include <driver/spi_common.h>
#include <wifi_station.h>
#include <esp_timer.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>

#include "esp_lcd_axs15231b.h"
#include "custom_lcd_display.h"

#include <esp_lvgl_port.h>
#include <lvgl.h>
#include <sdmmc_cmd.h>
#include <driver/sdmmc_host.h>
#include <esp_vfs_fat.h>

#include <wifi_manager.h>
#include <ssid_manager.h>
#define TAG "esp32-s3-3.5Touch"
#define SDCARD_MOUNT_POINT "/sdcard"

// LCD initialization commands for AXS15231B
static const axs15231b_lcd_init_cmd_t lcd_init_cmds[] = {
    {0xBB, (uint8_t[]){0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5A, 0xA5}, 8, 0},
    {0xA0, (uint8_t[]){0xC0, 0x10, 0x00, 0x02, 0x00, 0x00, 0x04, 0x3F, 0x20, 0x05, 0x3F, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00}, 17, 0},
    {0xA2, (uint8_t[]){0x30, 0x3C, 0x24, 0x14, 0xD0, 0x20, 0xFF, 0xE0, 0x40, 0x19, 0x80, 0x80, 0x80, 0x20, 0xf9, 0x10, 0x02, 0xff, 0xff, 0xF0, 0x90, 0x01, 0x32, 0xA0, 0x91, 0xE0, 0x20, 0x7F, 0xFF, 0x00, 0x5A}, 31, 0},
    {0xD0, (uint8_t[]){0xE0, 0x40, 0x51, 0x24, 0x08, 0x05, 0x10, 0x01, 0x20, 0x15, 0x42, 0xC2, 0x22, 0x22, 0xAA, 0x03, 0x10, 0x12, 0x60, 0x14, 0x1E, 0x51, 0x15, 0x00, 0x8A, 0x20, 0x00, 0x03, 0x3A, 0x12}, 30, 0},
    {0xA3, (uint8_t[]){0xA0, 0x06, 0xAa, 0x00, 0x08, 0x02, 0x0A, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x55, 0x55}, 22, 0},
    {0xC1, (uint8_t[]){0x31, 0x04, 0x02, 0x02, 0x71, 0x05, 0x24, 0x55, 0x02, 0x00, 0x41, 0x00, 0x53, 0xFF, 0xFF, 0xFF, 0x4F, 0x52, 0x00, 0x4F, 0x52, 0x00, 0x45, 0x3B, 0x0B, 0x02, 0x0d, 0x00, 0xFF, 0x40}, 30, 0},
    {0xC3, (uint8_t[]){0x00, 0x00, 0x00, 0x50, 0x03, 0x00, 0x00, 0x00, 0x01, 0x80, 0x01}, 11, 0},
    {0xC4, (uint8_t[]){0x00, 0x24, 0x33, 0x80, 0x00, 0xea, 0x64, 0x32, 0xC8, 0x64, 0xC8, 0x32, 0x90, 0x90, 0x11, 0x06, 0xDC, 0xFA, 0x00, 0x00, 0x80, 0xFE, 0x10, 0x10, 0x00, 0x0A, 0x0A, 0x44, 0x50}, 29, 0},
    {0xC5, (uint8_t[]){0x18, 0x00, 0x00, 0x03, 0xFE, 0x3A, 0x4A, 0x20, 0x30, 0x10, 0x88, 0xDE, 0x0D, 0x08, 0x0F, 0x0F, 0x01, 0x3A, 0x4A, 0x20, 0x10, 0x10, 0x00}, 23, 0},
    {0xC6, (uint8_t[]){0x05, 0x0A, 0x05, 0x0A, 0x00, 0xE0, 0x2E, 0x0B, 0x12, 0x22, 0x12, 0x22, 0x01, 0x03, 0x00, 0x3F, 0x6A, 0x18, 0xC8, 0x22}, 20, 0},
    {0xC7, (uint8_t[]){0x50, 0x32, 0x28, 0x00, 0xa2, 0x80, 0x8f, 0x00, 0x80, 0xff, 0x07, 0x11, 0x9c, 0x67, 0xff, 0x24, 0x0c, 0x0d, 0x0e, 0x0f}, 20, 0},
    {0xC9, (uint8_t[]){0x33, 0x44, 0x44, 0x01}, 4, 0},
    {0xCF, (uint8_t[]){0x2C, 0x1E, 0x88, 0x58, 0x13, 0x18, 0x56, 0x18, 0x1E, 0x68, 0x88, 0x00, 0x65, 0x09, 0x22, 0xC4, 0x0C, 0x77, 0x22, 0x44, 0xAA, 0x55, 0x08, 0x08, 0x12, 0xA0, 0x08}, 27, 0},
    {0xD5, (uint8_t[]){0x40, 0x8E, 0x8D, 0x01, 0x35, 0x04, 0x92, 0x74, 0x04, 0x92, 0x74, 0x04, 0x08, 0x6A, 0x04, 0x46, 0x03, 0x03, 0x03, 0x03, 0x82, 0x01, 0x03, 0x00, 0xE0, 0x51, 0xA1, 0x00, 0x00, 0x00}, 30, 0},
    {0xD6, (uint8_t[]){0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE, 0x93, 0x00, 0x01, 0x83, 0x07, 0x07, 0x00, 0x07, 0x07, 0x00, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x00, 0x84, 0x00, 0x20, 0x01, 0x00}, 30, 0},
    {0xD7, (uint8_t[]){0x03, 0x01, 0x0b, 0x09, 0x0f, 0x0d, 0x1E, 0x1F, 0x18, 0x1d, 0x1f, 0x19, 0x40, 0x8E, 0x04, 0x00, 0x20, 0xA0, 0x1F}, 19, 0},
    {0xD8, (uint8_t[]){0x02, 0x00, 0x0a, 0x08, 0x0e, 0x0c, 0x1E, 0x1F, 0x18, 0x1d, 0x1f, 0x19}, 12, 0},
    {0xD9, (uint8_t[]){0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F}, 12, 0},
    {0xDD, (uint8_t[]){0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F}, 12, 0},
    {0xDF, (uint8_t[]){0x44, 0x73, 0x4B, 0x69, 0x00, 0x0A, 0x02, 0x90}, 8, 0},
    {0xE0, (uint8_t[]){0x3B, 0x28, 0x10, 0x16, 0x0c, 0x06, 0x11, 0x28, 0x5c, 0x21, 0x0D, 0x35, 0x13, 0x2C, 0x33, 0x28, 0x0D}, 17, 0},
    {0xE1, (uint8_t[]){0x37, 0x28, 0x10, 0x16, 0x0b, 0x06, 0x11, 0x28, 0x5C, 0x21, 0x0D, 0x35, 0x14, 0x2C, 0x33, 0x28, 0x0F}, 17, 0},
    {0xE2, (uint8_t[]){0x3B, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x35, 0x44, 0x32, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0D}, 17, 0},
    {0xE3, (uint8_t[]){0x37, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x35, 0x44, 0x32, 0x0C, 0x14, 0x14, 0x36, 0x32, 0x2F, 0x0F}, 17, 0},
    {0xE4, (uint8_t[]){0x3B, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x39, 0x44, 0x2E, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0D}, 17, 0},
    {0xE5, (uint8_t[]){0x37, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x39, 0x44, 0x2E, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0F}, 17, 0},
    {0xA4, (uint8_t[]){0x85, 0x85, 0x95, 0x82, 0xAF, 0xAA, 0xAA, 0x80, 0x10, 0x30, 0x40, 0x40, 0x20, 0xFF, 0x60, 0x30}, 16, 0},
    {0xA4, (uint8_t[]){0x85, 0x85, 0x95, 0x85}, 4, 0},
    {0xBB, (uint8_t[]){0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 8, 0},
    {0x13, (uint8_t[]){0x00}, 0, 0},
    {0x11, (uint8_t[]){0x00}, 0, 120},
    {0x2C, (uint8_t[]){0x00, 0x00, 0x00, 0x00}, 4, 0},
};

class Esp32S33p5TouchBoard : public WifiBoard {
private:
    Button boot_button_;
    i2c_master_bus_handle_t i2c_bus_;
    LcdDisplay* display_;
    adc_oneshot_unit_handle_t adc1_handle_ = nullptr;
    adc_cali_handle_t adc1_cali_handle_ = nullptr;
    bool adc_calibration_ready_ = false;
#if TOUCH_ENABLE
    esp_lcd_touch_handle_t touch_handle_ = nullptr;
    esp_timer_handle_t touch_timer_ = nullptr;
    bool touch_pressed_ = false;
    int64_t touch_start_time_ms_ = 0;
    uint16_t touch_start_x_ = 0;
    uint16_t touch_start_y_ = 0;
#endif

    void InitializeI2c() {
        // Initialize I2C for touch screen
        i2c_master_bus_config_t i2c_bus_cfg = {
            .i2c_port = (i2c_port_t)I2C_NUM_0,
            .sda_io_num = TOUCH_I2C_SDA_PIN,
            .scl_io_num = TOUCH_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_bus_cfg, &i2c_bus_));
        ESP_LOGI(TAG, "I2C initialized");
    }
    
    void InitializeSpi() {
        ESP_LOGI(TAG, "Initialize QSPI bus");
        spi_bus_config_t buscfg = {};
        buscfg.data0_io_num = DISPLAY_DATA0_PIN;
        buscfg.data1_io_num = DISPLAY_DATA1_PIN;
        buscfg.data2_io_num = DISPLAY_DATA2_PIN;
        buscfg.data3_io_num = DISPLAY_DATA3_PIN;
        buscfg.sclk_io_num = DISPLAY_CLK_PIN;
        buscfg.max_transfer_sz = DISPLAY_TRANS_SIZE * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));
        ESP_LOGI(TAG, "QSPI bus initialized");
    }

    void InitializeLcdDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;
        
        // Initialize panel IO
        ESP_LOGI(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = AXS15231B_PANEL_IO_QSPI_CONFIG(
            DISPLAY_CS_PIN,
            NULL,
            NULL);
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &panel_io));

        // Initialize LCD driver
        ESP_LOGI(TAG, "Install LCD driver");
        const axs15231b_vendor_config_t vendor_config = {
            .init_cmds = lcd_init_cmds,
            .init_cmds_size = sizeof(lcd_init_cmds) / sizeof(lcd_init_cmds[0]),
            .flags = {
                .use_qspi_interface = 1,
            },
        };
        esp_lcd_panel_dev_config_t panel_config = {
            .reset_gpio_num = DISPLAY_RST_PIN,
            .rgb_ele_order = DISPLAY_RGB_ORDER,
            .bits_per_pixel = 16,
            .vendor_config = (void *)&vendor_config,
        };
        ESP_ERROR_CHECK(esp_lcd_new_panel_axs15231b(panel_io, &panel_config, &panel));

        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

        display_ = new CustomLcdDisplay(panel_io, panel,
                                    DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
        ESP_LOGI(TAG, "LCD display initialized");
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting && !WifiManager::GetInstance().IsConnected()) {
                SsidManager::GetInstance().Clear();
                EnterWifiConfigMode();
            }
            app.ToggleChatState();
        });
        ESP_LOGI(TAG, "Buttons initialized");
    }

    void InitializeSdCard() {
        ESP_LOGI(TAG, "Initializing SD card");
        
        sdmmc_host_t host = SDMMC_HOST_DEFAULT();
        sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
        
        // Configure SDMMC pins
        slot_config.clk = SD_MMC_CLK_PIN;
        slot_config.cmd = SD_MMC_CMD_PIN;
        slot_config.d0 = SD_MMC_D0_PIN;
        slot_config.width = 1; // 1-bit mode
        
        esp_vfs_fat_sdmmc_mount_config_t mount_config = {
            .format_if_mount_failed = false,
            .max_files = 5,
            .allocation_unit_size = 0,
            .disk_status_check_enable = true,
        };
        
        sdmmc_card_t* card;
        esp_err_t ret = esp_vfs_fat_sdmmc_mount(SDCARD_MOUNT_POINT, &host, &slot_config, &mount_config, &card);
        
        if (ret == ESP_OK) {
            sdmmc_card_print_info(stdout, card);
            ESP_LOGI(TAG, "SD card mounted successfully at %s", SDCARD_MOUNT_POINT);
        } else {
            ESP_LOGW(TAG, "Failed to mount SD card: %s (SD card may not be inserted)", esp_err_to_name(ret));
        }
    }

    void InitializeTouch() {
#if TOUCH_ENABLE
        esp_lcd_touch_handle_t tp;
        esp_lcd_touch_config_t tp_cfg = {
            .x_max = DISPLAY_WIDTH,
            .y_max = DISPLAY_HEIGHT,
            .rst_gpio_num = TOUCH_RST_PIN,
            .int_gpio_num = TOUCH_INT_PIN,
            .levels = {
                .reset = 0,
                .interrupt = 0,
            },
            .flags = {
                .swap_xy = 0,  // Theo demo Arduino
                .mirror_x = 0, // Theo demo Arduino
                .mirror_y = 0, // Theo demo Arduino
            },
        };
        esp_lcd_panel_io_handle_t tp_io_handle = NULL;
        esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_AXS15231B_CONFIG();
        tp_io_config.scl_speed_hz = 400 * 1000;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(i2c_bus_, &tp_io_config, &tp_io_handle));
        ESP_LOGI(TAG, "Initialize touch controller");
        ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_axs15231b(tp_io_handle, &tp_cfg, &tp));
        touch_handle_ = tp;
        const lvgl_port_touch_cfg_t touch_cfg = {
            .disp = lv_display_get_default(), 
            .handle = tp,
        };
        lvgl_port_add_touch(&touch_cfg);
        ESP_LOGI(TAG, "Touch panel initialized successfully");
#endif
    }

#if TOUCH_ENABLE
    static void TouchpadTimerCallback(void* arg) {
        auto* board = static_cast<Esp32S33p5TouchBoard*>(arg);
        if (board != nullptr) {
            board->PollTouchpad();
        }
    }

    void PollTouchpad() {
        if (touch_handle_ == nullptr) {
            return;
        }
        esp_lcd_touch_read_data(touch_handle_);
        uint16_t touch_x[1];
        uint16_t touch_y[1];
        uint8_t touch_cnt = 0;
        bool touched = esp_lcd_touch_get_coordinates(touch_handle_, touch_x, touch_y, nullptr, &touch_cnt, 1);
        int64_t now_ms = esp_timer_get_time() / 1000;
        
        if (touched && !touch_pressed_) {
            // Touch bắt đầu - lưu vị trí bắt đầu
            touch_pressed_ = true;
            touch_start_time_ms_ = now_ms;
            touch_start_x_ = touch_x[0];
            touch_start_y_ = touch_y[0];
        } else if (!touched && touch_pressed_) {
            // Touch kết thúc
            touch_pressed_ = false;
            int64_t duration = now_ms - touch_start_time_ms_;
            constexpr int64_t kTapThresholdMs = 500;
            
            // Process tap
            if (duration >= 0 && duration < kTapThresholdMs) {
                
                auto& app = Application::GetInstance();
                auto current_state = app.GetDeviceState();
                
                if (current_state == kDeviceStateStarting && !WifiManager::GetInstance().IsConnected()) {
                    SsidManager::GetInstance().Clear();
                    EnterWifiConfigMode();
                    return;
                }
                
                // Kiểm tra xem touch có nằm trong vùng emoji_box_ không
                // emoji_box_ được align ở center, tính toán vùng chạm được
                // Tăng kích thước vùng touch để dễ chạm hơn
                constexpr int EMOJI_AREA_SIZE = 200; // Tăng kích thước vùng chạm được (pixels) - từ 120 lên 200
                int center_x = DISPLAY_WIDTH / 2;
                int center_y = DISPLAY_HEIGHT / 2;
                int emoji_left = center_x - EMOJI_AREA_SIZE / 2;
                int emoji_right = center_x + EMOJI_AREA_SIZE / 2;
                int emoji_top = center_y - EMOJI_AREA_SIZE / 2;
                int emoji_bottom = center_y + EMOJI_AREA_SIZE / 2;
                
                // Touch coordinates cần được scale/transform
                // Theo demo Arduino, AXS15231B touch resolution là 12-bit (0-4095)
                // Nhưng tọa độ đọc được (32824, 38237) rất lớn, có thể cần scale từ giá trị lớn hơn
                uint16_t touch_x_raw = touch_x[0];
                uint16_t touch_y_raw = touch_y[0];
                
                // Scale từ touch resolution về display resolution
                // Thử scale từ giá trị lớn nhất có thể (có thể là 32768 hoặc 65535)
                // Hoặc có thể touch coordinates đang ở dạng khác
                uint16_t touch_x_scaled = touch_x_raw;
                uint16_t touch_y_scaled = touch_y_raw;
                
                // Nếu tọa độ vượt quá display size, scale về
                // Thử với nhiều resolution khác nhau
                if (touch_x_raw > DISPLAY_WIDTH) {
                    // Thử scale từ 32768 (15-bit) hoặc 65535 (16-bit)
                    if (touch_x_raw <= 32768) {
                        touch_x_scaled = ((uint32_t)touch_x_raw * DISPLAY_WIDTH) / 32768;
                    } else if (touch_x_raw <= 65535) {
                        touch_x_scaled = ((uint32_t)touch_x_raw * DISPLAY_WIDTH) / 65535;
                    } else {
                        // Nếu vẫn lớn, có thể cần đảo ngược hoặc xử lý khác
                        touch_x_scaled = DISPLAY_WIDTH - ((touch_x_raw % 4096) * DISPLAY_WIDTH / 4096);
                    }
                }
                
                if (touch_y_raw > DISPLAY_HEIGHT) {
                    if (touch_y_raw <= 32768) {
                        touch_y_scaled = ((uint32_t)touch_y_raw * DISPLAY_HEIGHT) / 32768;
                    } else if (touch_y_raw <= 65535) {
                        touch_y_scaled = ((uint32_t)touch_y_raw * DISPLAY_HEIGHT) / 65535;
                    } else {
                        touch_y_scaled = DISPLAY_HEIGHT - ((touch_y_raw % 4096) * DISPLAY_HEIGHT / 4096);
                    }
                }
                
                // Đảo ngược tọa độ (vì touch bị ngược theo user)
                touch_x_scaled = DISPLAY_WIDTH - touch_x_scaled;  // Đảo ngược X
                touch_y_scaled = DISPLAY_HEIGHT - touch_y_scaled; // Đảo ngược Y
                
                ESP_LOGI(TAG, "Touch raw: (%d, %d), scaled: (%d, %d)", 
                        touch_x_raw, touch_y_raw, touch_x_scaled, touch_y_scaled);
                
                bool touch_in_emoji_area = (touch_x_scaled >= emoji_left && touch_x_scaled <= emoji_right &&
                                          touch_y_scaled >= emoji_top && touch_y_scaled <= emoji_bottom);
                
                // Debug log để kiểm tra
                ESP_LOGI(TAG, "Touch raw: (%d, %d), scaled: (%d, %d), Emoji area: [%d-%d, %d-%d], In area: %s", 
                        touch_x[0], touch_y[0], touch_x_scaled, touch_y_scaled,
                        emoji_left, emoji_right, emoji_top, emoji_bottom,
                        touch_in_emoji_area ? "YES" : "NO");
                
                // Chỉ xử lý touch nếu chạm vào vùng emoji
                if (!touch_in_emoji_area) {
                    ESP_LOGD(TAG, "Touch outside emoji area, ignoring");
                    return;
                }
                
                ESP_LOGI(TAG, "Touch detected in emoji area: (%d, %d)", touch_x_scaled, touch_y_scaled);
                
                // Nếu đang lắng nghe, chạm lần nữa để ngừng lắng nghe
                if (current_state == kDeviceStateListening) {
                    app.StopListening();
                } else {
                    // Nếu không lắng nghe, chạm để bắt đầu lắng nghe
                    app.ToggleChatState();
                }
            }
        }
    }

    void InitializeTouchListener() {
        if (touch_handle_ == nullptr || touch_timer_ != nullptr) {
            return;
        }
        esp_timer_create_args_t timer_args = {
            .callback = &Esp32S33p5TouchBoard::TouchpadTimerCallback,
            .arg = this,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "touchpad_timer",
            .skip_unhandled_events = true,
        };
        ESP_ERROR_CHECK(esp_timer_create(&timer_args, &touch_timer_));
        ESP_ERROR_CHECK(esp_timer_start_periodic(touch_timer_, 10 * 1000));
    }
#endif

    void InitializeADC() {
        if (adc1_handle_ != nullptr) {
            return;
        }
        
        // Initialize ADC unit
        adc_oneshot_unit_init_cfg_t init_config = {
            .unit_id = ADC_UNIT_1,
        };
        ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config, &adc1_handle_));
        
        // Configure ADC channel
        adc_oneshot_chan_cfg_t chan_config = {
            .atten = ADC_ATTEN_DB_12,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle_, BATTERY_ADC_CHANNEL, &chan_config));
        
        // Try to initialize ADC calibration
#if defined(ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED)
        adc_cali_curve_fitting_config_t cali_config = {
            .unit_id = ADC_UNIT_1,
            .atten = ADC_ATTEN_DB_12,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        if (adc_cali_create_scheme_curve_fitting(&cali_config, &adc1_cali_handle_) == ESP_OK) {
            adc_calibration_ready_ = true;
            ESP_LOGI(TAG, "ADC calibration initialized");
        } else {
            ESP_LOGW(TAG, "ADC calibration failed, using raw values");
        }
#endif
        ESP_LOGI(TAG, "ADC initialized for battery monitoring");
    }

public:
    Esp32S33p5TouchBoard() :
        boot_button_(BOOT_BUTTON_GPIO) {
        
        // Set default theme if not already set (before display initialization)
        Settings display_settings("display", true);
        std::string current_theme = display_settings.GetString("theme", "");
        if (current_theme.empty()) {
            display_settings.SetString("theme", THEME_DEFAULT);
            ESP_LOGI(TAG, "Set default theme to %s", THEME_DEFAULT);
        }
        
        InitializeI2c();
        InitializeSpi();
        InitializeLcdDisplay();
        // InitializeADC();
        
#if TOUCH_ENABLE
        InitializeTouch();
        InitializeTouchListener();
#endif
        InitializeButtons();
        InitializeSdCard(); // Initialize SD card
        GetBacklight()->RestoreBrightness();
        ESP_LOGI(TAG, "JC3248W535EN board initialized");
    }

#if TOUCH_ENABLE
    ~Esp32S33p5TouchBoard() {
        if (touch_timer_ != nullptr) {
            esp_timer_stop(touch_timer_);
            esp_timer_delete(touch_timer_);
            touch_timer_ = nullptr;
        }
    }
#endif

    virtual AudioCodec* GetAudioCodec() override {
        static DummyAudioCodec audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }
    
    virtual Backlight* GetBacklight() override {
        static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        return &backlight;
    }

    virtual bool GetBatteryLevel(int& level, bool& charging, bool& discharging) override {
        if (adc1_handle_ == nullptr) {
            InitializeADC();
        }
        
        if (adc1_handle_ == nullptr) {
            return false;
        }
        
        int raw_value = 0;
        int voltage = 0;
        
        // Read ADC value
        esp_err_t ret = adc_oneshot_read(adc1_handle_, BATTERY_ADC_CHANNEL, &raw_value);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to read ADC: %s", esp_err_to_name(ret));
            return false;
        }
        
        // Convert to voltage if calibration is available
        if (adc_calibration_ready_ && adc1_cali_handle_ != nullptr) {
            ret = adc_cali_raw_to_voltage(adc1_cali_handle_, raw_value, &voltage);
            if (ret == ESP_OK) {
                // Assuming voltage divider ratio, adjust if needed
                // If there's a voltage divider, multiply by the ratio
                // For example: voltage = voltage * 2; // if using 1:1 divider
                ESP_LOGD(TAG, "Battery voltage: %d mV (raw: %d)", voltage, raw_value);
            } else {
                ESP_LOGW(TAG, "ADC calibration failed, using raw value");
                voltage = raw_value;
            }
        } else {
            // Use raw value as approximation (not accurate)
            voltage = raw_value;
            ESP_LOGD(TAG, "Battery raw ADC: %d", raw_value);
        }
        
        // Clamp voltage to valid range
        if (voltage < EMPTY_BATTERY_VOLTAGE) {
            voltage = EMPTY_BATTERY_VOLTAGE;
        }
        if (voltage > FULL_BATTERY_VOLTAGE) {
            voltage = FULL_BATTERY_VOLTAGE;
        }
        
        // Calculate battery level percentage
        level = ((voltage - EMPTY_BATTERY_VOLTAGE) * 100) / (FULL_BATTERY_VOLTAGE - EMPTY_BATTERY_VOLTAGE);
        if (level < 0) level = 0;
        if (level > 100) level = 100;
        
        // This board doesn't have charging detection, assume discharging
        charging = false;
        discharging = true;
        
        // ESP_LOGI(TAG, "Battery Level: %d%%, Voltage: %d mV", level, voltage);
        return true;
    }
};

DECLARE_BOARD(Esp32S33p5TouchBoard);
