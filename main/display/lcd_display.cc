#include "lcd_display.h"
#include "gif/lvgl_gif.h"
#include "settings.h"
#include "lvgl_theme.h"
#include "assets/lang_config.h"

#include <vector>
#include <algorithm>
#include <cmath>
#include <font_awesome.h>
#include <esp_log.h>
#include <esp_err.h>
#include <esp_lvgl_port.h>
#include <esp_psram.h>
#include <esp_heap_caps.h>
#include <cstring>
#include <ctime>

#include "board.h"
#include "lvgl.h"
#include "application.h"
#include "esp32_sd_music.h"
#include "esp32_music.h"
#include "audio_codec.h"

#define TAG "LcdDisplay"


// ============================================================
//  SD MUSIC PLAYER ACCESS (ported from xiaozhi-esp32_vietnam)
// ============================================================
static Esp32SdMusic* get_sd_player() {
    return Application::GetInstance().GetSdMusic();
}

// ---------- UTILITY: Convert ms → mm:ss (or hh:mm:ss) ----------
static std::string ms_to_time_string(int64_t ms) {
    if (ms < 0) ms = 0;

    int total_sec = ms / 1000;
    int sec  = total_sec % 60;
    int min  = (total_sec / 60) % 60;
    int hour = total_sec / 3600;

    char buf[32];
    if (hour > 0)
        snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hour, min, sec);
    else
        snprintf(buf, sizeof(buf), "%02d:%02d", min, sec);

    return std::string(buf);
}

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// FFT constants
#define BAR_COL_NUM  40
#define LCD_FFT_SIZE 512
static int current_heights[BAR_COL_NUM] = {0};
static float avg_power_spectrum[LCD_FFT_SIZE/2] = {-25.0f};

LV_FONT_DECLARE(BUILTIN_TEXT_FONT);
LV_FONT_DECLARE(BUILTIN_ICON_FONT);
LV_FONT_DECLARE(font_awesome_30_4);

void LcdDisplay::InitializeLcdThemes() {
    auto text_font = std::make_shared<LvglBuiltInFont>(&BUILTIN_TEXT_FONT);
    auto icon_font = std::make_shared<LvglBuiltInFont>(&BUILTIN_ICON_FONT);
    auto large_icon_font = std::make_shared<LvglBuiltInFont>(&font_awesome_30_4);

    // light theme
    auto light_theme = new LvglTheme("light");
    light_theme->set_background_color(lv_color_hex(0xFFFFFF));
    light_theme->set_text_color(lv_color_hex(0x000000));
    light_theme->set_chat_background_color(lv_color_hex(0xE0E0E0));
    light_theme->set_user_bubble_color(lv_color_hex(0x00FF00));
    light_theme->set_assistant_bubble_color(lv_color_hex(0xDDDDDD));
    light_theme->set_system_bubble_color(lv_color_hex(0xFFFFFF));
    light_theme->set_system_text_color(lv_color_hex(0x000000));
    light_theme->set_border_color(lv_color_hex(0x000000));
    light_theme->set_low_battery_color(lv_color_hex(0x000000));
    light_theme->set_text_font(text_font);
    light_theme->set_icon_font(icon_font);
    light_theme->set_large_icon_font(large_icon_font);

    // dark theme
    auto dark_theme = new LvglTheme("dark");
    dark_theme->set_background_color(lv_color_hex(0x000000));
    dark_theme->set_text_color(lv_color_hex(0xFFFFFF));
    dark_theme->set_chat_background_color(lv_color_hex(0x1F1F1F));
    dark_theme->set_user_bubble_color(lv_color_hex(0x00FF00));
    dark_theme->set_assistant_bubble_color(lv_color_hex(0x222222));
    dark_theme->set_system_bubble_color(lv_color_hex(0x000000));
    dark_theme->set_system_text_color(lv_color_hex(0xFFFFFF));
    dark_theme->set_border_color(lv_color_hex(0xFFFFFF));
    dark_theme->set_low_battery_color(lv_color_hex(0xFF0000));
    dark_theme->set_text_font(text_font);
    dark_theme->set_icon_font(icon_font);
    dark_theme->set_large_icon_font(large_icon_font);

    auto& theme_manager = LvglThemeManager::GetInstance();
    theme_manager.RegisterTheme("light", light_theme);
    theme_manager.RegisterTheme("dark", dark_theme);
}

LcdDisplay::LcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width, int height)
    : panel_io_(panel_io), panel_(panel) {
    width_ = width;
    height_ = height;

    // Initialize LCD themes
    InitializeLcdThemes();

    // Load theme from settings
    Settings settings("display", false);
    std::string theme_name = settings.GetString("theme", "light");
    current_theme_ = LvglThemeManager::GetInstance().GetTheme(theme_name);

    // Create a timer to hide the preview image
    esp_timer_create_args_t preview_timer_args = {
        .callback = [](void* arg) {
            LcdDisplay* display = static_cast<LcdDisplay*>(arg);
            display->SetPreviewImage(nullptr);
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "preview_timer",
        .skip_unhandled_events = false,
    };
    esp_timer_create(&preview_timer_args, &preview_timer_);
}

SpiLcdDisplay::SpiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                           int width, int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y, bool swap_xy)
    : LcdDisplay(panel_io, panel, width, height) {

    // draw white
    std::vector<uint16_t> buffer(width_, 0xFFFF);
    for (int y = 0; y < height_; y++) {
        esp_lcd_panel_draw_bitmap(panel_, 0, y, width_, y + 1, buffer.data());
    }

    // Set the display to on
    ESP_LOGI(TAG, "Turning display on");
    {
        esp_err_t __err = esp_lcd_panel_disp_on_off(panel_, true);
        if (__err == ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "Panel does not support disp_on_off; assuming ON");
        } else {
            ESP_ERROR_CHECK(__err);
        }
    }

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

#if CONFIG_SPIRAM
    // lv image cache, currently only PNG is supported
    size_t psram_size_mb = esp_psram_get_size() / 1024 / 1024;
    if (psram_size_mb >= 8) {
        lv_image_cache_resize(2 * 1024 * 1024, true);
        ESP_LOGI(TAG, "Use 2MB of PSRAM for image cache");
    } else if (psram_size_mb >= 2) {
        lv_image_cache_resize(512 * 1024, true);
        ESP_LOGI(TAG, "Use 512KB of PSRAM for image cache");
    }
#endif

    ESP_LOGI(TAG, "Initialize LVGL port");
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 1;
#if CONFIG_SOC_CPU_CORES_NUM > 1
    port_cfg.task_affinity = 1;
#endif
    lvgl_port_init(&port_cfg);

    ESP_LOGI(TAG, "Adding LCD display");
    const lvgl_port_display_cfg_t display_cfg = {
        .io_handle = panel_io_,
        .panel_handle = panel_,
        .control_handle = nullptr,
        .buffer_size = static_cast<uint32_t>(width_ * 20),
        .double_buffer = false,
        .trans_size = 0,
        .hres = static_cast<uint32_t>(width_),
        .vres = static_cast<uint32_t>(height_),
        .monochrome = false,
        .rotation = {
            .swap_xy = swap_xy,
            .mirror_x = mirror_x,
            .mirror_y = mirror_y,
        },
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = 1,
            .buff_spiram = 0,
            .sw_rotate = 0,
            .swap_bytes = 1,
            .full_refresh = 0,
            .direct_mode = 0,
        },
    };

    display_ = lvgl_port_add_disp(&display_cfg);
    if (display_ == nullptr) {
        ESP_LOGE(TAG, "Failed to add display");
        return;
    }

    if (offset_x != 0 || offset_y != 0) {
        lv_display_set_offset(display_, offset_x, offset_y);
    }

    SetupUI();
}


// RGB LCD implementation
RgbLcdDisplay::RgbLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                           int width, int height, int offset_x, int offset_y,
                           bool mirror_x, bool mirror_y, bool swap_xy)
    : LcdDisplay(panel_io, panel, width, height) {

    // draw white
    std::vector<uint16_t> buffer(width_, 0xFFFF);
    for (int y = 0; y < height_; y++) {
        esp_lcd_panel_draw_bitmap(panel_, 0, y, width_, y + 1, buffer.data());
    }

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

    ESP_LOGI(TAG, "Initialize LVGL port");
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 1;
    port_cfg.timer_period_ms = 50;
    lvgl_port_init(&port_cfg);

    ESP_LOGI(TAG, "Adding LCD display");
    const lvgl_port_display_cfg_t display_cfg = {
        .io_handle = panel_io_,
        .panel_handle = panel_,
        .buffer_size = static_cast<uint32_t>(width_ * 20),
        .double_buffer = true,
        .hres = static_cast<uint32_t>(width_),
        .vres = static_cast<uint32_t>(height_),
        .rotation = {
            .swap_xy = swap_xy,
            .mirror_x = mirror_x,
            .mirror_y = mirror_y,
        },
        .flags = {
            .buff_dma = 1,
            .swap_bytes = 0,
            .full_refresh = 1,
            .direct_mode = 1,
        },
    };

    const lvgl_port_display_rgb_cfg_t rgb_cfg = {
        .flags = {
            .bb_mode = true,
            .avoid_tearing = true,
        }
    };
    
    display_ = lvgl_port_add_disp_rgb(&display_cfg, &rgb_cfg);
    if (display_ == nullptr) {
        ESP_LOGE(TAG, "Failed to add RGB display");
        return;
    }
    
    if (offset_x != 0 || offset_y != 0) {
        lv_display_set_offset(display_, offset_x, offset_y);
    }

    SetupUI();
}

MipiLcdDisplay::MipiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                            int width, int height,  int offset_x, int offset_y,
                            bool mirror_x, bool mirror_y, bool swap_xy)
    : LcdDisplay(panel_io, panel, width, height) {

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

    ESP_LOGI(TAG, "Initialize LVGL port");
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_port_init(&port_cfg);

    ESP_LOGI(TAG, "Adding LCD display");
    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = panel_io,
        .panel_handle = panel,
        .control_handle = nullptr,
        .buffer_size = static_cast<uint32_t>(width_ * 50),
        .double_buffer = false,
        .hres = static_cast<uint32_t>(width_),
        .vres = static_cast<uint32_t>(height_),
        .monochrome = false,
        /* Rotation values must be same as used in esp_lcd for initial settings of the screen */
        .rotation = {
            .swap_xy = swap_xy,
            .mirror_x = mirror_x,
            .mirror_y = mirror_y,
        },
        .flags = {
            .buff_dma = true,
            .buff_spiram =false,
            .sw_rotate = true,
        },
    };

    const lvgl_port_display_dsi_cfg_t dpi_cfg = {
        .flags = {
            .avoid_tearing = false,
        }
    };
    display_ = lvgl_port_add_disp_dsi(&disp_cfg, &dpi_cfg);
    if (display_ == nullptr) {
        ESP_LOGE(TAG, "Failed to add display");
        return;
    }

    if (offset_x != 0 || offset_y != 0) {
        lv_display_set_offset(display_, offset_x, offset_y);
    }

    SetupUI();
}

LcdDisplay::~LcdDisplay() {
    StopFFT();
    ReleaseAudioBuffFFT();
    SetPreviewImage(nullptr);
    
    // Clean up GIF controller
    if (gif_controller_) {
        gif_controller_->Stop();
        gif_controller_.reset();
    }
    
    if (preview_timer_ != nullptr) {
        esp_timer_stop(preview_timer_);
        esp_timer_delete(preview_timer_);
    }

    if (preview_image_ != nullptr) {
        lv_obj_del(preview_image_);
    }
    if (chat_message_label_ != nullptr) {
        lv_obj_del(chat_message_label_);
    }
    if (emoji_label_ != nullptr) {
        lv_obj_del(emoji_label_);
    }
    if (emoji_image_ != nullptr) {
        lv_obj_del(emoji_image_);
    }
    if (emoji_box_ != nullptr) {
        lv_obj_del(emoji_box_);
    }
    if (content_ != nullptr) {
        lv_obj_del(content_);
    }
    if (bottom_bar_ != nullptr) {
        lv_obj_del(bottom_bar_);
    }
    if (status_bar_ != nullptr) {
        lv_obj_del(status_bar_);
    }
    if (top_bar_ != nullptr) {
        lv_obj_del(top_bar_);
    }
    if (side_bar_ != nullptr) {
        lv_obj_del(side_bar_);
    }
    if (container_ != nullptr) {
        lv_obj_del(container_);
    }
    if (display_ != nullptr) {
        lv_display_delete(display_);
    }

    if (panel_ != nullptr) {
        esp_lcd_panel_del(panel_);
    }
    if (panel_io_ != nullptr) {
        esp_lcd_panel_io_del(panel_io_);
    }
}

bool LcdDisplay::Lock(int timeout_ms) {
    return lvgl_port_lock(timeout_ms);
}

void LcdDisplay::Unlock() {
    lvgl_port_unlock();
}

void LcdDisplay::MainDoubleTapEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;

    // Only trigger on "main screen" (no overlays open).
    if (self->control_center_open_ || self->roadmap_open_ || self->sd_list_open_ || self->radio_list_open_) {
        return;
    }
    // If FFT canvas is active, we're not on the main screen.
    if (self->canvas_ != nullptr && lv_obj_is_valid(self->canvas_)) {
        return;
    }

    lv_indev_t* indev = lv_event_get_indev(e);
    lv_point_t p{};
    if (indev) {
        lv_indev_get_point(indev, &p);
    }

    const uint32_t now = lv_tick_get();
    const uint32_t dt = now - self->main_last_tap_tick_;
    const int dx = (int)p.x - (int)self->main_last_tap_point_.x;
    const int dy = (int)p.y - (int)self->main_last_tap_point_.y;
    const int dist2 = dx * dx + dy * dy;

    // Tunables: double-tap window + max movement between taps.
    constexpr uint32_t kDoubleTapWindowMs = 350;
    constexpr int kMaxMovePx = 30;

    if (self->main_last_tap_tick_ != 0 &&
        dt <= kDoubleTapWindowMs &&
        dist2 <= (kMaxMovePx * kMaxMovePx)) {
        // Consume and reset to avoid triple-tap firing twice.
        self->main_last_tap_tick_ = 0;

        // Toggle listening on the main app task (avoid doing heavy work in LVGL event context).
        Application::GetInstance().Schedule([] {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateListening) {
                app.StopListening();
            } else {
                app.StartListening();
            }
        });
        return;
    }

    // First tap (or too slow/far): record as candidate.
    self->main_last_tap_tick_ = now;
    self->main_last_tap_point_ = p;
}

#if CONFIG_USE_WECHAT_MESSAGE_STYLE
void LcdDisplay::SetupUI() {
    DisplayLockGuard lock(this);

    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    auto text_font = lvgl_theme->text_font()->font();
    auto icon_font = lvgl_theme->icon_font()->font();
    auto large_icon_font = lvgl_theme->large_icon_font()->font();

    auto screen = lv_screen_active();
    lv_obj_set_style_text_font(screen, text_font, 0);
    lv_obj_set_style_text_color(screen, lvgl_theme->text_color(), 0);
    lv_obj_set_style_bg_color(screen, lvgl_theme->background_color(), 0);

    /* Container */
    container_ = lv_obj_create(screen);
    lv_obj_set_size(container_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_radius(container_, 0, 0);
    lv_obj_set_flex_flow(container_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(container_, 0, 0);
    lv_obj_set_style_border_width(container_, 0, 0);
    lv_obj_set_style_pad_row(container_, 0, 0);
    lv_obj_set_style_bg_color(container_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_color(container_, lvgl_theme->border_color(), 0);

    /* Layer 1: Top bar - for status icons */
    top_bar_ = lv_obj_create(container_);
    lv_obj_set_size(top_bar_, LV_HOR_RES, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(top_bar_, 0, 0);
    lv_obj_set_style_bg_opa(top_bar_, LV_OPA_50, 0);  // 50% opacity background
    lv_obj_set_style_bg_color(top_bar_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_width(top_bar_, 0, 0);
    lv_obj_set_style_pad_all(top_bar_, 0, 0);
    lv_obj_set_style_pad_top(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_left(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_pad_right(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_flex_flow(top_bar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_bar_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(top_bar_, LV_SCROLLBAR_MODE_OFF);

    // Left icon
    network_label_ = lv_label_create(top_bar_);
    lv_label_set_text(network_label_, "");
    lv_obj_set_style_text_font(network_label_, icon_font, 0);
    lv_obj_set_style_text_color(network_label_, lvgl_theme->text_color(), 0);

    // Right icons container
    lv_obj_t* right_icons = lv_obj_create(top_bar_);
    lv_obj_set_size(right_icons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(right_icons, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(right_icons, 0, 0);
    lv_obj_set_style_pad_all(right_icons, 0, 0);
    lv_obj_set_flex_flow(right_icons, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right_icons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    mute_label_ = lv_label_create(right_icons);
    lv_label_set_text(mute_label_, "");
    lv_obj_set_style_text_font(mute_label_, icon_font, 0);
    lv_obj_set_style_text_color(mute_label_, lvgl_theme->text_color(), 0);

    battery_label_ = lv_label_create(right_icons);
    lv_label_set_text(battery_label_, "");
    lv_obj_set_style_text_font(battery_label_, icon_font, 0);
    lv_obj_set_style_text_color(battery_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_margin_left(battery_label_, lvgl_theme->spacing(2), 0);

    /* Layer 2: Status bar - for center text labels */
    status_bar_ = lv_obj_create(screen);
    lv_obj_set_size(status_bar_, LV_HOR_RES, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(status_bar_, 0, 0);
    lv_obj_set_style_bg_opa(status_bar_, LV_OPA_TRANSP, 0);  // Transparent background
    lv_obj_set_style_border_width(status_bar_, 0, 0);
    lv_obj_set_style_pad_all(status_bar_, 0, 0);
    lv_obj_set_style_pad_top(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_scrollbar_mode(status_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_layout(status_bar_, LV_LAYOUT_NONE, 0);  // Use absolute positioning
    lv_obj_align(status_bar_, LV_ALIGN_TOP_MID, 0, 0);  // Overlap with top_bar_

    notification_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(notification_label_, LV_HOR_RES * 0.8);
    lv_obj_set_style_text_align(notification_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(notification_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(notification_label_, "");
    lv_obj_align(notification_label_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(notification_label_, LV_OBJ_FLAG_HIDDEN);

    status_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(status_label_, LV_HOR_RES * 0.8);
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(status_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(status_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(status_label_, Lang::Strings::INITIALIZING);
    lv_obj_align(status_label_, LV_ALIGN_CENTER, 0, 0);
    
    /* Content - Chat area */
    content_ = lv_obj_create(container_);
    lv_obj_set_style_radius(content_, 0, 0);
    lv_obj_set_width(content_, LV_HOR_RES);
    lv_obj_set_flex_grow(content_, 1);
    lv_obj_set_style_pad_all(content_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_border_width(content_, 0, 0);
    lv_obj_set_style_bg_color(content_, lvgl_theme->chat_background_color(), 0); // Background for chat area

    // Enable scrolling for chat content
    lv_obj_set_scrollbar_mode(content_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(content_, LV_DIR_VER);
    
    // Create a flex container for chat messages
    lv_obj_set_flex_flow(content_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(content_, lvgl_theme->spacing(4), 0); // Space between messages

    // Double tap on main screen to start listening
    lv_obj_add_flag(content_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(content_, MainDoubleTapEventCb, LV_EVENT_CLICKED, this);

    // We'll create chat messages dynamically in SetChatMessage
    chat_message_label_ = nullptr;

    low_battery_popup_ = lv_obj_create(screen);
    lv_obj_set_scrollbar_mode(low_battery_popup_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(low_battery_popup_, LV_HOR_RES * 0.9, text_font->line_height * 2);
    lv_obj_align(low_battery_popup_, LV_ALIGN_BOTTOM_MID, 0, -lvgl_theme->spacing(4));
    lv_obj_set_style_bg_color(low_battery_popup_, lvgl_theme->low_battery_color(), 0);
    lv_obj_set_style_radius(low_battery_popup_, lvgl_theme->spacing(4), 0);
    low_battery_label_ = lv_label_create(low_battery_popup_);
    lv_label_set_text(low_battery_label_, Lang::Strings::BATTERY_NEED_CHARGE);
    lv_obj_set_style_text_color(low_battery_label_, lv_color_white(), 0);
    lv_obj_center(low_battery_label_);
    lv_obj_add_flag(low_battery_popup_, LV_OBJ_FLAG_HIDDEN);

    emoji_image_ = lv_img_create(screen);
    lv_obj_align(emoji_image_, LV_ALIGN_TOP_MID, 0, text_font->line_height + lvgl_theme->spacing(8));

    // Display AI logo while booting
    emoji_label_ = lv_label_create(screen);
    lv_obj_center(emoji_label_);
    lv_obj_set_style_text_font(emoji_label_, large_icon_font, 0);
    lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(emoji_label_, FONT_AWESOME_MICROCHIP_AI);

    // iOS-like control center (swipe from top edge)
    CreateControlCenterUi(screen, lvgl_theme);

    // Upcoming features / Roadmap screen (swipe from right edge)
    CreateRoadmapUi(screen, lvgl_theme);

    // SD music list screen (opened from Roadmap tile)
    CreateSdMusicListUi(screen, lvgl_theme);

    // Radio list screen (opened from Roadmap tile)
    CreateRadioListUi(screen, lvgl_theme);
}
#if CONFIG_IDF_TARGET_ESP32P4
#define  MAX_MESSAGES 40
#else
#define  MAX_MESSAGES 20
#endif
void LcdDisplay::SetChatMessage(const char* role, const char* content) {
    DisplayLockGuard lock(this);
    if (content_ == nullptr) {
        return;
    }
    
    // Check if message count exceeds limit
    uint32_t child_count = lv_obj_get_child_cnt(content_);
    if (child_count >= MAX_MESSAGES) {
        // Delete the oldest message (first child object)
        lv_obj_t* first_child = lv_obj_get_child(content_, 0);
        lv_obj_t* last_child = lv_obj_get_child(content_, child_count - 1);
        if (first_child != nullptr) {
            lv_obj_del(first_child);
        }
        // Scroll to the last message immediately
        if (last_child != nullptr) {
            lv_obj_scroll_to_view_recursive(last_child, LV_ANIM_OFF);
        }
    }
    
    // Collapse system messages (if it's a system message, check if the last message is also a system message)
    if (strcmp(role, "system") == 0) {
        if (child_count > 0) {
            // Get the last message container
            lv_obj_t* last_container = lv_obj_get_child(content_, child_count - 1);
            if (last_container != nullptr && lv_obj_get_child_cnt(last_container) > 0) {
                // Get the bubble inside the container
                lv_obj_t* last_bubble = lv_obj_get_child(last_container, 0);
                if (last_bubble != nullptr) {
                    // Check if bubble type is system message
                    void* bubble_type_ptr = lv_obj_get_user_data(last_bubble);
                    if (bubble_type_ptr != nullptr && strcmp((const char*)bubble_type_ptr, "system") == 0) {
                        // If the last message is also a system message, delete it
                        lv_obj_del(last_container);
                    }
                }
            }
        }
    } else {
        // Hide the centered AI logo
        lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
    }

    // Avoid empty message boxes
    if(strlen(content) == 0) {
        return;
    }

    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    auto text_font = lvgl_theme->text_font()->font();

    // Create a message bubble
    lv_obj_t* msg_bubble = lv_obj_create(content_);
    lv_obj_set_style_radius(msg_bubble, 8, 0);
    lv_obj_set_scrollbar_mode(msg_bubble, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_border_width(msg_bubble, 0, 0);
    lv_obj_set_style_pad_all(msg_bubble, lvgl_theme->spacing(4), 0);

    // Create the message text
    lv_obj_t* msg_text = lv_label_create(msg_bubble);
    lv_label_set_text(msg_text, content);
    
    // Calculate actual text width
    lv_coord_t text_width = lv_txt_get_width(content, strlen(content), text_font, 0);

    // Calculate bubble width
    lv_coord_t max_width = LV_HOR_RES * 85 / 100 - 16;  // 85% of screen width
    lv_coord_t min_width = 20;  
    lv_coord_t bubble_width;
    
    // Ensure text width is not less than minimum width
    if (text_width < min_width) {
        text_width = min_width;
    }

    // If text width is less than max width, use text width
    if (text_width < max_width) {
        bubble_width = text_width; 
    } else {
        bubble_width = max_width;
    }
    
    // Set message text width
    lv_obj_set_width(msg_text, bubble_width);  // Subtract padding
    lv_label_set_long_mode(msg_text, LV_LABEL_LONG_WRAP);

    // Set bubble width
    lv_obj_set_width(msg_bubble, bubble_width);
    lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);

    // Set alignment and style based on message role
    if (strcmp(role, "user") == 0) {
        // User messages are right-aligned with green background
        lv_obj_set_style_bg_color(msg_bubble, lvgl_theme->user_bubble_color(), 0);
        lv_obj_set_style_bg_opa(msg_bubble, LV_OPA_70, 0);
        // Set text color for contrast
        lv_obj_set_style_text_color(msg_text, lvgl_theme->text_color(), 0);
        
        // Set custom attribute to mark bubble type
        lv_obj_set_user_data(msg_bubble, (void*)"user");
        
        // Set appropriate width for content
        lv_obj_set_width(msg_bubble, LV_SIZE_CONTENT);
        lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);
        
        // Don't grow
        lv_obj_set_style_flex_grow(msg_bubble, 0, 0);
    } else if (strcmp(role, "assistant") == 0) {
        // Assistant messages are left-aligned with white background
        lv_obj_set_style_bg_color(msg_bubble, lvgl_theme->assistant_bubble_color(), 0);
        lv_obj_set_style_bg_opa(msg_bubble, LV_OPA_70, 0);
        // Set text color for contrast
        lv_obj_set_style_text_color(msg_text, lvgl_theme->text_color(), 0);
        
        // Set custom attribute to mark bubble type
        lv_obj_set_user_data(msg_bubble, (void*)"assistant");
        
        // Set appropriate width for content
        lv_obj_set_width(msg_bubble, LV_SIZE_CONTENT);
        lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);
        
        // Don't grow
        lv_obj_set_style_flex_grow(msg_bubble, 0, 0);
    } else if (strcmp(role, "system") == 0) {
        // System messages are center-aligned with light gray background
        lv_obj_set_style_bg_color(msg_bubble, lvgl_theme->system_bubble_color(), 0);
        lv_obj_set_style_bg_opa(msg_bubble, LV_OPA_70, 0);
        // Set text color for contrast
        lv_obj_set_style_text_color(msg_text, lvgl_theme->system_text_color(), 0);
        
        // Set custom attribute to mark bubble type
        lv_obj_set_user_data(msg_bubble, (void*)"system");
        
        // Set appropriate width for content
        lv_obj_set_width(msg_bubble, LV_SIZE_CONTENT);
        lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);
        
        // Don't grow
        lv_obj_set_style_flex_grow(msg_bubble, 0, 0);
    }
    
    // Create a full-width container for user messages to ensure right alignment
    if (strcmp(role, "user") == 0) {
        // Create a full-width container
        lv_obj_t* container = lv_obj_create(content_);
        lv_obj_set_width(container, LV_HOR_RES);
        lv_obj_set_height(container, LV_SIZE_CONTENT);
        
        // Make container transparent and borderless
        lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(container, 0, 0);
        lv_obj_set_style_pad_all(container, 0, 0);
        
        // Move the message bubble into this container
        lv_obj_set_parent(msg_bubble, container);
        
        // Right align the bubble in the container
        lv_obj_align(msg_bubble, LV_ALIGN_RIGHT_MID, -25, 0);
        
        // Auto-scroll to this container
        lv_obj_scroll_to_view_recursive(container, LV_ANIM_ON);
    } else if (strcmp(role, "system") == 0) {
        // Create full-width container for system messages to ensure center alignment
        lv_obj_t* container = lv_obj_create(content_);
        lv_obj_set_width(container, LV_HOR_RES);
        lv_obj_set_height(container, LV_SIZE_CONTENT);
        
        lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(container, 0, 0);
        lv_obj_set_style_pad_all(container, 0, 0);
        
        lv_obj_set_parent(msg_bubble, container);
        lv_obj_align(msg_bubble, LV_ALIGN_CENTER, 0, 0);
        lv_obj_scroll_to_view_recursive(container, LV_ANIM_ON);
    } else {
        // For assistant messages
        // Left align assistant messages
        lv_obj_align(msg_bubble, LV_ALIGN_LEFT_MID, 0, 0);

        // Auto-scroll to the message bubble
        lv_obj_scroll_to_view_recursive(msg_bubble, LV_ANIM_ON);
    }
    
    // Store reference to the latest message label
    chat_message_label_ = msg_text;
}

void LcdDisplay::SetPreviewImage(std::unique_ptr<LvglImage> image) {
    DisplayLockGuard lock(this);
    if (content_ == nullptr) {
        return;
    }

    if (image == nullptr) {
        return;
    }
    
    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    // Create a message bubble for image preview
    lv_obj_t* img_bubble = lv_obj_create(content_);
    lv_obj_set_style_radius(img_bubble, 8, 0);
    lv_obj_set_scrollbar_mode(img_bubble, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_border_width(img_bubble, 0, 0);
    lv_obj_set_style_pad_all(img_bubble, lvgl_theme->spacing(4), 0);
    
    // Set image bubble background color (similar to system message)
    lv_obj_set_style_bg_color(img_bubble, lvgl_theme->assistant_bubble_color(), 0);
    lv_obj_set_style_bg_opa(img_bubble, LV_OPA_70, 0);
    
    // Set custom attribute to mark bubble type
    lv_obj_set_user_data(img_bubble, (void*)"image");

    // Create the image object inside the bubble
    lv_obj_t* preview_image = lv_image_create(img_bubble);
    
    // Calculate appropriate size for the image
    lv_coord_t max_width = LV_HOR_RES * 70 / 100;  // 70% of screen width
    lv_coord_t max_height = LV_VER_RES * 50 / 100; // 50% of screen height
    
    // Calculate zoom factor to fit within maximum dimensions
    auto img_dsc = image->image_dsc();
    lv_coord_t img_width = img_dsc->header.w;
    lv_coord_t img_height = img_dsc->header.h;
    if (img_width == 0 || img_height == 0) {
        img_width = max_width;
        img_height = max_height;
        ESP_LOGW(TAG, "Invalid image dimensions: %ld x %ld, using default dimensions: %ld x %ld", img_width, img_height, max_width, max_height);
    }
    
    lv_coord_t zoom_w = (max_width * 256) / img_width;
    lv_coord_t zoom_h = (max_height * 256) / img_height;
    lv_coord_t zoom = (zoom_w < zoom_h) ? zoom_w : zoom_h;
    
    // Ensure zoom doesn't exceed 256 (100%)
    if (zoom > 256) zoom = 256;
    
    // Set image properties
    lv_image_set_src(preview_image, img_dsc);
    lv_image_set_scale(preview_image, zoom);
    
    // Add event handler to clean up LvglImage when image is deleted
    // We need to transfer ownership of the unique_ptr to the event callback
    LvglImage* raw_image = image.release(); // Release ownership of smart pointer
    lv_obj_add_event_cb(preview_image, [](lv_event_t* e) {
        LvglImage* img = (LvglImage*)lv_event_get_user_data(e);
        if (img != nullptr) {
            delete img; // Properly release memory by deleting LvglImage object
        }
    }, LV_EVENT_DELETE, (void*)raw_image);
    
    // Calculate actual scaled image dimensions
    lv_coord_t scaled_width = (img_width * zoom) / 256;
    lv_coord_t scaled_height = (img_height * zoom) / 256;
    
    // Set bubble size to be 16 pixels larger than the image (8 pixels on each side)
    lv_obj_set_width(img_bubble, scaled_width + 16);
    lv_obj_set_height(img_bubble, scaled_height + 16);
    
    // Don't grow in flex layout
    lv_obj_set_style_flex_grow(img_bubble, 0, 0);
    
    // Center the image within the bubble
    lv_obj_center(preview_image);
    
    // Left align the image bubble like assistant messages
    lv_obj_align(img_bubble, LV_ALIGN_LEFT_MID, 0, 0);

    // Auto-scroll to the image bubble
    lv_obj_scroll_to_view_recursive(img_bubble, LV_ANIM_ON);
}
#else
void LcdDisplay::SetupUI() {
    DisplayLockGuard lock(this);
    LvglTheme* lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    auto text_font = lvgl_theme->text_font()->font();
    auto icon_font = lvgl_theme->icon_font()->font();
    auto large_icon_font = lvgl_theme->large_icon_font()->font();

    auto screen = lv_screen_active();
    lv_obj_set_style_text_font(screen, text_font, 0);
    lv_obj_set_style_text_color(screen, lvgl_theme->text_color(), 0);
    lv_obj_set_style_bg_color(screen, lvgl_theme->background_color(), 0);

    /* Container - used as background */
    container_ = lv_obj_create(screen);
    lv_obj_set_size(container_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_radius(container_, 0, 0);
    lv_obj_set_style_pad_all(container_, 0, 0);
    lv_obj_set_style_border_width(container_, 0, 0);
    lv_obj_set_style_bg_color(container_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_color(container_, lvgl_theme->border_color(), 0);

    /* Bottom layer: emoji_box_ - centered display */
    emoji_box_ = lv_obj_create(screen);
    lv_obj_set_size(emoji_box_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(emoji_box_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(emoji_box_, 0, 0);
    lv_obj_set_style_border_width(emoji_box_, 0, 0);
    lv_obj_align(emoji_box_, LV_ALIGN_CENTER, 0, 0);

    emoji_label_ = lv_label_create(emoji_box_);
    lv_obj_set_style_text_font(emoji_label_, large_icon_font, 0);
    lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(emoji_label_, FONT_AWESOME_MICROCHIP_AI);

    emoji_image_ = lv_img_create(emoji_box_);
    lv_obj_center(emoji_image_);
    lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);

    /* Middle layer: preview_image_ - centered display */
    preview_image_ = lv_image_create(screen);
    lv_obj_set_size(preview_image_, width_ / 2, height_ / 2);
    lv_obj_align(preview_image_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);

    // Double tap on main screen to start listening (non-WeChat UI)
    // Attach to the main background/center/bottom widgets so it feels natural.
    if (container_ != nullptr) {
        lv_obj_add_flag(container_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(container_, MainDoubleTapEventCb, LV_EVENT_CLICKED, this);
    }
    if (emoji_box_ != nullptr) {
        lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(emoji_box_, MainDoubleTapEventCb, LV_EVENT_CLICKED, this);
    }
    if (preview_image_ != nullptr) {
        lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(preview_image_, MainDoubleTapEventCb, LV_EVENT_CLICKED, this);
    }

    /* Layer 1: Top bar - for status icons */
    top_bar_ = lv_obj_create(screen);
    lv_obj_set_size(top_bar_, LV_HOR_RES, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(top_bar_, 0, 0);
    lv_obj_set_style_bg_opa(top_bar_, LV_OPA_50, 0);  // 50% opacity background
    lv_obj_set_style_bg_color(top_bar_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_width(top_bar_, 0, 0);
    lv_obj_set_style_pad_all(top_bar_, 0, 0);
    lv_obj_set_style_pad_top(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_left(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_pad_right(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_flex_flow(top_bar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_bar_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(top_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_align(top_bar_, LV_ALIGN_TOP_MID, 0, 0);

    // Left icon
    network_label_ = lv_label_create(top_bar_);
    lv_label_set_text(network_label_, "");
    lv_obj_set_style_text_font(network_label_, icon_font, 0);
    lv_obj_set_style_text_color(network_label_, lvgl_theme->text_color(), 0);

    // Right icons container
    lv_obj_t* right_icons = lv_obj_create(top_bar_);
    lv_obj_set_size(right_icons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(right_icons, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(right_icons, 0, 0);
    lv_obj_set_style_pad_all(right_icons, 0, 0);
    lv_obj_set_flex_flow(right_icons, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right_icons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    mute_label_ = lv_label_create(right_icons);
    lv_label_set_text(mute_label_, "");
    lv_obj_set_style_text_font(mute_label_, icon_font, 0);
    lv_obj_set_style_text_color(mute_label_, lvgl_theme->text_color(), 0);

    battery_label_ = lv_label_create(right_icons);
    lv_label_set_text(battery_label_, "");
    lv_obj_set_style_text_font(battery_label_, icon_font, 0);
    lv_obj_set_style_text_color(battery_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_margin_left(battery_label_, lvgl_theme->spacing(2), 0);

    /* Layer 2: Status bar - for center text labels */
    status_bar_ = lv_obj_create(screen);
    lv_obj_set_size(status_bar_, LV_HOR_RES, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(status_bar_, 0, 0);
    lv_obj_set_style_bg_opa(status_bar_, LV_OPA_TRANSP, 0);  // Transparent background
    lv_obj_set_style_border_width(status_bar_, 0, 0);
    lv_obj_set_style_pad_all(status_bar_, 0, 0);
    lv_obj_set_style_pad_top(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_scrollbar_mode(status_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_layout(status_bar_, LV_LAYOUT_NONE, 0);  // Use absolute positioning
    lv_obj_align(status_bar_, LV_ALIGN_TOP_MID, 0, 0);  // Overlap with top_bar_

    notification_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(notification_label_, LV_HOR_RES * 0.75);
    lv_obj_set_style_text_align(notification_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(notification_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(notification_label_, "");
    lv_obj_align(notification_label_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(notification_label_, LV_OBJ_FLAG_HIDDEN);

    status_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(status_label_, LV_HOR_RES * 0.75);
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(status_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(status_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(status_label_, Lang::Strings::INITIALIZING);
    lv_obj_align(status_label_, LV_ALIGN_CENTER, 0, 0);

    /* Top layer: Bottom bar - fixed at bottom, minimum height 48, height can be adaptive */
    bottom_bar_ = lv_obj_create(screen);
    lv_obj_set_width(bottom_bar_, LV_HOR_RES);
    lv_obj_set_height(bottom_bar_, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(bottom_bar_, 48, 0); // Set minimum height 48
    lv_obj_set_style_radius(bottom_bar_, 0, 0);
    lv_obj_set_style_bg_color(bottom_bar_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_text_color(bottom_bar_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_pad_top(bottom_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(bottom_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_left(bottom_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_pad_right(bottom_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_border_width(bottom_bar_, 0, 0);
    lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, 0);

    // Double tap on main screen to start listening
    lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bottom_bar_, MainDoubleTapEventCb, LV_EVENT_CLICKED, this);

    /* chat_message_label_ placed in bottom_bar_ and vertically centered */
    chat_message_label_ = lv_label_create(bottom_bar_);
    lv_label_set_text(chat_message_label_, "");
    lv_obj_set_width(chat_message_label_, LV_HOR_RES - lvgl_theme->spacing(8)); // Subtract left and right padding
    lv_label_set_long_mode(chat_message_label_, LV_LABEL_LONG_WRAP); // Auto wrap mode
    lv_obj_set_style_text_align(chat_message_label_, LV_TEXT_ALIGN_CENTER, 0); // Center text alignment
    lv_obj_set_style_text_color(chat_message_label_, lvgl_theme->text_color(), 0);
    lv_obj_align(chat_message_label_, LV_ALIGN_CENTER, 0, 0); // Vertically and horizontally centered in bottom_bar_

    low_battery_popup_ = lv_obj_create(screen);
    lv_obj_set_scrollbar_mode(low_battery_popup_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(low_battery_popup_, LV_HOR_RES * 0.9, text_font->line_height * 2);
    lv_obj_align(low_battery_popup_, LV_ALIGN_BOTTOM_MID, 0, -lvgl_theme->spacing(4));
    lv_obj_set_style_bg_color(low_battery_popup_, lvgl_theme->low_battery_color(), 0);
    lv_obj_set_style_radius(low_battery_popup_, lvgl_theme->spacing(4), 0);
    
    low_battery_label_ = lv_label_create(low_battery_popup_);
    lv_label_set_text(low_battery_label_, Lang::Strings::BATTERY_NEED_CHARGE);
    lv_obj_set_style_text_color(low_battery_label_, lv_color_white(), 0);
    lv_obj_center(low_battery_label_);
    lv_obj_add_flag(low_battery_popup_, LV_OBJ_FLAG_HIDDEN);

    // iOS-like control center (swipe from top edge)
    CreateControlCenterUi(screen, lvgl_theme);

    // Upcoming features / Roadmap screen (swipe from right edge)
    CreateRoadmapUi(screen, lvgl_theme);

    // SD music list screen (opened from Roadmap tile)
    CreateSdMusicListUi(screen, lvgl_theme);

    // Radio list screen (opened from Roadmap tile)
    CreateRadioListUi(screen, lvgl_theme);
}

void LcdDisplay::SetPreviewImage(std::unique_ptr<LvglImage> image) {
    DisplayLockGuard lock(this);
    if (preview_image_ == nullptr) {
        ESP_LOGE(TAG, "Preview image is not initialized");
        return;
    }

    if (image == nullptr) {
        esp_timer_stop(preview_timer_);
        lv_obj_remove_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        preview_image_cached_.reset();
        if (gif_controller_) {
            gif_controller_->Start();
        }
        return;
    }

    preview_image_cached_ = std::move(image);
    auto img_dsc = preview_image_cached_->image_dsc();
    lv_image_set_src(preview_image_, img_dsc);
    if (img_dsc->header.w > 0 && img_dsc->header.h > 0) {
        // zoom factor 0.5
        lv_image_set_scale(preview_image_, 128 * width_ / img_dsc->header.w);
    }

    // Hide emoji_box_
    if (gif_controller_) {
        gif_controller_->Stop();
    }
    lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
    esp_timer_stop(preview_timer_);
    ESP_ERROR_CHECK(esp_timer_start_once(preview_timer_, PREVIEW_IMAGE_DURATION_MS * 1000));
}

void LcdDisplay::SetChatMessage(const char* role, const char* content) {
    DisplayLockGuard lock(this);
    if (chat_message_label_ == nullptr) {
        return;
    }
    lv_label_set_text(chat_message_label_, content);
}
#endif

void LcdDisplay::SetEmotion(const char* emotion) {
    // Stop any running GIF animation
    if (gif_controller_) {
        DisplayLockGuard lock(this);
        gif_controller_->Stop();
        gif_controller_.reset();
    }
    
    if (emoji_image_ == nullptr) {
        return;
    }

    auto emoji_collection = static_cast<LvglTheme*>(current_theme_)->emoji_collection();
    auto image = emoji_collection != nullptr ? emoji_collection->GetEmojiImage(emotion) : nullptr;
    if (image == nullptr) {
        const char* utf8 = font_awesome_get_utf8(emotion);
        if (utf8 != nullptr && emoji_label_ != nullptr) {
            DisplayLockGuard lock(this);
            lv_label_set_text(emoji_label_, utf8);
            lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    DisplayLockGuard lock(this);
    if (image->IsGif()) {
        // Create new GIF controller
        gif_controller_ = std::make_unique<LvglGif>(image->image_dsc());
        
        if (gif_controller_->IsLoaded()) {
            // Set up frame update callback
            gif_controller_->SetFrameCallback([this]() {
                lv_image_set_src(emoji_image_, gif_controller_->image_dsc());
            });
            
            // Set initial frame and start animation
            lv_image_set_src(emoji_image_, gif_controller_->image_dsc());
            gif_controller_->Start();
            
            // Show GIF, hide others
            lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
        } else {
            ESP_LOGE(TAG, "Failed to load GIF for emotion: %s", emotion);
            gif_controller_.reset();
        }
    } else {
        lv_image_set_src(emoji_image_, image->image_dsc());
        lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
    }

#if CONFIG_USE_WECHAT_MESSAGE_STYLE
    // In WeChat message style, if emotion is neutral, don't display it
    uint32_t child_count = lv_obj_get_child_cnt(content_);
    if (strcmp(emotion, "neutral") == 0 && child_count > 0) {
        // Stop GIF animation if running
        if (gif_controller_) {
            gif_controller_->Stop();
            gif_controller_.reset();
        }
        
        lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
    }
#endif
}

void LcdDisplay::SetTheme(Theme* theme) {
    DisplayLockGuard lock(this);
    
    auto lvgl_theme = static_cast<LvglTheme*>(theme);

    // Persist + publish the theme choice immediately.
    // This prevents other code paths (e.g. Assets::Apply() "Refreshing display theme...")
    // from reading a stale `current_theme_` and re-applying the old theme mid-switch.
    Display::SetTheme(lvgl_theme);
    
    // Get the active screen
    lv_obj_t* screen = lv_screen_active();

    // Set font
    auto text_font = lvgl_theme->text_font()->font();
    auto icon_font = lvgl_theme->icon_font()->font();
    auto large_icon_font = lvgl_theme->large_icon_font()->font();

    if (text_font->line_height >= 40) {
        lv_obj_set_style_text_font(mute_label_, large_icon_font, 0);
        lv_obj_set_style_text_font(battery_label_, large_icon_font, 0);
        lv_obj_set_style_text_font(network_label_, large_icon_font, 0);
    } else {
        lv_obj_set_style_text_font(mute_label_, icon_font, 0);
        lv_obj_set_style_text_font(battery_label_, icon_font, 0);
        lv_obj_set_style_text_font(network_label_, icon_font, 0);
    }

    // Set parent text color
    lv_obj_set_style_text_font(screen, text_font, 0);
    lv_obj_set_style_text_color(screen, lvgl_theme->text_color(), 0);

    // Set background image
    if (lvgl_theme->background_image() != nullptr) {
        lv_obj_set_style_bg_image_src(container_, lvgl_theme->background_image()->image_dsc(), 0);
    } else {
        lv_obj_set_style_bg_image_src(container_, nullptr, 0);
        lv_obj_set_style_bg_color(container_, lvgl_theme->background_color(), 0);
    }
    
    // Update top bar background color with 50% opacity
    if (top_bar_ != nullptr) {
        lv_obj_set_style_bg_opa(top_bar_, LV_OPA_50, 0);
        lv_obj_set_style_bg_color(top_bar_, lvgl_theme->background_color(), 0);
    }
    
    // Update status bar elements
    lv_obj_set_style_text_color(network_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(status_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(notification_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(mute_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(battery_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);

    // If we have the chat message style, update all message bubbles
#if CONFIG_USE_WECHAT_MESSAGE_STYLE
    // Set content background opacity
    lv_obj_set_style_bg_opa(content_, LV_OPA_TRANSP, 0);

    // Iterate through all children of content (message containers or bubbles)
    uint32_t child_count = lv_obj_get_child_cnt(content_);
    for (uint32_t i = 0; i < child_count; i++) {
        lv_obj_t* obj = lv_obj_get_child(content_, i);
        if (obj == nullptr) continue;
        
        lv_obj_t* bubble = nullptr;
        
        // Check if this object is a container or bubble
        // If it's a container (user or system message), get its child as bubble
        // If it's a bubble (assistant message), use it directly
        if (lv_obj_get_child_cnt(obj) > 0) {
            // Might be a container, check if it's a user or system message container
            // User and system message containers are transparent
            lv_opa_t bg_opa = lv_obj_get_style_bg_opa(obj, 0);
            if (bg_opa == LV_OPA_TRANSP) {
                // This is a user or system message container
                bubble = lv_obj_get_child(obj, 0);
            } else {
                // This might be an assistant message bubble itself
                bubble = obj;
            }
        } else {
            // No child elements, might be other UI elements, skip
            continue;
        }
        
        if (bubble == nullptr) continue;
        
        // Use saved user data to identify bubble type
        void* bubble_type_ptr = lv_obj_get_user_data(bubble);
        if (bubble_type_ptr != nullptr) {
            const char* bubble_type = static_cast<const char*>(bubble_type_ptr);
            
            // Apply correct color based on bubble type
            if (strcmp(bubble_type, "user") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->user_bubble_color(), 0);
            } else if (strcmp(bubble_type, "assistant") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->assistant_bubble_color(), 0); 
            } else if (strcmp(bubble_type, "system") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->system_bubble_color(), 0);
            } else if (strcmp(bubble_type, "image") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->system_bubble_color(), 0);
            }
            
            // Update border color
            lv_obj_set_style_border_color(bubble, lvgl_theme->border_color(), 0);
            
            // Update text color for the message
            if (lv_obj_get_child_cnt(bubble) > 0) {
                lv_obj_t* text = lv_obj_get_child(bubble, 0);
                if (text != nullptr) {
                    // Set text color based on bubble type
                    if (strcmp(bubble_type, "system") == 0) {
                        lv_obj_set_style_text_color(text, lvgl_theme->system_text_color(), 0);
                    } else {
                        lv_obj_set_style_text_color(text, lvgl_theme->text_color(), 0);
                    }
                }
            }
        } else {
            ESP_LOGW(TAG, "child[%lu] Bubble type is not found", i);
        }
    }
#else
    // Simple UI mode - just update the main chat message
    if (chat_message_label_ != nullptr) {
        lv_obj_set_style_text_color(chat_message_label_, lvgl_theme->text_color(), 0);
    }
    
    if (emoji_label_ != nullptr) {
        lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);
    }
    
    // Update bottom bar background color with 50% opacity
    if (bottom_bar_ != nullptr) {
        lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_50, 0);
        lv_obj_set_style_bg_color(bottom_bar_, lvgl_theme->background_color(), 0);
    }
#endif

    // Restyle Control Center if it exists
    RestyleControlCenterUi(lvgl_theme);

    // Restyle Roadmap if it exists
    RestyleRoadmapUi(lvgl_theme);

    // Restyle SD music list if it exists
    RestyleSdMusicListUi(lvgl_theme);

    // Restyle Radio list if it exists
    RestyleRadioListUi(lvgl_theme);
    
    // Update low battery popup
    lv_obj_set_style_bg_color(low_battery_popup_, lvgl_theme->low_battery_color(), 0);
}

void LcdDisplay::CreateRoadmapUi(lv_obj_t* screen, LvglTheme* theme) {
    if (roadmap_root_ != nullptr) {
        RestyleRoadmapUi(theme);
        return;
    }

    // Right edge gesture zone (small area to avoid stealing normal scroll/taps)
    roadmap_gesture_zone_ = lv_obj_create(screen);
    // Wider hit area to make swipe easier
    lv_obj_set_size(roadmap_gesture_zone_, 120, LV_VER_RES);
    lv_obj_align(roadmap_gesture_zone_, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_bg_opa(roadmap_gesture_zone_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(roadmap_gesture_zone_, 0, 0);
    lv_obj_set_style_pad_all(roadmap_gesture_zone_, 0, 0);
    lv_obj_clear_flag(roadmap_gesture_zone_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(roadmap_gesture_zone_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(roadmap_gesture_zone_, RoadmapOpenGestureEventCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(roadmap_gesture_zone_, RoadmapOpenGestureEventCb, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(roadmap_gesture_zone_, RoadmapOpenGestureEventCb, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(roadmap_gesture_zone_, RoadmapOpenGestureEventCb, LV_EVENT_PRESS_LOST, this);

    // Full-screen overlay root (starts hidden and positioned off-screen right)
    roadmap_root_ = lv_obj_create(screen);
    lv_obj_set_size(roadmap_root_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_radius(roadmap_root_, 0, 0);
    lv_obj_set_style_border_width(roadmap_root_, 0, 0);
    lv_obj_set_style_pad_all(roadmap_root_, 0, 0);
    lv_obj_set_flex_flow(roadmap_root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(roadmap_root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(roadmap_root_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(roadmap_root_, LV_HOR_RES);

    // Header
    roadmap_header_ = lv_obj_create(roadmap_root_);
    lv_obj_set_size(roadmap_header_, LV_HOR_RES, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(roadmap_header_, 0, 0);
    lv_obj_set_style_border_width(roadmap_header_, 0, 0);
    lv_obj_set_style_bg_opa(roadmap_header_, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(roadmap_header_, theme->background_color(), 0);
    lv_obj_set_style_pad_top(roadmap_header_, theme->spacing(3), 0);
    lv_obj_set_style_pad_bottom(roadmap_header_, theme->spacing(3), 0);
    lv_obj_set_style_pad_left(roadmap_header_, theme->spacing(4), 0);
    lv_obj_set_style_pad_right(roadmap_header_, theme->spacing(4), 0);
    lv_obj_set_flex_flow(roadmap_header_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(roadmap_header_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(roadmap_header_, LV_SCROLLBAR_MODE_OFF);

    roadmap_back_btn_ = lv_btn_create(roadmap_header_);
    lv_obj_set_style_radius(roadmap_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_left(roadmap_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_right(roadmap_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_top(roadmap_back_btn_, theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(roadmap_back_btn_, theme->spacing(2), 0);
    lv_obj_add_event_cb(roadmap_back_btn_, RoadmapBackBtnEventCb, LV_EVENT_CLICKED, this);
    lv_obj_t* back_lbl = lv_label_create(roadmap_back_btn_);
    lv_label_set_text(back_lbl, "Quay lại");

    roadmap_title_label_ = lv_label_create(roadmap_header_);
    // Title removed per requirement
    lv_obj_add_flag(roadmap_title_label_, LV_OBJ_FLAG_HIDDEN);

    // Content container
    roadmap_body_ = lv_obj_create(roadmap_root_);
    lv_obj_set_width(roadmap_body_, LV_HOR_RES);
    lv_obj_set_flex_grow(roadmap_body_, 1);
    lv_obj_set_style_radius(roadmap_body_, 0, 0);
    lv_obj_set_style_border_width(roadmap_body_, 0, 0);
    lv_obj_set_style_bg_opa(roadmap_body_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_top(roadmap_body_, theme->spacing(6), 0);
    lv_obj_set_style_pad_left(roadmap_body_, theme->spacing(6), 0);
    lv_obj_set_style_pad_right(roadmap_body_, theme->spacing(6), 0);
    lv_obj_set_style_pad_bottom(roadmap_body_, theme->spacing(6), 0);
    lv_obj_set_flex_flow(roadmap_body_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(roadmap_body_, theme->spacing(4), 0);
    lv_obj_set_scrollbar_mode(roadmap_body_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(roadmap_body_, LV_OBJ_FLAG_SCROLLABLE);

    // Layout area (flex-grow) for feature tiles
    roadmap_tiles_ = lv_obj_create(roadmap_body_);
    lv_obj_set_width(roadmap_tiles_, LV_HOR_RES - theme->spacing(12));
    lv_obj_set_flex_grow(roadmap_tiles_, 1);
    lv_obj_set_style_bg_opa(roadmap_tiles_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(roadmap_tiles_, 0, 0);
    lv_obj_set_style_pad_all(roadmap_tiles_, 0, 0);
    lv_obj_set_style_pad_row(roadmap_tiles_, theme->spacing(4), 0);
    lv_obj_set_style_pad_column(roadmap_tiles_, theme->spacing(4), 0);
    // Flex "grid": wrap items into rows (2 columns on typical screens)
    lv_obj_set_flex_flow(roadmap_tiles_, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(roadmap_tiles_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollbar_mode(roadmap_tiles_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(roadmap_tiles_, LV_OBJ_FLAG_SCROLLABLE);

    // Compute a 2-column square tile size
    lv_coord_t gap = theme->spacing(4);
    lv_coord_t avail_w = LV_HOR_RES - theme->spacing(12);
    lv_coord_t tile_w = (avail_w - gap) / 2;
    if (tile_w > 220) tile_w = 220;
    if (tile_w < 120) tile_w = 120;

    auto make_tile = [&](const char* icon_utf8, const char* title, bool enabled) -> lv_obj_t* {
        lv_obj_t* tile = lv_obj_create(roadmap_tiles_);
        lv_obj_set_user_data(tile, (void*)(enabled ? 1 : 0));
        lv_obj_set_size(tile, tile_w, tile_w);
        lv_obj_set_style_radius(tile, theme->spacing(6), 0);
        lv_obj_set_style_border_width(tile, 0, 0);
        lv_obj_set_style_pad_all(tile, theme->spacing(4), 0);
        lv_obj_set_style_bg_color(tile, theme->chat_background_color(), 0);
        lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_scrollbar_mode(tile, LV_SCROLLBAR_MODE_OFF);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
        // Disabled state will be styled in RestyleRoadmapUi()

        lv_obj_t* icon = lv_label_create(tile);
        lv_obj_set_style_text_font(icon, theme->large_icon_font()->font(), 0);
        lv_label_set_text(icon, icon_utf8);

        lv_obj_t* text = lv_label_create(tile);
        lv_label_set_text(text, title);
        lv_obj_set_width(text, tile_w - theme->spacing(8));
        lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);

        return tile;
    };

    // Flex grid tiles (SD is the first/primary feature)
    lv_obj_t* sd_tile = make_tile(FONT_AWESOME_SD_CARD, "Nhạc thẻ nhớ", true);
    if (sd_tile != nullptr) {
        lv_obj_add_flag(sd_tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(sd_tile, RoadmapSdTileEventCb, LV_EVENT_CLICKED, this);
    }
    lv_obj_t* online_tile = make_tile(FONT_AWESOME_GLOBE, "Nhạc online", true);
    if (online_tile != nullptr) {
        lv_obj_add_flag(online_tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(online_tile, RoadmapOnlineTileEventCb, LV_EVENT_CLICKED, this);
    }
    lv_obj_t* radio_tile = make_tile(FONT_AWESOME_SIGNAL, "Radio", true);
    if (radio_tile != nullptr) {
        lv_obj_add_flag(radio_tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(radio_tile, RoadmapRadioTileEventCb, LV_EVENT_CLICKED, this);
    }

    // VietMap HUD (placeholder)
    make_tile(FONT_AWESOME_LOCATION_ARROW, "VietMap HUD", false);

    // Left edge gesture zone to close (only relevant when opened)
    roadmap_close_gesture_zone_ = lv_obj_create(roadmap_root_);
    lv_obj_set_size(roadmap_close_gesture_zone_, 64, LV_VER_RES);
    lv_obj_align(roadmap_close_gesture_zone_, LV_ALIGN_LEFT_MID, 0, 0);
    // IMPORTANT: roadmap_root_ uses flex layout; this zone must not participate in layout,
    // otherwise it can consume the entire column height and collapse the content.
    lv_obj_add_flag(roadmap_close_gesture_zone_, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_style_bg_opa(roadmap_close_gesture_zone_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(roadmap_close_gesture_zone_, 0, 0);
    lv_obj_set_style_pad_all(roadmap_close_gesture_zone_, 0, 0);
    lv_obj_clear_flag(roadmap_close_gesture_zone_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(roadmap_close_gesture_zone_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(roadmap_close_gesture_zone_, RoadmapCloseGestureEventCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(roadmap_close_gesture_zone_, RoadmapCloseGestureEventCb, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(roadmap_close_gesture_zone_, RoadmapCloseGestureEventCb, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(roadmap_close_gesture_zone_, RoadmapCloseGestureEventCb, LV_EVENT_PRESS_LOST, this);
    lv_obj_add_flag(roadmap_close_gesture_zone_, LV_OBJ_FLAG_HIDDEN);

    RestyleRoadmapUi(theme);
}

void LcdDisplay::RoadmapSdTileEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    // Open SD list immediately (avoid showing underlying main UI during roadmap slide-out)
    self->SetRoadmapOpen(false, false);
    self->SetSdMusicListOpen(true, true);
}

void LcdDisplay::RoadmapOnlineTileEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;

    // Close Roadmap and start playback (temporary hardcoded demo song)
    self->SetRoadmapOpen(false, false);
    self->ShowNotification("Đang phát nhạc online…", 1200);

    Application::GetInstance().Schedule([] {
        auto* music = Application::GetInstance().GetMusic();
        if (!music) return;
        // Temporary demo song
        music->Download("Em của ngày hôm qua", "Sơn Tùng M-TP");
    });
}

void LcdDisplay::RoadmapRadioTileEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    // Open Radio list immediately (avoid showing underlying main UI during roadmap slide-out)
    self->SetRoadmapOpen(false, false);
    self->SetRadioListOpen(true, true);
}

void LcdDisplay::CreateRadioListUi(lv_obj_t* screen, LvglTheme* theme) {
    if (radio_list_root_ != nullptr) {
        RestyleRadioListUi(theme);
        return;
    }

    // Full-screen overlay root (hidden by default)
    radio_list_root_ = lv_obj_create(screen);
    lv_obj_set_size(radio_list_root_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_radius(radio_list_root_, 0, 0);
    lv_obj_set_style_border_width(radio_list_root_, 0, 0);
    lv_obj_set_style_pad_all(radio_list_root_, 0, 0);
    // Opaque overlay to avoid "jumping back" visuals
    lv_obj_set_style_bg_opa(radio_list_root_, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(radio_list_root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(radio_list_root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(radio_list_root_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(radio_list_root_, 0);

    // Header
    radio_list_header_ = lv_obj_create(radio_list_root_);
    lv_obj_set_size(radio_list_header_, LV_HOR_RES, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(radio_list_header_, 0, 0);
    lv_obj_set_style_border_width(radio_list_header_, 0, 0);
    lv_obj_set_style_bg_opa(radio_list_header_, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(radio_list_header_, theme->background_color(), 0);
    lv_obj_set_style_pad_top(radio_list_header_, theme->spacing(3), 0);
    lv_obj_set_style_pad_bottom(radio_list_header_, theme->spacing(3), 0);
    lv_obj_set_style_pad_left(radio_list_header_, theme->spacing(4), 0);
    lv_obj_set_style_pad_right(radio_list_header_, theme->spacing(4), 0);
    lv_obj_set_flex_flow(radio_list_header_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(radio_list_header_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(radio_list_header_, LV_SCROLLBAR_MODE_OFF);

    radio_list_back_btn_ = lv_btn_create(radio_list_header_);
    lv_obj_set_style_radius(radio_list_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_left(radio_list_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_right(radio_list_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_top(radio_list_back_btn_, theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(radio_list_back_btn_, theme->spacing(2), 0);
    lv_obj_add_event_cb(radio_list_back_btn_, RadioListBackBtnEventCb, LV_EVENT_CLICKED, this);
    lv_obj_t* back_lbl = lv_label_create(radio_list_back_btn_);
    lv_label_set_text(back_lbl, "Quay lại");

    // Body
    radio_list_body_ = lv_obj_create(radio_list_root_);
    lv_obj_set_width(radio_list_body_, LV_HOR_RES);
    lv_obj_set_flex_grow(radio_list_body_, 1);
    lv_obj_set_style_radius(radio_list_body_, 0, 0);
    lv_obj_set_style_border_width(radio_list_body_, 0, 0);
    lv_obj_set_style_bg_opa(radio_list_body_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_top(radio_list_body_, theme->spacing(4), 0);
    lv_obj_set_style_pad_left(radio_list_body_, theme->spacing(4), 0);
    lv_obj_set_style_pad_right(radio_list_body_, theme->spacing(4), 0);
    lv_obj_set_style_pad_bottom(radio_list_body_, theme->spacing(4), 0);
    lv_obj_set_flex_flow(radio_list_body_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(radio_list_body_, theme->spacing(3), 0);
    lv_obj_set_scrollbar_mode(radio_list_body_, LV_SCROLLBAR_MODE_OFF);

    radio_list_status_label_ = lv_label_create(radio_list_body_);
    lv_label_set_text(radio_list_status_label_, "");
    lv_label_set_long_mode(radio_list_status_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(radio_list_status_label_, LV_HOR_RES - theme->spacing(8));

    // Scroll container for station buttons
    radio_list_scroller_ = lv_obj_create(radio_list_body_);
    lv_obj_set_width(radio_list_scroller_, LV_HOR_RES - theme->spacing(8));
    lv_obj_set_flex_grow(radio_list_scroller_, 1);
    lv_obj_set_style_radius(radio_list_scroller_, theme->spacing(4), 0);
    lv_obj_set_style_border_width(radio_list_scroller_, 0, 0);
    lv_obj_set_style_bg_color(radio_list_scroller_, theme->chat_background_color(), 0);
    lv_obj_set_style_pad_all(radio_list_scroller_, theme->spacing(3), 0);
    lv_obj_set_flex_flow(radio_list_scroller_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(radio_list_scroller_, theme->spacing(2), 0);
    lv_obj_set_scroll_dir(radio_list_scroller_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(radio_list_scroller_, LV_SCROLLBAR_MODE_OFF);

    RestyleRadioListUi(theme);
}

void LcdDisplay::RestyleRadioListUi(LvglTheme* theme) {
    if (radio_list_root_ == nullptr) return;
    lv_obj_set_style_bg_color(radio_list_root_, theme->background_color(), 0);
    lv_obj_set_style_text_color(radio_list_root_, theme->text_color(), 0);
    lv_obj_set_style_bg_opa(radio_list_root_, LV_OPA_COVER, 0);
    if (radio_list_header_ != nullptr) {
        lv_obj_set_style_bg_opa(radio_list_header_, LV_OPA_50, 0);
        lv_obj_set_style_bg_color(radio_list_header_, theme->background_color(), 0);
    }
    if (radio_list_back_btn_ != nullptr) {
        lv_obj_set_style_bg_color(radio_list_back_btn_, theme->chat_background_color(), 0);
        if (lv_obj_get_child_cnt(radio_list_back_btn_) > 0) {
            lv_obj_t* lbl = lv_obj_get_child(radio_list_back_btn_, 0);
            if (lbl) lv_obj_set_style_text_color(lbl, theme->text_color(), 0);
        }
    }
    if (radio_list_status_label_ != nullptr) {
        lv_obj_set_style_text_color(radio_list_status_label_, theme->text_color(), 0);
    }
    if (radio_list_scroller_ != nullptr) {
        lv_obj_set_style_bg_color(radio_list_scroller_, theme->chat_background_color(), 0);
        // Restyle all station buttons/labels
        uint32_t cnt = lv_obj_get_child_cnt(radio_list_scroller_);
        for (uint32_t i = 0; i < cnt; i++) {
            lv_obj_t* btn = lv_obj_get_child(radio_list_scroller_, i);
            if (!btn) continue;
            lv_obj_set_style_bg_color(btn, theme->background_color(), 0);
            lv_obj_set_style_bg_opa(btn, LV_OPA_20, 0);
            uint32_t cc = lv_obj_get_child_cnt(btn);
            for (uint32_t j = 0; j < cc; j++) {
                lv_obj_t* lbl = lv_obj_get_child(btn, j);
                if (lbl) lv_obj_set_style_text_color(lbl, theme->text_color(), 0);
            }
        }
    }
}

void LcdDisplay::SetRadioListOpen(bool open, bool animate) {
    (void)animate; // simple show/hide for now
    if (radio_list_root_ == nullptr) return;
    if (open == radio_list_open_) return;
    radio_list_open_ = open;

    if (open) {
        lv_obj_remove_flag(radio_list_root_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(radio_list_root_);
        // Disable gestures while list is open
        SetRoadmapGestureTargetsEnabled(false);
        SetControlCenterGestureTargetsEnabled(false);
        ReloadRadioList();
    } else {
        lv_obj_add_flag(radio_list_root_, LV_OBJ_FLAG_HIDDEN);
        SetControlCenterGestureTargetsEnabled(true);
        SetRoadmapGestureTargetsEnabled(true);
    }
}

void LcdDisplay::RadioListBackBtnEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    self->SetRadioListOpen(false, true);
    // Return to roadmap for convenience
    self->SetRoadmapOpen(true, true);
}

void LcdDisplay::ReloadRadioList() {
    if (!radio_list_scroller_) return;

    // Clear old items
    while (lv_obj_get_child_cnt(radio_list_scroller_) > 0) {
        lv_obj_t* c = lv_obj_get_child(radio_list_scroller_, 0);
        if (!c) break;
        lv_obj_del(c);
    }

    auto* radio = Application::GetInstance().GetRadio();
    if (!radio) {
        if (radio_list_status_label_) lv_label_set_text(radio_list_status_label_, "Radio player chưa sẵn sàng");
        return;
    }

    auto stations = radio->GetStationList();
    if (radio_list_status_label_) {
        if (stations.empty()) {
            lv_label_set_text(radio_list_status_label_, "Không có kênh radio.");
        } else {
            std::string s = "Danh sách radio (" + std::to_string((unsigned)stations.size()) + ")";
            lv_label_set_text(radio_list_status_label_, s.c_str());
        }
    }
    if (stations.empty()) return;

    for (size_t i = 0; i < stations.size(); i++) {
        const std::string& name = stations[i];

        lv_obj_t* btn = lv_btn_create(radio_list_scroller_);
        lv_obj_set_width(btn, LV_PCT(100));
        lv_obj_set_style_radius(btn, 10, 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_30, 0);
        lv_obj_set_style_border_width(btn, 0, 0);
        lv_obj_set_style_pad_left(btn, 12, 0);
        lv_obj_set_style_pad_right(btn, 12, 0);
        lv_obj_set_style_pad_top(btn, 10, 0);
        lv_obj_set_style_pad_bottom(btn, 10, 0);
        // Allow vertical drag to scroll the parent scroller instead of triggering a click
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
        // Store pointer to station name (stable while vector lives in this scope); copy into LVGL label text anyway.
        // For callback, store index and re-fetch list when needed.
        lv_obj_set_user_data(btn, (void*)(uintptr_t)i);
        lv_obj_add_event_cb(btn, RadioListStationEventCb, LV_EVENT_CLICKED, this);

        lv_obj_t* lbl = lv_label_create(btn);
        lv_label_set_text(lbl, name.c_str());
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_width(lbl, LV_PCT(100));
    }

    RestyleRadioListUi(static_cast<LvglTheme*>(current_theme_));
}

void LcdDisplay::RadioListStationEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    lv_obj_t* btn = (lv_obj_t*)lv_event_get_target(e);
    if (!btn) return;
    int idx = (int)(uintptr_t)lv_obj_get_user_data(btn);

    auto* radio = Application::GetInstance().GetRadio();
    if (!radio) {
        self->ShowNotification("Radio player chưa sẵn sàng", 2500);
        return;
    }

    auto stations = radio->GetStationList();
    if (idx < 0 || (size_t)idx >= stations.size()) {
        self->ShowNotification("Kênh radio không hợp lệ", 2000);
        return;
    }

    const std::string& name = stations[(size_t)idx];
    bool ok = radio->PlayStation(name);
    if (!ok) {
        self->ShowNotification("Không phát được radio (kiểm tra mạng)", 3000);
        return;
    }

    self->ShowNotification(("Đang phát radio: " + name).c_str(), 1500);
    // Close list shortly after success to avoid a "jump" feeling
    lv_timer_t* t = lv_timer_create(RadioListAutoCloseTimerCb, 180, self);
    if (t) lv_timer_set_repeat_count(t, 1);
}

void LcdDisplay::RadioListAutoCloseTimerCb(lv_timer_t* t) {
    if (!t) return;
    auto* self = static_cast<LcdDisplay*>(lv_timer_get_user_data(t));
    if (!self) return;
    self->SetRadioListOpen(false, true);
}

void LcdDisplay::CreateSdMusicListUi(lv_obj_t* screen, LvglTheme* theme) {
    if (sd_list_root_ != nullptr) {
        RestyleSdMusicListUi(theme);
        return;
    }

    // Full-screen overlay root (hidden by default)
    sd_list_root_ = lv_obj_create(screen);
    lv_obj_set_size(sd_list_root_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_radius(sd_list_root_, 0, 0);
    lv_obj_set_style_border_width(sd_list_root_, 0, 0);
    lv_obj_set_style_pad_all(sd_list_root_, 0, 0);
    // Ensure this overlay is visually opaque (so it doesn't look like "jumping back")
    lv_obj_set_style_bg_opa(sd_list_root_, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(sd_list_root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(sd_list_root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(sd_list_root_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(sd_list_root_, 0);

    // Header
    sd_list_header_ = lv_obj_create(sd_list_root_);
    lv_obj_set_size(sd_list_header_, LV_HOR_RES, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(sd_list_header_, 0, 0);
    lv_obj_set_style_border_width(sd_list_header_, 0, 0);
    lv_obj_set_style_bg_opa(sd_list_header_, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(sd_list_header_, theme->background_color(), 0);
    lv_obj_set_style_pad_top(sd_list_header_, theme->spacing(3), 0);
    lv_obj_set_style_pad_bottom(sd_list_header_, theme->spacing(3), 0);
    lv_obj_set_style_pad_left(sd_list_header_, theme->spacing(4), 0);
    lv_obj_set_style_pad_right(sd_list_header_, theme->spacing(4), 0);
    lv_obj_set_flex_flow(sd_list_header_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sd_list_header_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(sd_list_header_, LV_SCROLLBAR_MODE_OFF);

    sd_list_back_btn_ = lv_btn_create(sd_list_header_);
    lv_obj_set_style_radius(sd_list_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_left(sd_list_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_right(sd_list_back_btn_, theme->spacing(3), 0);
    lv_obj_set_style_pad_top(sd_list_back_btn_, theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(sd_list_back_btn_, theme->spacing(2), 0);
    lv_obj_add_event_cb(sd_list_back_btn_, SdListBackBtnEventCb, LV_EVENT_CLICKED, this);
    lv_obj_t* back_lbl = lv_label_create(sd_list_back_btn_);
    lv_label_set_text(back_lbl, "Quay lại");

    // Body
    sd_list_body_ = lv_obj_create(sd_list_root_);
    lv_obj_set_width(sd_list_body_, LV_HOR_RES);
    lv_obj_set_flex_grow(sd_list_body_, 1);
    lv_obj_set_style_radius(sd_list_body_, 0, 0);
    lv_obj_set_style_border_width(sd_list_body_, 0, 0);
    lv_obj_set_style_bg_opa(sd_list_body_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_top(sd_list_body_, theme->spacing(4), 0);
    lv_obj_set_style_pad_left(sd_list_body_, theme->spacing(4), 0);
    lv_obj_set_style_pad_right(sd_list_body_, theme->spacing(4), 0);
    lv_obj_set_style_pad_bottom(sd_list_body_, theme->spacing(4), 0);
    lv_obj_set_flex_flow(sd_list_body_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sd_list_body_, theme->spacing(3), 0);
    lv_obj_set_scrollbar_mode(sd_list_body_, LV_SCROLLBAR_MODE_OFF);

    sd_list_status_label_ = lv_label_create(sd_list_body_);
    lv_label_set_text(sd_list_status_label_, "");
    lv_label_set_long_mode(sd_list_status_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(sd_list_status_label_, LV_HOR_RES - theme->spacing(8));

    // Scroll container for track buttons
    sd_list_scroller_ = lv_obj_create(sd_list_body_);
    lv_obj_set_width(sd_list_scroller_, LV_HOR_RES - theme->spacing(8));
    lv_obj_set_flex_grow(sd_list_scroller_, 1);
    lv_obj_set_style_radius(sd_list_scroller_, theme->spacing(4), 0);
    lv_obj_set_style_border_width(sd_list_scroller_, 0, 0);
    lv_obj_set_style_bg_color(sd_list_scroller_, theme->chat_background_color(), 0);
    lv_obj_set_style_pad_all(sd_list_scroller_, theme->spacing(3), 0);
    lv_obj_set_flex_flow(sd_list_scroller_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sd_list_scroller_, theme->spacing(2), 0);
    lv_obj_set_scroll_dir(sd_list_scroller_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sd_list_scroller_, LV_SCROLLBAR_MODE_OFF);

    RestyleSdMusicListUi(theme);
}

void LcdDisplay::RestyleSdMusicListUi(LvglTheme* theme) {
    if (sd_list_root_ == nullptr) return;
    lv_obj_set_style_bg_color(sd_list_root_, theme->background_color(), 0);
    lv_obj_set_style_text_color(sd_list_root_, theme->text_color(), 0);
    lv_obj_set_style_bg_opa(sd_list_root_, LV_OPA_COVER, 0);
    if (sd_list_header_ != nullptr) {
        lv_obj_set_style_bg_opa(sd_list_header_, LV_OPA_50, 0);
        lv_obj_set_style_bg_color(sd_list_header_, theme->background_color(), 0);
    }
    if (sd_list_back_btn_ != nullptr) {
        lv_obj_set_style_bg_color(sd_list_back_btn_, theme->chat_background_color(), 0);
        if (lv_obj_get_child_cnt(sd_list_back_btn_) > 0) {
            lv_obj_t* lbl = lv_obj_get_child(sd_list_back_btn_, 0);
            if (lbl) lv_obj_set_style_text_color(lbl, theme->text_color(), 0);
        }
    }
    if (sd_list_status_label_ != nullptr) {
        lv_obj_set_style_text_color(sd_list_status_label_, theme->text_color(), 0);
    }
    if (sd_list_scroller_ != nullptr) {
        lv_obj_set_style_bg_color(sd_list_scroller_, theme->chat_background_color(), 0);
        // Restyle all track buttons/labels
        uint32_t cnt = lv_obj_get_child_cnt(sd_list_scroller_);
        for (uint32_t i = 0; i < cnt; i++) {
            lv_obj_t* btn = lv_obj_get_child(sd_list_scroller_, i);
            if (!btn) continue;
            lv_obj_set_style_bg_color(btn, theme->background_color(), 0);
            lv_obj_set_style_bg_opa(btn, LV_OPA_20, 0);
            uint32_t cc = lv_obj_get_child_cnt(btn);
            for (uint32_t j = 0; j < cc; j++) {
                lv_obj_t* lbl = lv_obj_get_child(btn, j);
                if (lbl) lv_obj_set_style_text_color(lbl, theme->text_color(), 0);
            }
        }
    }
}

void LcdDisplay::SetSdMusicListOpen(bool open, bool animate) {
    (void)animate; // simple show/hide for now
    if (sd_list_root_ == nullptr) return;
    if (open == sd_list_open_) return;
    sd_list_open_ = open;

    if (open) {
        lv_obj_remove_flag(sd_list_root_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(sd_list_root_);
        // Disable roadmap open gesture while list is open
        SetRoadmapGestureTargetsEnabled(false);
        SetControlCenterGestureTargetsEnabled(false);
        ReloadSdMusicList();
    } else {
        lv_obj_add_flag(sd_list_root_, LV_OBJ_FLAG_HIDDEN);
        // Re-enable gestures if roadmap is not open
        SetControlCenterGestureTargetsEnabled(true);
        SetRoadmapGestureTargetsEnabled(true);
    }
}

void LcdDisplay::SdListBackBtnEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    self->SetSdMusicListOpen(false, true);
    // Return to roadmap for convenience
    self->SetRoadmapOpen(true, true);
}

void LcdDisplay::ReloadSdMusicList() {
    if (!sd_list_scroller_) return;

    // Clear old items
    while (lv_obj_get_child_cnt(sd_list_scroller_) > 0) {
        lv_obj_t* c = lv_obj_get_child(sd_list_scroller_, 0);
        if (!c) break;
        lv_obj_del(c);
    }

    auto* sd = get_sd_player();
    if (!sd) {
        if (sd_list_status_label_) lv_label_set_text(sd_list_status_label_, "SD player chưa sẵn sàng");
        return;
    }

    // Ensure playlist is loaded
    size_t total = sd->getTotalTracks();
    if (total == 0) {
        sd->loadTrackList();
        total = sd->getTotalTracks();
    }

    if (sd_list_status_label_) {
        if (total == 0) {
            lv_label_set_text(sd_list_status_label_, "Không có bài hát trong thẻ nhớ (hoặc chưa gắn thẻ).");
        } else {
            std::string s = "Danh sách bài hát (" + std::to_string((unsigned)total) + ")";
            lv_label_set_text(sd_list_status_label_, s.c_str());
        }
    }

    if (total == 0) return;

    const size_t page_size = 30;
    auto tracks = sd->listTracksPage(0, page_size);
    size_t count = tracks.size();
    for (size_t i = 0; i < count; i++) {
        // Compute absolute index for page 0
        int track_index = (int)i;
        const auto& t = tracks[i];
        const std::string& name = !t.title.empty() ? t.title : t.name;

        lv_obj_t* btn = lv_btn_create(sd_list_scroller_);
        lv_obj_set_width(btn, LV_PCT(100));
        lv_obj_set_style_radius(btn, 10, 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_30, 0);
        lv_obj_set_style_border_width(btn, 0, 0);
        lv_obj_set_style_pad_left(btn, 12, 0);
        lv_obj_set_style_pad_right(btn, 12, 0);
        lv_obj_set_style_pad_top(btn, 10, 0);
        lv_obj_set_style_pad_bottom(btn, 10, 0);
        // Critical: allow vertical drag to scroll the parent scroller instead of triggering a click
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
        lv_obj_set_user_data(btn, (void*)(uintptr_t)track_index);
        lv_obj_add_event_cb(btn, SdListTrackEventCb, LV_EVENT_CLICKED, this);

        lv_obj_t* lbl = lv_label_create(btn);
        lv_label_set_text(lbl, name.c_str());
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_width(lbl, LV_PCT(100));
    }

    // Apply theme styles to freshly created items
    RestyleSdMusicListUi(static_cast<LvglTheme*>(current_theme_));
}

void LcdDisplay::SdListTrackEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    lv_obj_t* btn = (lv_obj_t*)lv_event_get_target(e);
    if (!btn) return;
    int index = (int)(uintptr_t)lv_obj_get_user_data(btn);

    auto* sd = get_sd_player();
    if (!sd) {
        self->ShowNotification("SD player chưa sẵn sàng", 2500);
        return;
    }

    // Try to start playback; only navigate away when it succeeds
    bool ok = sd->setTrack(index);
    if (!ok) {
        self->ShowNotification("Không phát được bài hát (kiểm tra thẻ nhớ/định dạng)", 3000);
        // Keep list open so user can try another track
        return;
    }

    // If volume is 0, tell the user (common reason for "no sound")
    auto codec = Board::GetInstance().GetAudioCodec();
    if (codec && codec->output_volume() == 0) {
        self->ShowNotification("Đang tắt âm lượng (volume=0)", 2500);
    } else {
        self->ShowNotification("Đang phát nhạc thẻ nhớ…", 1200);
    }

    // Close list shortly after starting playback so player UI (FFT/music) is visible
    lv_timer_create(SdListAutoCloseTimerCb, 180, self);
}

void LcdDisplay::SdListAutoCloseTimerCb(lv_timer_t* t) {
    auto* self = static_cast<LcdDisplay*>(lv_timer_get_user_data(t));
    if (self) {
        self->SetSdMusicListOpen(false, true);
    }
    lv_timer_del(t);
}

void LcdDisplay::RestyleRoadmapUi(LvglTheme* theme) {
    if (roadmap_root_ == nullptr) return;
    lv_obj_set_style_bg_color(roadmap_root_, theme->background_color(), 0);
    lv_obj_set_style_text_color(roadmap_root_, theme->text_color(), 0);
    if (roadmap_header_ != nullptr) {
        lv_obj_set_style_bg_opa(roadmap_header_, LV_OPA_50, 0);
        lv_obj_set_style_bg_color(roadmap_header_, theme->background_color(), 0);
    }
    if (roadmap_title_label_ != nullptr) {
        lv_obj_set_style_text_color(roadmap_title_label_, theme->text_color(), 0);
    }
    if (roadmap_back_btn_ != nullptr) {
        lv_obj_set_style_bg_color(roadmap_back_btn_, theme->chat_background_color(), 0);
        lv_obj_set_style_text_color(roadmap_back_btn_, theme->text_color(), 0);
        if (lv_obj_get_child_cnt(roadmap_back_btn_) > 0) {
            lv_obj_t* lbl = lv_obj_get_child(roadmap_back_btn_, 0);
            if (lbl) lv_obj_set_style_text_color(lbl, theme->text_color(), 0);
        }
    }
    if (roadmap_tiles_ != nullptr) {
        uint32_t cnt = lv_obj_get_child_cnt(roadmap_tiles_);
        for (uint32_t i = 0; i < cnt; i++) {
            lv_obj_t* tile = lv_obj_get_child(roadmap_tiles_, i);
            if (tile == nullptr) continue;
            const bool enabled = ((uintptr_t)lv_obj_get_user_data(tile)) != 0;
            lv_obj_set_style_bg_color(tile, theme->chat_background_color(), 0);
            lv_obj_set_style_bg_opa(tile, enabled ? LV_OPA_COVER : LV_OPA_60, 0);

            // Apply text/icon color + opacity
            uint32_t child_cnt = lv_obj_get_child_cnt(tile);
            for (uint32_t j = 0; j < child_cnt; j++) {
                lv_obj_t* c = lv_obj_get_child(tile, j);
                if (c == nullptr) continue;
                lv_obj_set_style_text_color(c, theme->text_color(), 0);
                lv_obj_set_style_text_opa(c, enabled ? LV_OPA_COVER : LV_OPA_70, 0);
            }
        }
    }
}

void LcdDisplay::SetRoadmapGestureTargetsEnabled(bool enabled) {
    if (roadmap_gesture_zone_ != nullptr) {
        if (enabled) lv_obj_remove_flag(roadmap_gesture_zone_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(roadmap_gesture_zone_, LV_OBJ_FLAG_HIDDEN);
    }
}

void LcdDisplay::SetRoadmapOpen(bool open, bool animate) {
    if (roadmap_root_ == nullptr) return;
    if (open == roadmap_open_) return;
    roadmap_open_ = open;

    if (open) {
        // Make sure it's on top
        lv_obj_remove_flag(roadmap_root_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(roadmap_root_);
        if (roadmap_close_gesture_zone_ != nullptr) {
            lv_obj_remove_flag(roadmap_close_gesture_zone_, LV_OBJ_FLAG_HIDDEN);
        }

        // Disable control center gesture zone while roadmap is open (prevents conflicts)
        SetControlCenterGestureTargetsEnabled(false);

        // Slide in from right
        if (animate) {
            lv_obj_set_x(roadmap_root_, LV_HOR_RES);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, this);
            lv_anim_set_exec_cb(&a, RoadmapAnimSetX);
            lv_anim_set_values(&a, LV_HOR_RES, 0);
            lv_anim_set_time(&a, 200);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        } else {
            lv_obj_set_x(roadmap_root_, 0);
        }
    } else {
        // Slide out to right then hide
        if (animate) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, this);
            lv_anim_set_exec_cb(&a, RoadmapAnimSetX);
            lv_anim_set_values(&a, lv_obj_get_x(roadmap_root_), LV_HOR_RES);
            lv_anim_set_time(&a, 180);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
            lv_timer_create(RoadmapHideRootTimerCb, 200, this);
        } else {
            lv_obj_set_x(roadmap_root_, LV_HOR_RES);
            lv_obj_add_flag(roadmap_root_, LV_OBJ_FLAG_HIDDEN);
        }

        if (roadmap_close_gesture_zone_ != nullptr) {
            lv_obj_add_flag(roadmap_close_gesture_zone_, LV_OBJ_FLAG_HIDDEN);
        }
        // Re-enable control center gesture targets
        SetControlCenterGestureTargetsEnabled(true);
    }
}

void LcdDisplay::RoadmapAnimSetX(void* var, int32_t x) {
    auto* self = static_cast<LcdDisplay*>(var);
    if (!self || !self->roadmap_root_) return;
    lv_obj_set_x(self->roadmap_root_, (lv_coord_t)x);
}

void LcdDisplay::RoadmapHideRootTimerCb(lv_timer_t* t) {
    auto* self = static_cast<LcdDisplay*>(lv_timer_get_user_data(t));
    if (self && self->roadmap_root_) {
        lv_obj_add_flag(self->roadmap_root_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(self->roadmap_root_, LV_HOR_RES);
    }
    lv_timer_del(t);
}

void LcdDisplay::RoadmapBackBtnEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    self->SetRoadmapOpen(false, true);
}

void LcdDisplay::RoadmapOpenGestureEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    if (self->roadmap_open_) return;
    if (self->control_center_open_) return;

    lv_indev_t* indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        self->roadmap_tracking_open_ = true;
        self->roadmap_pending_open_ = false;
        self->roadmap_start_point_ = p;
    } else if (code == LV_EVENT_PRESSING) {
        if (!self->roadmap_tracking_open_) return;
        // Only accept if gesture started near the right edge
        if (self->roadmap_start_point_.x < (LV_HOR_RES - 160)) {
            self->roadmap_tracking_open_ = false;
            return;
        }
        lv_coord_t dx = (lv_coord_t)(p.x - self->roadmap_start_point_.x);
        // right -> left swipe
        if (dx <= -22) {
            self->roadmap_pending_open_ = true;
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (self->roadmap_tracking_open_ && self->roadmap_pending_open_) {
            self->SetRoadmapOpen(true, true);
        }
        self->roadmap_tracking_open_ = false;
        self->roadmap_pending_open_ = false;
    }
}

void LcdDisplay::RoadmapCloseGestureEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    if (!self->roadmap_open_) return;

    lv_indev_t* indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        self->roadmap_tracking_close_ = true;
        self->roadmap_pending_close_ = false;
        self->roadmap_start_point_ = p;
    } else if (code == LV_EVENT_PRESSING) {
        if (!self->roadmap_tracking_close_) return;
        // Only accept if gesture started near the left edge
        if (self->roadmap_start_point_.x > 80) {
            self->roadmap_tracking_close_ = false;
            return;
        }
        lv_coord_t dx = (lv_coord_t)(p.x - self->roadmap_start_point_.x);
        // left -> right swipe
        if (dx >= 35) {
            self->roadmap_pending_close_ = true;
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (self->roadmap_tracking_close_ && self->roadmap_pending_close_) {
            self->SetRoadmapOpen(false, true);
        }
        self->roadmap_tracking_close_ = false;
        self->roadmap_pending_close_ = false;
    }
}

void LcdDisplay::CreateControlCenterUi(lv_obj_t* screen, LvglTheme* theme) {
    if (control_center_backdrop_ != nullptr) {
        // Already created
        RestyleControlCenterUi(theme);
        return;
    }

    // Drawer height will be auto-computed from content later; use a safe initial height for creation.
    control_center_panel_height_ = (lv_coord_t)(LV_VER_RES * 75 / 100);
    if (control_center_panel_height_ < 180) control_center_panel_height_ = 180;
    if (control_center_panel_height_ > LV_VER_RES) control_center_panel_height_ = LV_VER_RES;

    // Top edge gesture zone (small area to avoid stealing normal taps)
    control_center_gesture_zone_ = lv_obj_create(screen);
    // A slightly larger hit area makes swipe-from-top easier and more iPhone-like.
    lv_obj_set_size(control_center_gesture_zone_, LV_HOR_RES, 64);
    lv_obj_align(control_center_gesture_zone_, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_opa(control_center_gesture_zone_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(control_center_gesture_zone_, 0, 0);
    lv_obj_set_style_pad_all(control_center_gesture_zone_, 0, 0);
    lv_obj_clear_flag(control_center_gesture_zone_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(control_center_gesture_zone_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(control_center_gesture_zone_, ControlCenterGestureEventCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(control_center_gesture_zone_, ControlCenterGestureEventCb, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(control_center_gesture_zone_, ControlCenterGestureEventCb, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(control_center_gesture_zone_, ControlCenterGestureEventCb, LV_EVENT_PRESS_LOST, this);

    // Also attach gesture handling to top UI elements (more ergonomic than a small invisible strip).
    // Helps when touch starts on child labels/icons and never hits `gesture_zone`.
    if (top_bar_ != nullptr) {
        lv_obj_add_flag(top_bar_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(top_bar_, ControlCenterGestureEventCb, LV_EVENT_PRESSED, this);
        lv_obj_add_event_cb(top_bar_, ControlCenterGestureEventCb, LV_EVENT_PRESSING, this);
        lv_obj_add_event_cb(top_bar_, ControlCenterGestureEventCb, LV_EVENT_RELEASED, this);
        lv_obj_add_event_cb(top_bar_, ControlCenterGestureEventCb, LV_EVENT_PRESS_LOST, this);
    }
    if (status_bar_ != nullptr) {
        lv_obj_add_flag(status_bar_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(status_bar_, ControlCenterGestureEventCb, LV_EVENT_PRESSED, this);
        lv_obj_add_event_cb(status_bar_, ControlCenterGestureEventCb, LV_EVENT_PRESSING, this);
        lv_obj_add_event_cb(status_bar_, ControlCenterGestureEventCb, LV_EVENT_RELEASED, this);
        lv_obj_add_event_cb(status_bar_, ControlCenterGestureEventCb, LV_EVENT_PRESS_LOST, this);
    }

    // Backdrop (dimmed overlay)
    control_center_backdrop_ = lv_obj_create(screen);
    lv_obj_set_size(control_center_backdrop_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(control_center_backdrop_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(control_center_backdrop_, LV_OPA_50, 0);
    lv_obj_set_style_border_width(control_center_backdrop_, 0, 0);
    lv_obj_set_style_radius(control_center_backdrop_, 0, 0);
    lv_obj_set_style_pad_all(control_center_backdrop_, 0, 0);
    lv_obj_clear_flag(control_center_backdrop_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(control_center_backdrop_, ControlCenterBackdropEventCb, LV_EVENT_CLICKED, this);
    lv_obj_add_flag(control_center_backdrop_, LV_OBJ_FLAG_HIDDEN);

    // Panel (drawer)
    control_center_panel_ = lv_obj_create(control_center_backdrop_);
    lv_obj_set_size(control_center_panel_, LV_HOR_RES, control_center_panel_height_);
    lv_obj_align(control_center_panel_, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_y(control_center_panel_, -control_center_panel_height_);
    // Outer menu styling: border + bottom-rounded corners (top corners stay square/flush with top).
    // LVGL doesn't support per-corner radius directly, so we round the panel then cover the top corners with a mask.
    lv_coord_t panel_r = theme->spacing(6);
    if (panel_r < 10) panel_r = 10;
    const lv_coord_t panel_border_w = 0; // no border
    lv_obj_set_style_radius(control_center_panel_, panel_r, 0);
    lv_obj_set_style_clip_corner(control_center_panel_, false, 0);
    lv_obj_set_style_border_width(control_center_panel_, panel_border_w, 0);
    // Don't force border color: follow theme (or whatever the global style sets).
    lv_obj_set_style_border_color(control_center_panel_, theme->border_color(), 0);
    lv_obj_set_style_pad_all(control_center_panel_, 0, 0);
    // Menu background follows theme.
    lv_obj_set_style_bg_color(control_center_panel_, theme->background_color(), 0);
    lv_obj_set_style_bg_opa(control_center_panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(control_center_panel_, theme->text_color(), 0);
    lv_obj_set_style_text_opa(control_center_panel_, LV_OPA_COVER, 0);
    lv_obj_clear_flag(control_center_panel_, LV_OBJ_FLAG_SCROLLABLE);
    // Top mask overlay: sits ABOVE the panel, hiding the top border line + top rounded corners.
    // Must be a sibling on the backdrop (not a child) so it can cover the panel border.
    control_center_panel_top_mask_ = lv_obj_create(control_center_backdrop_);
    lv_obj_set_size(control_center_panel_top_mask_, LV_HOR_RES, panel_r + panel_border_w + 2);
    lv_obj_align(control_center_panel_top_mask_, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_y(control_center_panel_top_mask_, lv_obj_get_y(control_center_panel_));
    lv_obj_set_style_radius(control_center_panel_top_mask_, 0, 0);
    lv_obj_set_style_border_width(control_center_panel_top_mask_, 0, 0);
    lv_obj_set_style_bg_color(control_center_panel_top_mask_, theme->background_color(), 0);
    lv_obj_set_style_bg_opa(control_center_panel_top_mask_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(control_center_panel_top_mask_, 0, 0);
    lv_obj_set_style_text_opa(control_center_panel_top_mask_, LV_OPA_COVER, 0);
    lv_obj_clear_flag(control_center_panel_top_mask_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(control_center_panel_top_mask_, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_add_event_cb(control_center_panel_, ControlCenterPanelEventCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(control_center_panel_, ControlCenterPanelEventCb, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(control_center_panel_, ControlCenterPanelEventCb, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(control_center_panel_, ControlCenterPanelEventCb, LV_EVENT_PRESS_LOST, this);

    // Controls container (anchored to bottom of the panel)
    control_center_controls_ = lv_obj_create(control_center_panel_);
    lv_obj_set_width(control_center_controls_, LV_PCT(100));
    lv_obj_set_height(control_center_controls_, LV_SIZE_CONTENT);
    lv_obj_align(control_center_controls_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(control_center_controls_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(control_center_controls_, 0, 0);
    lv_obj_set_style_pad_all(control_center_controls_, theme->spacing(5), 0);
    // Extra bottom padding so the last slider is not too close to the edge
    lv_obj_set_style_pad_bottom(control_center_controls_, theme->spacing(6), 0);
    lv_obj_set_flex_flow(control_center_controls_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(control_center_controls_, theme->spacing(6), 0);

    // Theme: checkbox (checked = Dark)
    Settings display_settings("display", false);
    std::string theme_name = display_settings.GetString("theme", "light");
    lv_obj_t* theme_box = lv_obj_create(control_center_controls_);
    lv_obj_set_width(theme_box, LV_PCT(100));
    lv_obj_set_height(theme_box, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(theme_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(theme_box, 0, 0);
    lv_obj_set_style_pad_all(theme_box, theme->spacing(4), 0);
    // Row layout: [ ]  Dark theme
    lv_obj_set_flex_flow(theme_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(theme_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(theme_box, theme->spacing(4), 0);
    // Only allow touch on the indicator box itself (not the whole row/label).
    lv_obj_clear_flag(theme_box, LV_OBJ_FLAG_CLICKABLE);

    control_center_theme_cb_ = lv_checkbox_create(theme_box);
    // Make the checkbox a small hit target; label is a separate, non-clickable object.
    lv_checkbox_set_text(control_center_theme_cb_, "");
    lv_obj_set_size(control_center_theme_cb_, 30, 30);

    lv_obj_t* theme_label = lv_label_create(theme_box);
    lv_label_set_text(theme_label, "Dark theme");
    lv_obj_clear_flag(theme_label, LV_OBJ_FLAG_CLICKABLE);
    if (theme_name == "dark") {
        lv_obj_add_state(control_center_theme_cb_, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(control_center_theme_cb_, ControlCenterThemeCheckboxEventCb, LV_EVENT_VALUE_CHANGED, this);

    // Ensure checkbox visuals always match the currently active theme (not just persisted settings).
    SyncControlCenterThemeCheckbox();

    // Brightness row: title + % + slider
    lv_obj_t* bright_box = lv_obj_create(control_center_controls_);
    lv_obj_set_width(bright_box, LV_PCT(100));
    lv_obj_set_height(bright_box, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(bright_box, 110, 0); // make slider area easier to touch
    lv_obj_set_style_bg_opa(bright_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bright_box, 0, 0);
    lv_obj_set_style_pad_all(bright_box, theme->spacing(2), 0);
    lv_obj_set_flex_flow(bright_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(bright_box, theme->spacing(3), 0);

    lv_obj_t* bright_header = lv_obj_create(bright_box);
    lv_obj_set_width(bright_header, LV_PCT(100));
    lv_obj_set_height(bright_header, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(bright_header, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bright_header, 0, 0);
    lv_obj_set_style_pad_all(bright_header, 0, 0);
    lv_obj_set_flex_flow(bright_header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bright_header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* bright_label = lv_label_create(bright_header);
    lv_label_set_text(bright_label, "Brightness");

    lv_obj_t* bright_pct = lv_label_create(bright_header);
    int init_brightness = display_settings.GetInt("brightness", 75);
    if (init_brightness < 0) init_brightness = 0;
    if (init_brightness > 100) init_brightness = 100;
    char pct_buf[8];
    snprintf(pct_buf, sizeof(pct_buf), "%d%%", init_brightness);
    lv_label_set_text(bright_pct, pct_buf);

    lv_obj_t* bright_slider = lv_slider_create(bright_box);
    lv_obj_set_width(bright_slider, LV_PCT(100));
    lv_obj_set_height(bright_slider, 30);
    lv_slider_set_range(bright_slider, 0, 100);
    lv_slider_set_value(bright_slider, init_brightness, LV_ANIM_OFF);
    control_center_brightness_slider_ = bright_slider;
    // Store percent label in slider user_data for easy update in callback
    lv_obj_set_user_data(bright_slider, bright_pct);
    lv_obj_add_event_cb(bright_slider, ControlCenterBrightnessSliderEventCb, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(bright_slider, ControlCenterBrightnessSliderEventCb, LV_EVENT_RELEASED, this);

    // Volume row: title + % + slider
    lv_obj_t* vol_box = lv_obj_create(control_center_controls_);
    lv_obj_set_width(vol_box, LV_PCT(100));
    lv_obj_set_height(vol_box, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(vol_box, 110, 0);
    lv_obj_set_style_bg_opa(vol_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(vol_box, 0, 0);
    lv_obj_set_style_pad_all(vol_box, theme->spacing(2), 0);
    lv_obj_set_flex_flow(vol_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(vol_box, theme->spacing(3), 0);

    lv_obj_t* vol_header = lv_obj_create(vol_box);
    lv_obj_set_width(vol_header, LV_PCT(100));
    lv_obj_set_height(vol_header, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(vol_header, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(vol_header, 0, 0);
    lv_obj_set_style_pad_all(vol_header, 0, 0);
    lv_obj_set_flex_flow(vol_header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol_header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* vol_label = lv_label_create(vol_header);
    lv_label_set_text(vol_label, "Volume");

    lv_obj_t* vol_pct = lv_label_create(vol_header);
    Settings audio_settings("audio", false);
    int init_vol = audio_settings.GetInt("output_volume", 15);
    if (init_vol < 0) init_vol = 0;
    if (init_vol > 100) init_vol = 100;
    char vol_buf[8];
    snprintf(vol_buf, sizeof(vol_buf), "%d%%", init_vol);
    lv_label_set_text(vol_pct, vol_buf);

    lv_obj_t* vol_slider = lv_slider_create(vol_box);
    lv_obj_set_width(vol_slider, LV_PCT(100));
    lv_obj_set_height(vol_slider, 30);
    lv_slider_set_range(vol_slider, 0, 100);
    lv_slider_set_value(vol_slider, init_vol, LV_ANIM_OFF);
    control_center_volume_slider_ = vol_slider;
    lv_obj_set_user_data(vol_slider, vol_pct);
    lv_obj_add_event_cb(vol_slider, ControlCenterVolumeSliderEventCb, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(vol_slider, ControlCenterVolumeSliderEventCb, LV_EVENT_RELEASED, this);

    // Music display mode: Spectrum <-> Lyrics
    {
        Settings music_settings("music", false);
        int saved_mode = music_settings.GetInt("display_mode", (int)Esp32Music::DISPLAY_MODE_SPECTRUM);
        if (saved_mode != (int)Esp32Music::DISPLAY_MODE_LYRICS) {
            saved_mode = (int)Esp32Music::DISPLAY_MODE_SPECTRUM;
        }

        // Prefer current runtime value if music module is present
        if (auto* music = Application::GetInstance().GetMusic()) {
            saved_mode = (int)music->GetDisplayMode();
        }

        lv_obj_t* music_box = lv_obj_create(control_center_controls_);
        lv_obj_set_width(music_box, LV_PCT(100));
        lv_obj_set_height(music_box, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(music_box, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(music_box, 0, 0);
        lv_obj_set_style_pad_all(music_box, theme->spacing(2), 0);
        lv_obj_set_flex_flow(music_box, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(music_box, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(music_box, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t* music_label = lv_label_create(music_box);
        lv_label_set_text(music_label, "Music display");
        lv_obj_clear_flag(music_label, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t* right = lv_obj_create(music_box);
        lv_obj_set_size(right, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(right, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(right, 0, 0);
        lv_obj_set_style_pad_all(right, 0, 0);
        lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(right, theme->spacing(3), 0);
        lv_obj_clear_flag(right, LV_OBJ_FLAG_CLICKABLE);

        control_center_music_mode_label_ = lv_label_create(right);
        lv_obj_clear_flag(control_center_music_mode_label_, LV_OBJ_FLAG_CLICKABLE);

        control_center_music_mode_sw_ = lv_switch_create(right);
        lv_obj_set_size(control_center_music_mode_sw_, 56, 30);
        lv_obj_add_event_cb(control_center_music_mode_sw_, ControlCenterMusicModeSwitchEventCb, LV_EVENT_VALUE_CHANGED, this);

        const bool spectrum = (saved_mode == (int)Esp32Music::DISPLAY_MODE_SPECTRUM);
        if (spectrum) lv_obj_add_state(control_center_music_mode_sw_, LV_STATE_CHECKED);
        else lv_obj_clear_state(control_center_music_mode_sw_, LV_STATE_CHECKED);

        lv_label_set_text(control_center_music_mode_label_, spectrum ? "Spectrum" : "Lyrics");

        // Ensure it matches runtime value (and colors) immediately
        SyncControlCenterMusicModeSwitch();
    }

    // Put theme item at the bottom (last).
    lv_obj_move_to_index(theme_box, lv_obj_get_child_cnt(control_center_controls_) - 1);

    // Auto-height: compute required height based on laid out controls and clamp to screen.
    lv_obj_update_layout(control_center_controls_);
    lv_coord_t content_h = lv_obj_get_height(control_center_controls_);
    lv_coord_t desired_h = content_h;
    lv_coord_t min_h = 180;
    lv_coord_t max_h = (lv_coord_t)(LV_VER_RES * 90 / 100);
    if (desired_h < min_h) desired_h = min_h;
    if (desired_h > max_h) desired_h = max_h;
    control_center_panel_height_ = desired_h;
    lv_obj_set_height(control_center_panel_, control_center_panel_height_);
    if (!control_center_open_) {
        lv_obj_set_y(control_center_panel_, -control_center_panel_height_);
        if (control_center_panel_top_mask_ != nullptr) {
            lv_obj_set_y(control_center_panel_top_mask_, -control_center_panel_height_);
        }
    }

    RestyleControlCenterUi(theme);
}

void LcdDisplay::SyncControlCenterThemeCheckbox() {
    if (!control_center_theme_cb_ || !lv_obj_is_valid(control_center_theme_cb_)) return;
    auto* t = GetTheme();
    bool dark = (t != nullptr && t->name() == "dark");
    control_center_theme_updating_ = true;
    if (dark) lv_obj_add_state(control_center_theme_cb_, LV_STATE_CHECKED);
    else lv_obj_clear_state(control_center_theme_cb_, LV_STATE_CHECKED);
    control_center_theme_updating_ = false;
    lv_obj_invalidate(control_center_theme_cb_);
}

void LcdDisplay::RestyleControlCenterUi(LvglTheme* theme) {
    const bool is_dark = (theme && theme->name() == "dark");
    // Control Center palette: blue + white (avoid pure black in light theme per UX request)
    const lv_color_t accent_blue = lv_color_hex(0x2F80ED);
    const lv_color_t text_col = is_dark ? lv_color_white() : accent_blue;

    if (control_center_backdrop_ != nullptr) {
        lv_obj_set_style_bg_color(control_center_backdrop_, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(control_center_backdrop_, LV_OPA_50, 0);
    }
    if (control_center_panel_ != nullptr) {
        // Menu background follows theme
        lv_coord_t panel_r = theme->spacing(6);
        if (panel_r < 10) panel_r = 10;
        const lv_coord_t panel_border_w = 0; // no border
        lv_obj_set_style_bg_color(control_center_panel_, theme->background_color(), 0);
        lv_obj_set_style_bg_opa(control_center_panel_, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(control_center_panel_, text_col, 0);
        lv_obj_set_style_text_opa(control_center_panel_, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(control_center_panel_, panel_r, 0);
        lv_obj_set_style_clip_corner(control_center_panel_, false, 0);
        lv_obj_set_style_pad_all(control_center_panel_, 0, 0);
        lv_obj_set_style_border_width(control_center_panel_, panel_border_w, 0);
        // Don't force border color: follow theme (or whatever the global style sets).
        lv_obj_set_style_border_color(control_center_panel_, theme->border_color(), 0);
    }
    if (control_center_panel_top_mask_ != nullptr) {
        lv_coord_t panel_r = theme->spacing(6);
        if (panel_r < 10) panel_r = 10;
        const lv_coord_t panel_border_w = 0;
        lv_obj_set_size(control_center_panel_top_mask_, LV_HOR_RES, panel_r + panel_border_w + 2);
        lv_obj_set_style_bg_color(control_center_panel_top_mask_, theme->background_color(), 0);
        lv_obj_set_style_bg_opa(control_center_panel_top_mask_, LV_OPA_COVER, 0);
        lv_obj_set_style_text_opa(control_center_panel_top_mask_, LV_OPA_COVER, 0);
    }
    if (control_center_controls_ != nullptr) {
        lv_obj_set_style_text_color(control_center_controls_, text_col, 0);
        lv_obj_set_style_text_opa(control_center_controls_, LV_OPA_COVER, 0);
    }

    // Force all text inside the Control Center to be fully opaque (fix: some widgets default to gray/low-opa).
    if (control_center_controls_ != nullptr) {
        // BFS over subtree (avoid recursion depth issues).
        std::vector<lv_obj_t*> stack;
        stack.push_back(control_center_controls_);
        while (!stack.empty()) {
            lv_obj_t* obj = stack.back();
            stack.pop_back();
            if (!obj || !lv_obj_is_valid(obj)) continue;
            lv_obj_set_style_text_color(obj, text_col, 0);
            lv_obj_set_style_text_opa(obj, LV_OPA_COVER, 0);
            uint32_t cnt = lv_obj_get_child_cnt(obj);
            for (uint32_t i = 0; i < cnt; ++i) {
                lv_obj_t* child = lv_obj_get_child(obj, i);
                if (child) stack.push_back(child);
            }
        }
    }

    // Sliders must be re-styled for BOTH themes and use blue+white palette.
    auto style_slider_contrast = [&](lv_obj_t* slider) {
        if (!slider || !lv_obj_is_valid(slider)) return;
        const lv_color_t track = lv_color_white();
        const lv_color_t indicator = accent_blue;
        const lv_color_t knob = lv_color_white();
        const lv_opa_t main_opa = is_dark ? LV_OPA_30 : LV_OPA_70;

        // Main track
        lv_obj_set_style_bg_color(slider, track, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(slider, main_opa, LV_PART_MAIN);
        // Filled indicator
        lv_obj_set_style_bg_color(slider, indicator, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
        // Knob
        lv_obj_set_style_bg_color(slider, knob, LV_PART_KNOB);
        lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_style_border_width(slider, 2, LV_PART_KNOB);
        lv_obj_set_style_border_color(slider, indicator, LV_PART_KNOB);
    };
    style_slider_contrast(control_center_brightness_slider_);
    style_slider_contrast(control_center_volume_slider_);
    style_slider_contrast(control_center_music_mode_sw_);

    // Checkbox blue+white styling (only touches should hit the checkbox widget itself; parent row is non-clickable).
    auto style_checkbox_blue_white = [&](lv_obj_t* cb) {
        if (!cb || !lv_obj_is_valid(cb)) return;

        // Label color
        lv_obj_set_style_text_color(cb, text_col, 0);
        lv_obj_set_style_text_opa(cb, LV_OPA_COVER, 0);

        // Unchecked box: transparent fill + blue border
        lv_obj_set_style_bg_color(cb, lv_color_white(), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(cb, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_border_width(cb, 2, LV_PART_INDICATOR);
        lv_obj_set_style_border_color(cb, accent_blue, LV_PART_INDICATOR);
        lv_obj_set_style_radius(cb, 6, LV_PART_INDICATOR);

        // Checked box: blue fill (border stays blue)
        const lv_style_selector_t ind_checked = (lv_style_selector_t)(LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(cb, accent_blue, ind_checked);
        lv_obj_set_style_bg_opa(cb, LV_OPA_COVER, ind_checked);
    };
    style_checkbox_blue_white(control_center_theme_cb_);

    // Keep theme checkbox state synced with the actual active theme without causing feedback loops.
    SyncControlCenterThemeCheckbox();
    SyncControlCenterMusicModeSwitch();
}

void LcdDisplay::SyncControlCenterMusicModeSwitch() {
    if (!control_center_music_mode_sw_ || !lv_obj_is_valid(control_center_music_mode_sw_)) return;
    if (!control_center_music_mode_label_ || !lv_obj_is_valid(control_center_music_mode_label_)) return;

    int mode = (int)Esp32Music::DISPLAY_MODE_SPECTRUM;
    if (auto* music = Application::GetInstance().GetMusic()) {
        mode = (int)music->GetDisplayMode();
    } else {
        Settings music_settings("music", false);
        mode = music_settings.GetInt("display_mode", (int)Esp32Music::DISPLAY_MODE_SPECTRUM);
    }

    const bool spectrum = (mode == (int)Esp32Music::DISPLAY_MODE_SPECTRUM);
    if (spectrum) lv_obj_add_state(control_center_music_mode_sw_, LV_STATE_CHECKED);
    else lv_obj_clear_state(control_center_music_mode_sw_, LV_STATE_CHECKED);
    lv_label_set_text(control_center_music_mode_label_, spectrum ? "Spectrum" : "Lyrics");
}

void LcdDisplay::ControlCenterMusicModeSwitchEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    lv_obj_t* sw = (lv_obj_t*)lv_event_get_target(e);
    if (!sw) return;

    const bool spectrum = lv_obj_has_state(sw, LV_STATE_CHECKED);
    auto mode = spectrum ? Esp32Music::DISPLAY_MODE_SPECTRUM : Esp32Music::DISPLAY_MODE_LYRICS;

    // Persist
    Settings music_settings("music", true);
    music_settings.SetInt("display_mode", (int)mode);

    // Apply live (if music module exists)
    if (auto* music = Application::GetInstance().GetMusic()) {
        music->SetDisplayMode(mode);
    }

    if (self->control_center_music_mode_label_) {
        lv_label_set_text(self->control_center_music_mode_label_, spectrum ? "Spectrum" : "Lyrics");
    }
}

void LcdDisplay::ControlCenterAnimSetY(void* var, int32_t y) {
    auto* self = static_cast<LcdDisplay*>(var);
    if (!self) return;
    if (self->control_center_panel_ != nullptr) {
        lv_obj_set_y(self->control_center_panel_, (lv_coord_t)y);
    }
    if (self->control_center_panel_top_mask_ != nullptr) {
        lv_obj_set_y(self->control_center_panel_top_mask_, (lv_coord_t)y);
    }
}

void LcdDisplay::SetControlCenterOpen(bool open, bool animate) {
    if (control_center_backdrop_ == nullptr || control_center_panel_ == nullptr) {
        return;
    }
    // Even if the "open" state doesn't change, we might still need to animate/snap the panel
    // to the final position (e.g. after drag-follow the panel can be partially shown).
    control_center_open_ = open;
    control_center_tracking_ = false;
    ESP_LOGI(TAG, "ControlCenter %s", open ? "OPEN" : "CLOSE");

    if (open) {
        lv_obj_remove_flag(control_center_backdrop_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(control_center_backdrop_);
        lv_obj_move_foreground(control_center_panel_);
        if (control_center_panel_top_mask_ != nullptr) {
            lv_obj_move_foreground(control_center_panel_top_mask_);
        }
        // Avoid accidental immediate close when finger releases and backdrop receives a click.
        control_center_ignore_backdrop_until_tick_ = lv_tick_get() + 300;
        // While open, disable gesture targets so they don't steal touches from controls.
        SetControlCenterGestureTargetsEnabled(false);
    }

    lv_coord_t y_from = lv_obj_get_y(control_center_panel_);
    lv_coord_t y_to = open ? 0 : -control_center_panel_height_;
    if (y_from == y_to) {
        // Already at the desired final position.
        if (control_center_panel_top_mask_ != nullptr) {
            lv_obj_set_y(control_center_panel_top_mask_, y_to);
        }
        if (!open) {
            lv_obj_add_flag(control_center_backdrop_, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    if (animate) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, this);
        lv_anim_set_exec_cb(&a, ControlCenterAnimSetY);
        lv_anim_set_values(&a, y_from, y_to);
        lv_anim_set_time(&a, 180);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    } else {
        lv_obj_set_y(control_center_panel_, y_to);
        if (control_center_panel_top_mask_ != nullptr) {
            lv_obj_set_y(control_center_panel_top_mask_, y_to);
        }
    }

    if (!open) {
        if (animate) {
            // Hide after animation (keep visible so the slide-out is shown)
            lv_timer_create(ControlCenterHideBackdropTimerCb, 200, this);
        } else {
            lv_obj_add_flag(control_center_backdrop_, LV_OBJ_FLAG_HIDDEN);
            SetControlCenterGestureTargetsEnabled(true);
        }
    }
}

void LcdDisplay::ControlCenterHideBackdropTimerCb(lv_timer_t* t) {
    auto* self = static_cast<LcdDisplay*>(lv_timer_get_user_data(t));
    if (self && self->control_center_backdrop_) {
        lv_obj_add_flag(self->control_center_backdrop_, LV_OBJ_FLAG_HIDDEN);
        self->SetControlCenterGestureTargetsEnabled(true);
    }
    lv_timer_del(t);
}

void LcdDisplay::SetControlCenterGestureTargetsEnabled(bool enabled) {
    // Gesture zone is an invisible object that can steal touches from controls when panel is flush to top.
    if (control_center_gesture_zone_ != nullptr) {
        if (enabled) {
            lv_obj_remove_flag(control_center_gesture_zone_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(control_center_gesture_zone_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    // We attached gesture callbacks to these; disable their clickability while open.
    if (top_bar_ != nullptr) {
        if (enabled) {
            lv_obj_add_flag(top_bar_, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_clear_flag(top_bar_, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    if (status_bar_ != nullptr) {
        if (enabled) {
            lv_obj_add_flag(status_bar_, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_clear_flag(status_bar_, LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

void LcdDisplay::ControlCenterGestureEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;

    lv_indev_t* indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        // Detect swipe-from-top to open
        self->control_center_tracking_ = (!self->control_center_open_);
        self->control_center_pending_open_ = false;
        self->control_center_start_point_ = p;
    } else if (code == LV_EVENT_PRESSING) {
        if (!self->control_center_tracking_) return;
        // Only accept if gesture started near the top edge
        if (self->control_center_start_point_.y > 80) {
            self->control_center_tracking_ = false;
            return;
        }
        // Gesture detection only; animation handled separately on release.
        lv_coord_t dy = (lv_coord_t)(p.y - self->control_center_start_point_.y);
        if (dy >= 35) {
            self->control_center_pending_open_ = true;
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (self->control_center_tracking_ && self->control_center_pending_open_) {
            // Swipe completed -> animate fully open
            self->SetControlCenterOpen(true, true);
        }
        self->control_center_tracking_ = false;
        self->control_center_pending_open_ = false;
    }
}

void LcdDisplay::ControlCenterBackdropEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    if (lv_tick_get() < self->control_center_ignore_backdrop_until_tick_) {
        return;
    }
    self->SetControlCenterOpen(false, true);
}

void LcdDisplay::ControlCenterPanelEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    if (!self->control_center_open_) return;

    // Don't interfere with interactions on child controls (checkbox/slider).
    // Only handle gestures when the event target is the panel itself.
    lv_obj_t* target = (lv_obj_t*)lv_event_get_target(e);
    if (target != self->control_center_panel_) {
        return;
    }

    lv_indev_t* indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        // Detect swipe-up to close while panel is open
        self->control_center_tracking_ = true;
        self->control_center_pending_close_ = false;
        self->control_center_start_point_ = p;
    } else if (code == LV_EVENT_PRESSING) {
        if (!self->control_center_tracking_) return;
        // Gesture detection only; animation handled separately on release.
        lv_coord_t dy = (lv_coord_t)(p.y - self->control_center_start_point_.y);
        if (dy <= -35) {
            self->control_center_pending_close_ = true;
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (self->control_center_tracking_ && self->control_center_pending_close_) {
            self->SetControlCenterOpen(false, true);
        }
        self->control_center_tracking_ = false;
        self->control_center_pending_close_ = false;
    }
}

void LcdDisplay::ControlCenterThemeCheckboxEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;
    if (self->control_center_theme_updating_) return;
    // LVGL may emit VALUE_CHANGED twice (press/release or redraw side-effects). Debounce it.
    uint32_t now = lv_tick_get();
    if (now < self->control_center_theme_ignore_until_tick_) return;
    if (self->control_center_theme_apply_in_flight_) return;

    lv_obj_t* cb = (lv_obj_t*)lv_event_get_target(e);
    // Don't trust LVGL checkbox state here: it can be unstable during redraw/theme restyle and may
    // cause double-fire / wrong direction. Instead, toggle based on current theme.
    bool current_dark = (self->GetTheme() != nullptr && self->GetTheme()->name() == "dark");
    bool desired_dark = !current_dark;

    // Apply theme asynchronously to avoid re-entrancy quirks where the checkbox may visually "bounce".
    struct ThemeAsyncCtx {
        LcdDisplay* display;
        lv_obj_t* cb;
        bool desired_dark;
    };
    self->control_center_theme_apply_in_flight_ = true;
    self->control_center_theme_ignore_until_tick_ = now + 700; // ms
    auto* ctx = new ThemeAsyncCtx{self, cb, desired_dark};
    lv_async_call(ControlCenterApplyThemeAsync, ctx);
}

void LcdDisplay::ControlCenterApplyThemeAsync(void* user_data) {
    struct ThemeAsyncCtx {
        LcdDisplay* display;
        lv_obj_t* cb;
        bool desired_dark;
    };
    auto* ctx = static_cast<ThemeAsyncCtx*>(user_data);
    if (!ctx) return;

    auto* self = ctx->display;
    if (self) {
        bool desired_dark = ctx->desired_dark;
        ESP_LOGI(TAG, "ControlCenter theme toggle -> %s", desired_dark ? "dark" : "light");
        const char* theme_name = desired_dark ? "dark" : "light";
        if (auto* theme = LvglThemeManager::GetInstance().GetTheme(theme_name)) {
            self->SetTheme(theme);
        }
    }

    // Force the switch state to the intended value (in case LVGL re-drew it during theme switch).
    if (ctx->cb && lv_obj_is_valid(ctx->cb) && self) {
        bool desired_dark = ctx->desired_dark;
        self->control_center_theme_updating_ = true;
        if (desired_dark) lv_obj_add_state(ctx->cb, LV_STATE_CHECKED);
        else lv_obj_clear_state(ctx->cb, LV_STATE_CHECKED);
        self->control_center_theme_updating_ = false;
        self->control_center_theme_ignore_until_tick_ = lv_tick_get() + 700;
    }
    if (self) {
        self->control_center_theme_apply_in_flight_ = false;
    }
    delete ctx;
}

void LcdDisplay::ControlCenterBrightnessSliderEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;

    lv_obj_t* slider = (lv_obj_t*)lv_event_get_target(e);
    int v = lv_slider_get_value(slider);
    if (v < 0) v = 0;
    if (v > 100) v = 100;

    auto* pct_label = static_cast<lv_obj_t*>(lv_obj_get_user_data(slider));
    if (pct_label) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d%%", v);
        lv_label_set_text(pct_label, buf);
    }

    auto* bl = Board::GetInstance().GetBacklight();
    if (bl) {
        bool permanent = (lv_event_get_code(e) == LV_EVENT_RELEASED);
        bl->SetBrightness((uint8_t)v, permanent);
    }
}

void LcdDisplay::ControlCenterVolumeSliderEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;

    lv_obj_t* slider = (lv_obj_t*)lv_event_get_target(e);
    int v = lv_slider_get_value(slider);
    if (v < 0) v = 0;
    if (v > 100) v = 100;

    auto* pct_label = static_cast<lv_obj_t*>(lv_obj_get_user_data(slider));
    if (pct_label) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d%%", v);
        lv_label_set_text(pct_label, buf);
    }

    auto* codec = Board::GetInstance().GetAudioCodec();
    if (codec) {
        bool permanent = (lv_event_get_code(e) == LV_EVENT_RELEASED);
        codec->SetOutputVolume(v, permanent);
    }
}

void LcdDisplay::SetHideSubtitle(bool hide) {
    DisplayLockGuard lock(this);
    hide_subtitle_ = hide;
    
    // Immediately update UI visibility based on the setting
    if (bottom_bar_ != nullptr) {
        if (hide) {
            lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
        }
    }
}


// ===================== MUSIC/FFT IMPLEMENTATION (ported) =====================
void LcdDisplay::SetMusicInfo(const char* song_name) {
    // Lưu lại vào biến để DetectSourceFromInfo() dùng
    if (song_name != nullptr)
        music_info_ = song_name;
    else
        music_info_.clear();

#if CONFIG_USE_WECHAT_MESSAGE_STYLE
    // In WeChat mode, do not display the song name, keep the original chat functionality
    return;
#else
    // Non-WeChat mode: display the song name below the emoji
    DisplayLockGuard lock(this);

    // Nếu đang có UI FFT + nhạc trên canvas → update trực tiếp vào label
    if (canvas_ != nullptr && music_root_ != nullptr && lv_obj_is_valid(canvas_)) {
        std::string text = song_name ? song_name : "";
        std::string line1, line2;

        size_t pos = text.find('\n');
        if (pos != std::string::npos) {
            line1 = text.substr(0, pos);
            line2 = text.substr(pos + 1);
        } else {
            line1 = text;
            line2.clear();
        }

        // ==========================
        // 🎵 DÒNG 1 — TITLE (scroll)
        // ==========================
        if (music_title_label_ && lv_obj_is_valid(music_title_label_)) {
            lv_label_set_text(music_title_label_, line1.c_str());
            lv_label_set_long_mode(music_title_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
            lv_obj_set_width(music_title_label_, canvas_width_ - 40);
        }

        // ==========================
        // 🎶 DÒNG 2 — SUBINFO (scroll)
        // ==========================
        if (music_subinfo_label_ && lv_obj_is_valid(music_subinfo_label_)) {
            lv_label_set_text(music_subinfo_label_, line2.c_str());
            lv_label_set_long_mode(music_subinfo_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
            lv_obj_set_width(music_subinfo_label_, canvas_width_ - 40);
        }

        // Nếu rỗng → clear chat bubble
        if ((!song_name || strlen(song_name) == 0) && chat_message_label_) {
            lv_label_set_text(chat_message_label_, "");
        }

        return;  // ⬅️ RẤT QUAN TRỌNG — không để UI chat override
    }

    // ==========================
    // Không có FFT → hiển thị kiểu cũ
    // ==========================
    if (chat_message_label_ == nullptr) return;

    if (song_name != nullptr && strlen(song_name) > 0) {
        std::string music_text = "";
        music_text += song_name;
        lv_label_set_text(chat_message_label_, music_text.c_str());
        
        // Ensure emoji_label_ and chat_message_label_ are visible, and preview_image_ is hidden
        if (emoji_label_ != nullptr) {
            lv_obj_clear_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (preview_image_ != nullptr) {
            lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        // Clear the song name display
        lv_label_set_text(chat_message_label_, "");
    }
#endif
}
LcdDisplay::DisplaySourceType LcdDisplay::DetectSourceFromInfo() const {
    std::string s = music_info_;
    for (auto &c : s) c = tolower(c);

    // 1) Nhận diện Radio trước
    if (s.find("radio") != std::string::npos ||
        s.find("fm")    != std::string::npos)
        return DisplaySourceType::RADIO;

    // 2) Nhận diện Online trước
	if (s.rfind("ONLINE:", 0) == 0)
    return DisplaySourceType::ONLINE;

    if (s.find("online") != std::string::npos ||
        s.find("http")   != std::string::npos ||
        s.find("rtmp")   != std::string::npos ||
        s.find("m3u")    != std::string::npos)
        return DisplaySourceType::ONLINE;

    // 3) SD-card (chỉ khi REAL PLAYING)
    Esp32SdMusic* sd = get_sd_player();
    if (sd && sd->getState() == Esp32SdMusic::PlayerState::Playing)
        return DisplaySourceType::SD_CARD;

    // 4) Default
    return DisplaySourceType::NONE;
}
void LcdDisplay::StartFFT() {
    ESP_LOGI(TAG, "Starting LcdDisplay with periodic data updates");

    // Lazy init FFT buffers (ported behavior)
    if (bar_max_hight_ == 0) {
        bar_max_hight_ = height_ / 2;
    }

    if (fft_real_ == nullptr) {
        fft_real_ = (float*)heap_caps_malloc(LCD_FFT_SIZE * sizeof(float), MALLOC_CAP_SPIRAM);
    }
    if (fft_imag_ == nullptr) {
        fft_imag_ = (float*)heap_caps_malloc(LCD_FFT_SIZE * sizeof(float), MALLOC_CAP_SPIRAM);
    }
    if (hanning_window_float_ == nullptr) {
        hanning_window_float_ = (float*)heap_caps_malloc(LCD_FFT_SIZE * sizeof(float), MALLOC_CAP_SPIRAM);
        if (hanning_window_float_) {
            for (int i = 0; i < LCD_FFT_SIZE; i++) {
                hanning_window_float_[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * (float)i / (float)(LCD_FFT_SIZE - 1)));
            }
        }
    }

    if (audio_data_ == nullptr) {
        audio_data_ = (int16_t*)heap_caps_malloc(sizeof(int16_t) * 1152, MALLOC_CAP_SPIRAM);
        if (audio_data_) memset(audio_data_, 0, sizeof(int16_t) * 1152);
    }
    if (frame_audio_data_ == nullptr) {
        frame_audio_data_ = (int16_t*)heap_caps_malloc(sizeof(int16_t) * 1152, MALLOC_CAP_SPIRAM);
        if (frame_audio_data_) memset(frame_audio_data_, 0, sizeof(int16_t) * 1152);
    }

    
    vTaskDelay(pdMS_TO_TICKS(500));

    // Create a periodic update task
    fft_task_should_stop_ = false;  // Reset the stop flag
    xTaskCreatePinnedToCore(
        periodicUpdateTaskWrapper,
        "display_fft",      // Task name
        1024 * 3,           // Stack size
        this,               // Parameter
        1,                  // Priority
        &fft_task_handle_,   // Save to member variable
        0                   // Run on core 0
    );
}
void LcdDisplay::StopFFT() {
    ESP_LOGI(TAG, "Stopping FFT display");
    
    // Stop the FFT display task
    if (fft_task_handle_ != nullptr) {
        ESP_LOGI(TAG, "Stopping FFT display task");
        fft_task_should_stop_ = true;  // Set the stop flag
        
        // Wait for the task to stop (wait up to 1 second)
        int wait_count = 0;
        while (fft_task_handle_ != nullptr && wait_count < 100) {
            vTaskDelay(pdMS_TO_TICKS(10));
            wait_count++;
        }
        
        if (fft_task_handle_ != nullptr) {
            ESP_LOGW(TAG, "FFT task did not stop gracefully, force deleting");
            vTaskDelete(fft_task_handle_);
            fft_task_handle_ = nullptr;
        } else {
            ESP_LOGI(TAG, "FFT display task stopped successfully");
        }
    }
    
    // Use the display lock to protect all operations
    DisplayLockGuard lock(this);
    
    // Reset FFT state variables
    fft_data_ready_ = false;
    audio_display_last_update_ = 0;
    
    // Reset the heights of the spectrum bars
    memset(current_heights, 0, sizeof(current_heights));
    
    // Reset the average power spectrum data
    for (int i = 0; i < LCD_FFT_SIZE/2; i++) {
        avg_power_spectrum[i] = -25.0f;
    }
    
    // Delete the FFT canvas object to restore the original UI
    if (canvas_ != nullptr) {
        lv_obj_del(canvas_);
        canvas_ = nullptr;
        ESP_LOGI(TAG, "FFT canvas deleted");
    }

    // Remove close button (if any)
    if (fft_close_btn_ != nullptr && lv_obj_is_valid(fft_close_btn_)) {
        lv_obj_del(fft_close_btn_);
    }
    fft_close_btn_ = nullptr;
	
	// =============================================
	// XÓA HOÀN TOÀN UI NHẠC (tránh bị đọng label)
	// =============================================
	if (music_root_ && lv_obj_is_valid(music_root_)) {
		lv_obj_del(music_root_);     // delete toàn bộ nhóm UI nhạc
		ESP_LOGI(TAG, "Music UI deleted");
	}
	
	// =========================
	// RESET MUSIC UI POINTERS
	// =========================
	music_root_          = nullptr;
	music_title_label_   = nullptr;
	music_date_label_    = nullptr;
	music_bar_           = nullptr;
	music_time_left_     = nullptr;
	music_time_total_    = nullptr;
	music_time_remain_   = nullptr;    
	music_subinfo_label_ = nullptr;
	music_next_line_     = nullptr;
    
    // Free the canvas buffer memory
    if (canvas_buffer_ != nullptr) {
        heap_caps_free(canvas_buffer_);
        canvas_buffer_ = nullptr;
        ESP_LOGI(TAG, "FFT canvas buffer freed");
    }
    
    // Reset canvas dimension variables
    canvas_width_ = 0;
    canvas_height_ = 0;
	
	// Ẩn các label nhạc nếu vẫn còn tồn tại (trường hợp canvas bị xóa nhưng label vẫn hiện)
    if (music_title_label_)   lv_obj_add_flag(music_title_label_, LV_OBJ_FLAG_HIDDEN);
    if (music_date_label_)    lv_obj_add_flag(music_date_label_, LV_OBJ_FLAG_HIDDEN);
    if (music_bar_)           lv_obj_add_flag(music_bar_, LV_OBJ_FLAG_HIDDEN);
    if (music_time_left_)     lv_obj_add_flag(music_time_left_, LV_OBJ_FLAG_HIDDEN);
    if (music_time_total_)    lv_obj_add_flag(music_time_total_, LV_OBJ_FLAG_HIDDEN);
    if (music_time_remain_)   lv_obj_add_flag(music_time_remain_, LV_OBJ_FLAG_HIDDEN);
    if (music_subinfo_label_) lv_obj_add_flag(music_subinfo_label_, LV_OBJ_FLAG_HIDDEN);
    if (music_next_line_)     lv_obj_add_flag(music_next_line_, LV_OBJ_FLAG_HIDDEN);

	
	// Hiện lại emoji khi thoát giao diện nhạc
    if (emoji_label_) lv_obj_clear_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
    if (emoji_image_) lv_obj_clear_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
    
    ESP_LOGI(TAG, "FFT display stopped, original UI restored");
}
void LcdDisplay::periodicUpdateTaskWrapper(void* arg) {
    auto self = static_cast<LcdDisplay*>(arg);
    self->periodicUpdateTask();
}

void LcdDisplay::periodicUpdateTask() {
    ESP_LOGI(TAG, "FFT periodicUpdateTask started");

    // Create canvas once (must be under LVGL/display lock).
    {
        DisplayLockGuard lock(this);
        int32_t status_h = 0;
        if (status_bar_ && lv_obj_is_valid(status_bar_)) {
            status_h = lv_obj_get_height(status_bar_);
        }
        create_canvas(status_h);

        // Hide emoji while FFT canvas is active (restored in StopFFT()).
        if (emoji_label_) lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        if (emoji_image_) lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
    }

    // Main loop: compute FFT + refresh UI.
    while (!fft_task_should_stop_) {
        // Build FFT data from the latest PCM snapshot.
        processAudioData();

        // Draw if ready (LVGL ops must be locked).
        {
            DisplayLockGuard lock(this);
            drawSpectrumIfReady();

            // If SD music UI labels exist, update time strings (also keeps ms_to_time_string() used).
            Esp32SdMusic* sd = get_sd_player();
            if (sd && music_time_left_ && music_time_total_ &&
                lv_obj_is_valid(music_time_left_) && lv_obj_is_valid(music_time_total_)) {
                auto prog = sd->updateProgress();
                auto pos_s = ms_to_time_string(prog.position_ms);
                auto dur_s = ms_to_time_string(prog.duration_ms);
                lv_label_set_text(music_time_left_, pos_s.c_str());
                lv_label_set_text(music_time_total_, dur_s.c_str());
            }

            if (canvas_ && lv_obj_is_valid(canvas_)) {
                lv_obj_invalidate(canvas_);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(30));
    }

    ESP_LOGI(TAG, "FFT periodicUpdateTask stopping");
    fft_task_handle_ = nullptr;  // Let StopFFT() know we're done
    vTaskDelete(nullptr);
}

void LcdDisplay::create_canvas(int32_t status_bar_height) {
    DisplayLockGuard lock(this);
    if (canvas_ != nullptr) {
        lv_obj_del(canvas_);
    }
    if (fft_close_btn_ != nullptr && lv_obj_is_valid(fft_close_btn_)) {
        lv_obj_del(fft_close_btn_);
    }
    fft_close_btn_ = nullptr;
    if (canvas_buffer_ != nullptr) {
        heap_caps_free(canvas_buffer_);
        canvas_buffer_ = nullptr;
    }

    // int status_bar_height=lv_obj_get_height(status_bar_);
    ESP_LOGI(TAG, "Status bar height: %d", status_bar_height);
    canvas_width_=width_;
    canvas_height_=height_-status_bar_height;
    ESP_LOGI(TAG, "Creating canvas with width: %d, height: %d", canvas_width_, canvas_height_);

    canvas_buffer_=(uint16_t*)heap_caps_malloc(canvas_width_ * canvas_height_ * sizeof(uint16_t), MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    if (canvas_buffer_ == nullptr) {
        ESP_LOGE(TAG, "Failed to allocate canvas buffer");
        return;
    }
    ESP_LOGI(TAG, "canvas buffer allocated successfully");  
    canvas_ = lv_canvas_create(lv_scr_act());
    lv_canvas_set_buffer(canvas_, canvas_buffer_, canvas_width_, canvas_height_, LV_COLOR_FORMAT_RGB565);
    ESP_LOGI(TAG,"width: %d, height: %d", width_, height_);

    

    lv_obj_set_pos(canvas_, 0, status_bar_height);
    lv_obj_set_size(canvas_, canvas_width_, canvas_height_);
    lv_canvas_fill_bg(canvas_, lv_color_make(0, 0, 0), LV_OPA_TRANSP);
    lv_obj_move_foreground(canvas_);
    ESP_LOGI(TAG, "canvas created successfully");  

    // Close button on Spectrum/FFT screen (top-right)
    fft_close_btn_ = lv_btn_create(lv_scr_act());
    lv_obj_set_size(fft_close_btn_, 44, 44);
    lv_obj_set_style_radius(fft_close_btn_, 22, 0);
    // Make it visible on black FFT background: light button with subtle blue border
    lv_obj_set_style_border_width(fft_close_btn_, 2, 0);
    lv_obj_set_style_border_color(fft_close_btn_, lv_color_make(0x33, 0x7A, 0xFF), 0); // accent blue
    lv_obj_set_style_bg_color(fft_close_btn_, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(fft_close_btn_, LV_OPA_70, 0);
    lv_obj_set_style_pad_all(fft_close_btn_, 0, 0);
    lv_obj_align(fft_close_btn_, LV_ALIGN_TOP_RIGHT, -10, status_bar_height + 10);
    lv_obj_add_event_cb(fft_close_btn_, FftCloseBtnEventCb, LV_EVENT_CLICKED, this);
    lv_obj_t* xlbl = lv_label_create(fft_close_btn_);
    lv_label_set_text(xlbl, FONT_AWESOME_XMARK);
    lv_obj_center(xlbl);
    lv_obj_set_style_text_color(xlbl, lv_color_black(), 0);
    // Force icon font, otherwise glyph may not exist and you only see the gray button.
    if (auto* theme = static_cast<LvglTheme*>(current_theme_)) {
        lv_obj_set_style_text_font(xlbl, theme->icon_font()->font(), 0);
    }
    lv_obj_move_foreground(fft_close_btn_);

    // If Control Center is currently open, keep it on top.
    // This prevents auto-next track (which recreates FFT canvas) from covering the Control Center UI.
    if (control_center_open_ && control_center_backdrop_ != nullptr &&
        lv_obj_is_valid(control_center_backdrop_) &&
        !lv_obj_has_flag(control_center_backdrop_, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_move_foreground(control_center_backdrop_);
    }
}

void LcdDisplay::FftCloseBtnEventCb(lv_event_t* e) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
    if (!self) return;

    // Close overlays and stop FFT UI immediately (visual exit to main screen)
    self->SetControlCenterOpen(false, false);
    self->SetRoadmapOpen(false, false);
    self->SetSdMusicListOpen(false, false);
    self->SetRadioListOpen(false, false);
    self->StopFFT();

    // Stop any active playback on the main application task (avoid blocking LVGL)
    Application::GetInstance().Schedule([] {
        if (auto* sd = get_sd_player()) {
            sd->stop();
        }
        if (auto* radio = Application::GetInstance().GetRadio()) {
            radio->Stop();
        }
        if (auto* music = Application::GetInstance().GetMusic()) {
            music->StopStreaming();
        }
    });
}
void LcdDisplay::drawSpectrumIfReady() {
    if (fft_data_ready_) {
        draw_spectrum(avg_power_spectrum, LCD_FFT_SIZE/2);
        fft_data_ready_ = false;
    }
}
void LcdDisplay::draw_spectrum(float *power_spectrum,int fft_size){
    const int bartotal=BAR_COL_NUM;
    int bar_height;
    const int bar_max_height = bar_max_hight_;
    const int bar_width=canvas_width_/bartotal;
    int x_pos=0;
    int y_pos = (canvas_height_) - 1;

    float magnitude[bartotal]={0};
    float max_magnitude=0;

    const float MIN_DB = -25.0f;
    const float MAX_DB = 0.0f;
    
    for (int bin = 0; bin < bartotal; bin++) {
        int start = bin * (fft_size / bartotal);
        int end = (bin+1) * (fft_size / bartotal);
        magnitude[bin] = 0;
        int count=0;
        for (int k = start; k < end; k++) {
            magnitude[bin] += sqrt(power_spectrum[k]);
            count++;
        }
        if(count>0){
            magnitude[bin] /= count;
        }
      

        if (magnitude[bin] > max_magnitude) max_magnitude = magnitude[bin];
    }


    magnitude[1]=magnitude[1]*0.6;
    magnitude[2]=magnitude[2]*0.7;
    magnitude[3]=magnitude[3]*0.8;
    magnitude[4]=magnitude[4]*0.8;
    magnitude[5]=magnitude[5]*0.9;

    for (int bin = 1; bin < bartotal; bin++) {
        
        if (magnitude[bin] > 0.0f && max_magnitude > 0.0f) {
            // Relative dB value: 20 * log10(magnitude/ref_level)
            magnitude[bin] = 20.0f * log10f(magnitude[bin] / max_magnitude+ 1e-10);
        } else {
            magnitude[bin] = MIN_DB;
        }
        if (magnitude[bin] > max_magnitude) max_magnitude = magnitude[bin];
    }

    std::fill_n(canvas_buffer_, canvas_width_ * canvas_height_, (uint16_t)0x0000);
    
    // Skip the DC component (k=0)
    for (int k = 1; k < bartotal; k++) {
        x_pos=canvas_width_/bartotal*(k-1);
        float mag=(magnitude[k] - MIN_DB) / (MAX_DB - MIN_DB);
        mag = std::max(0.0f, std::min(1.0f, mag));
        bar_height=int(mag*(bar_max_height));
        
        int color=get_bar_color(k);
        draw_bar(x_pos,y_pos,bar_width,bar_height, color,k-1);
        //printf("x: %d, y: %d,\n", x_pos, bar_height);
    }

}
uint16_t LcdDisplay::get_bar_color(int x_pos) {
    // Tăng offset theo thời gian để màu chạy
    static float hue_offset = 0.0f;
    hue_offset += 0.1f;       // tốc độ chạy màu (có thể chỉnh 0.3 → 2.0)

    if (hue_offset >= 360.0f)
        hue_offset -= 360.0f;

    // Hue tổng = hue theo cột + offset
    float base_hue = (float)x_pos * (240.0f / 40.0f);   // blue → red
    float h = fmodf(base_hue + hue_offset, 360.0f);     // hue chạy

    float s = 1.0f;
    float v = 1.0f;
    float c = v * s;

    float hh = h / 60.0f;
    float x = c * (1.0f - fabsf(fmodf(hh, 2.0f) - 1.0f));

    float r1 = 0, g1 = 0, b1 = 0;

    int region = (int)hh;
    switch (region) {
        case 0: r1 = c; g1 = x; b1 = 0; break;
        case 1: r1 = x; g1 = c; b1 = 0; break;
        case 2: r1 = 0; g1 = c; b1 = x; break;
        case 3: r1 = 0; g1 = x; b1 = c; break;
        case 4: r1 = x; g1 = 0; b1 = c; break;
        default:r1 = c; g1 = 0; b1 = x; break;
    }

    float m = v - c;
    float rf = r1 + m;
    float gf = g1 + m;
    float bf = b1 + m;

    uint8_t r = (uint8_t)(rf * 31);
    uint8_t g = (uint8_t)(gf * 63);
    uint8_t b = (uint8_t)(bf * 31);

    return (r << 11) | (g << 5) | b;
}
void LcdDisplay::draw_bar(int x,int y,int bar_width,int bar_height,uint16_t color,int bar_index){

    const int block_space=2;
    const int block_x_size=bar_width-block_space;
    const int block_y_size=4;
    
    int blocks_per_col=(bar_height/(block_y_size+block_space));
    int start_x=(block_x_size+block_space)/2+x;
    
    if(current_heights[bar_index]<bar_height) 
    {
        current_heights[bar_index]=bar_height;
    }
    else{
        int fall_speed=2;
        current_heights[bar_index]=current_heights[bar_index]-fall_speed;
        if(current_heights[bar_index]>(block_y_size+block_space)) 
        draw_block(start_x,canvas_height_-current_heights[bar_index],block_x_size,block_y_size,color,bar_index);

    }
   
    draw_block(start_x,canvas_height_-1,block_x_size,block_y_size,color,bar_index);

    for(int j=1;j<blocks_per_col;j++){
        
        int start_y=j*(block_y_size+block_space);
        draw_block(start_x,canvas_height_-start_y,block_x_size,block_y_size,color,bar_index); 
        
    }
}
void LcdDisplay::draw_block(int x,int y,int block_x_size,int block_y_size,uint16_t color,int bar_index){
    for (int row = y; row > y-block_y_size;row--) {
        // Draw one row at a time
        uint16_t* line_start = &canvas_buffer_[row * canvas_width_ + x];
        std::fill_n(line_start, block_x_size, color);
    }
}
int16_t* LcdDisplay::MakeAudioBuffFFT(size_t sample_count) {
    if (final_pcm_data_fft_ == nullptr) {
        final_pcm_data_fft_ = (int16_t *)heap_caps_malloc( sample_count, MALLOC_CAP_SPIRAM);
    }
    return final_pcm_data_fft_;
}
void LcdDisplay::FeedAudioDataFFT(int16_t* data, size_t sample_count) {
    // Copy PCM data for FFT display
    memcpy( final_pcm_data_fft_, data, sample_count);
}
void LcdDisplay::ReleaseAudioBuffFFT(int16_t* buffer) {
    if (final_pcm_data_fft_ != nullptr) {
        heap_caps_free(final_pcm_data_fft_);
        final_pcm_data_fft_ = nullptr;
    }
}
void LcdDisplay::processAudioData() {
    if(final_pcm_data_fft_ != nullptr) {
        if(audio_display_last_update_ <= 2) {
            memcpy(audio_data_, final_pcm_data_fft_, sizeof(int16_t) * 1152);
            for(int i = 0; i < 1152; i++) {
                frame_audio_data_[i] += audio_data_[i];
            }
            audio_display_last_update_++;
        } else {
            const int HOP_SIZE = LCD_FFT_SIZE;
            const int NUM_SEGMENTS = 1 + (1152 - LCD_FFT_SIZE) / HOP_SIZE;

            for (int seg = 0; seg < NUM_SEGMENTS; seg++) {
                int start = seg * HOP_SIZE;
                if (start + LCD_FFT_SIZE > 1152) break;

                // Prepare the current segment data
                for (int i = 0; i < LCD_FFT_SIZE; i++) {
                    int idx = start + i;
                    float sample = frame_audio_data_[idx] / 32768.0f;
                    fft_real_[i] = sample * hanning_window_float_[i];
                    fft_imag_[i] = 0.0f;
                }

                compute(fft_real_, fft_imag_, LCD_FFT_SIZE, true);

                // Calculate and accumulate the power spectrum (double-sided)
                for (int i = 0; i < LCD_FFT_SIZE / 2; i++) {
                    avg_power_spectrum[i] += fft_real_[i] * fft_real_[i] + fft_imag_[i] * fft_imag_[i]; // Power = amplitude squared
                }
            }

            // Compute the average
            for (int i = 0; i < LCD_FFT_SIZE / 2; i++) {
                avg_power_spectrum[i] /= NUM_SEGMENTS;
            }

            audio_display_last_update_ = 0;
            fft_data_ready_ = true;
            memset(frame_audio_data_, 0, sizeof(int16_t) * 1152);
        }
    } else {
        ESP_LOGI(TAG, "audio_data_ is nullptr");
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
void LcdDisplay::compute(float* real, float* imag, int n, bool forward) {
    // Bit-reversal permutation
    int j = 0;
    for (int i = 0; i < n; i++) {
        if (j > i) {
            std::swap(real[i], real[j]);
            std::swap(imag[i], imag[j]);
        }
        
        int m = n >> 1;
        while (m >= 1 && j >= m) {
            j -= m;
            m >>= 1;
        }
        j += m;
    }

    // FFT computation
    for (int s = 1; s <= (int)log2(n); s++) {
        int m = 1 << s;
        int m2 = m >> 1;
        float w_real = 1.0f;
        float w_imag = 0.0f;
        float angle = (forward ? -2.0f : 2.0f) * M_PI / m;
        float wm_real = cosf(angle);
        float wm_imag = sinf(angle);
        
        for (int j = 0; j < m2; j++) {
            for (int k = j; k < n; k += m) {
                int k2 = k + m2;
                float t_real = w_real * real[k2] - w_imag * imag[k2];
                float t_imag = w_real * imag[k2] + w_imag * real[k2];
                
                real[k2] = real[k] - t_real;
                imag[k2] = imag[k] - t_imag;
                real[k] += t_real;
                imag[k] += t_imag;
            }
            
            float w_temp = w_real;
            w_real = w_real * wm_real - w_imag * wm_imag;
            w_imag = w_temp * wm_imag + w_imag * wm_real;
        }
    }
    
    // Scale for forward transform
    if (forward) {
        for (int i = 0; i < n; i++) {
            real[i] /= n;
            imag[i] /= n;
        }
    }
}
