
#include "config.h"
#include "custom_lcd_display.h"
#include "lcd_display.h"
#include "assets/lang_config.h"
#include "settings.h"
#include "board.h"
#include "display/lvgl_display/lvgl_theme.h"
#include "audio_codec.h"
#include <font_awesome.h>

#include <vector>
#include <cstring>
#include <string>
#include <esp_lcd_panel_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <esp_log.h>
#include <esp_err.h>
#include <esp_lvgl_port.h>
#include <esp_timer.h>
#include <lvgl.h>

#define TAG "CustomLcdDisplay"


static SemaphoreHandle_t trans_done_sem = NULL;
static uint16_t *trans_act;
static uint16_t *trans_buf_1;
static uint16_t *trans_buf_2;

bool CustomLcdDisplay::lvgl_port_flush_io_ready_callback(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t *edata, void *user_ctx)
{
    BaseType_t taskAwake = pdFALSE;
    lv_display_t *disp_drv = (lv_display_t *)user_ctx;
    assert(disp_drv != NULL);
    if (trans_done_sem) {
        xSemaphoreGiveFromISR(trans_done_sem, &taskAwake);
    }
    return false;
}

void CustomLcdDisplay::lvgl_port_flush_callback(lv_display_t *drv, const lv_area_t *area, uint8_t *color_map)
{
    assert(drv != NULL);
    esp_lcd_panel_handle_t panel_handle = (esp_lcd_panel_handle_t)lv_display_get_driver_data(drv);
    assert(panel_handle != NULL);

    size_t len = lv_area_get_size(area);
    lv_draw_sw_rgb565_swap(color_map, len);

    const int x_start = area->x1;
    const int x_end = area->x2;
    const int y_start = area->y1;
    const int y_end = area->y2;
    const int width = x_end - x_start + 1;
    const int height = y_end - y_start + 1;
    
    int32_t hor_res = lv_display_get_horizontal_resolution(drv);
    int32_t ver_res = lv_display_get_vertical_resolution(drv);

    // printf("hor_res: %ld, ver_res: %ld\r\n", hor_res, ver_res);
    // printf("x_start: %d, x_end: %d, y_start: %d, y_end: %d, width: %d, height: %d\r\n", x_start, x_end, y_start, y_end, width, height);
    uint16_t *from = (uint16_t *)color_map;
    uint16_t *to = NULL;

    if (DISPLAY_TRANS_SIZE > 0) {
        assert(trans_buf_1 != NULL);

        int x_draw_start = 0;
        int x_draw_end = 0;
        int y_draw_start = 0;
        int y_draw_end = 0;
        int trans_count = 0;

        trans_act = trans_buf_1;
        lv_display_rotation_t rotate = LV_DISPLAY_ROTATION;

        int x_start_tmp = 0;
        int x_end_tmp = 0;
        int max_width = 0;
        int trans_width = 0;

        int y_start_tmp = 0;
        int y_end_tmp = 0;
        int max_height = 0;
        int trans_height = 0;

        if (LV_DISPLAY_ROTATION_270 == rotate || LV_DISPLAY_ROTATION_90 == rotate) {
            max_width = ((DISPLAY_TRANS_SIZE / height) > width) ? (width) : (DISPLAY_TRANS_SIZE / height);
            trans_count = width / max_width + (width % max_width ? (1) : (0));

            x_start_tmp = x_start;
            x_end_tmp = x_end;
        } else {
            max_height = ((DISPLAY_TRANS_SIZE / width) > height) ? (height) : (DISPLAY_TRANS_SIZE / width);
            trans_count = height / max_height + (height % max_height ? (1) : (0));

            y_start_tmp = y_start;
            y_end_tmp = y_end;
        }

        for (int i = 0; i < trans_count; i++) {

            if (LV_DISPLAY_ROTATION_90 == rotate) {
                trans_width = (x_end - x_start_tmp + 1) > max_width ? max_width : (x_end - x_start_tmp + 1);
                x_end_tmp = (x_end - x_start_tmp + 1) > max_width ? (x_start_tmp + max_width - 1) : x_end;
            } else if (LV_DISPLAY_ROTATION_270 == rotate) {
                trans_width = (x_end_tmp - x_start + 1) > max_width ? max_width : (x_end_tmp - x_start + 1);
                x_start_tmp = (x_end_tmp - x_start + 1) > max_width ? (x_end_tmp - trans_width + 1) : x_start;
            } else if (LV_DISPLAY_ROTATION_0 == rotate) {
                trans_height = (y_end - y_start_tmp + 1) > max_height ? max_height : (y_end - y_start_tmp + 1);
                y_end_tmp = (y_end - y_start_tmp + 1) > max_height ? (y_start_tmp + trans_height - 1) : y_end;
            } else {
                trans_height = (y_end_tmp - y_start + 1) > max_height ? max_height : (y_end_tmp - y_start + 1);
                y_start_tmp = (y_end_tmp - y_start + 1) > max_height ? (y_end_tmp - max_height + 1) : y_start;
            }

            trans_act = (trans_act == trans_buf_1) ? (trans_buf_2) : (trans_buf_1);
            to = trans_act;

            switch (rotate) {
            case LV_DISPLAY_ROTATION_90:
                for (int y = 0; y < height; y++) {
                    for (int x = 0; x < trans_width; x++) {
                        *(to + x * height + (height - y - 1)) = *(from + y * width + x_start_tmp + x);
                    }
                }
                x_draw_start = ver_res - y_end - 1;
                x_draw_end = ver_res - y_start - 1;
                y_draw_start = x_start_tmp;
                y_draw_end = x_end_tmp;
                break;
            case LV_DISPLAY_ROTATION_270:
                for (int y = 0; y < height; y++) {
                    for (int x = 0; x < trans_width; x++) {
                        *(to + (trans_width - x - 1) * height + y) = *(from + y * width + x_start_tmp + x);
                    }
                }
                x_draw_start = y_start;
                x_draw_end = y_end;
                y_draw_start = hor_res - x_end_tmp - 1;
                y_draw_end = hor_res - x_start_tmp - 1;
                break;
            case LV_DISPLAY_ROTATION_180:
                for (int y = 0; y < trans_height; y++) {
                    for (int x = 0; x < width; x++) {
                        *(to + (trans_height - y - 1)*width + (width - x - 1)) = *(from + y_start_tmp * width + y * (width) + x);
                    }
                }
                x_draw_start = hor_res - x_end - 1;
                x_draw_end = hor_res - x_start - 1;
                y_draw_start = ver_res - y_end_tmp - 1;
                y_draw_end = ver_res - y_start_tmp - 1;
                break;
            case LV_DISPLAY_ROTATION_0:
                for (int y = 0; y < trans_height; y++) {
                    for (int x = 0; x < width; x++) {
                        *(to + y * (width) + x) = *(from + y_start_tmp * width + y * (width) + x);
                    }
                }
                x_draw_start = x_start;
                x_draw_end = x_end;
                y_draw_start = y_start_tmp;
                y_draw_end = y_end_tmp;
                break;
            default:
                break;
            }

            if (0 == i) {
                // if (disp_ctx->draw_wait_cb) {
                //     disp_ctx->draw_wait_cb(disp_ctx->panel_handle->user_data);
                // }
                xSemaphoreGive(trans_done_sem);
            }

            xSemaphoreTake(trans_done_sem, portMAX_DELAY);
            // printf("i: %d, x_draw_start: %d, x_draw_end: %d, y_draw_start: %d, y_draw_end: %d\r\n", i, x_draw_start, x_draw_end, y_draw_start, y_draw_end);
            esp_lcd_panel_draw_bitmap(panel_handle, x_draw_start, y_draw_start, x_draw_end + 1, y_draw_end + 1, to);

            if (LV_DISPLAY_ROTATION_90 == rotate) {
                x_start_tmp += max_width;
            } else if (LV_DISPLAY_ROTATION_270 == rotate) {
                x_end_tmp -= max_width;
            } if (LV_DISPLAY_ROTATION_0 == rotate) {
                y_start_tmp += max_height;
            } else {
                y_end_tmp -= max_height;
            }
        }
    } else {
        esp_lcd_panel_draw_bitmap(panel_handle, x_start, y_start, x_end + 1, y_end + 1, color_map);
    }
    lv_disp_flush_ready(drv);
}

CustomLcdDisplay::CustomLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                           int width, int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y, bool swap_xy)
    : LcdDisplay(panel_io, panel, width, height) {
    //     width_ = width;
    // height_ = height;

    // draw white
    std::vector<uint16_t> buffer(width_, 0xFFFF);
    for (int y = 0; y < height_; y++) {
        esp_lcd_panel_draw_bitmap(panel_, 0, y, width_, y + 1, buffer.data());
    }

    // Set the display to on
    ESP_LOGI(TAG, "Turning display on");
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_, true));

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

    ESP_LOGI(TAG, "Initialize LVGL port");
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 1;
    port_cfg.timer_period_ms = 20;
    lvgl_port_init(&port_cfg);
    trans_done_sem = xSemaphoreCreateCounting(1, 0);
    trans_buf_1 = (uint16_t *)heap_caps_malloc(DISPLAY_TRANS_SIZE * sizeof(uint16_t), MALLOC_CAP_DMA);
    trans_buf_2 = (uint16_t *)heap_caps_malloc(DISPLAY_TRANS_SIZE * sizeof(uint16_t), MALLOC_CAP_DMA);
#if 0
    ESP_LOGI(TAG, "Adding LCD screen");
    const lvgl_port_display_cfg_t display_cfg = {
        .io_handle = panel_io_,
        .panel_handle = panel_,
        .control_handle = nullptr,
        .buffer_size = static_cast<uint32_t>(width_ * height_),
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
            .buff_dma = 0,
            .buff_spiram = 1,
            .sw_rotate = 0,
            .swap_bytes = 1,
            .full_refresh = 1,
            .direct_mode = 0,
        },
    };

    display_ = lvgl_port_add_disp(&display_cfg);
    lv_display_set_flush_cb(display_, lvgl_port_flush_callback);
#else

    uint32_t buffer_size = 0;
    lv_color_t *buf1 = NULL;
    lvgl_port_lock(0);
    uint8_t color_bytes = lv_color_format_get_size(LV_COLOR_FORMAT_RGB565);
    display_ = lv_display_create(width_, height_);
    lv_display_set_flush_cb(display_, lvgl_port_flush_callback);
    buffer_size = width_ * height_;
    buf1 = (lv_color_t *)heap_caps_aligned_alloc(1, buffer_size * color_bytes, MALLOC_CAP_SPIRAM);
    lv_display_set_buffers(display_, buf1, NULL, buffer_size * color_bytes, LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_driver_data(display_, panel_);
    lvgl_port_unlock();

#endif

    esp_lcd_panel_io_callbacks_t cbs = {
        .on_color_trans_done = lvgl_port_flush_io_ready_callback,
    };
    /* Register done callback */
    esp_lcd_panel_io_register_event_callbacks(panel_io_, &cbs, display_);
    esp_lcd_panel_disp_on_off(panel_, false);
    if (display_ == nullptr) {
        ESP_LOGE(TAG, "Failed to add display");
        return;
    }

    if (offset_x != 0 || offset_y != 0) {
        lv_display_set_offset(display_, offset_x, offset_y);
    }

    SetupUI();
    
    // Setup menu system after a delay to ensure everything is initialized
    esp_timer_create_args_t menu_timer_args = {
        .callback = [](void* arg) {
            CustomLcdDisplay* display = static_cast<CustomLcdDisplay*>(arg);
            if (display != nullptr) {
                display->SetupMenu();
            }
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "menu_init_timer",
        .skip_unhandled_events = false,
    };
    esp_timer_handle_t menu_timer = nullptr;
    ESP_ERROR_CHECK(esp_timer_create(&menu_timer_args, &menu_timer));
    ESP_ERROR_CHECK(esp_timer_start_once(menu_timer, 500 * 1000)); // 500ms delay
}

void CustomLcdDisplay::SetupMenu() {
    ESP_LOGI(TAG, "Setting up menu system...");
    
    lvgl_port_lock(portMAX_DELAY);
    
    if (current_theme_ == nullptr || top_bar_ == nullptr) {
        ESP_LOGW(TAG, "Theme or top_bar not initialized, skipping menu setup");
        lvgl_port_unlock();
        return;
    }
    
    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    if (lvgl_theme == nullptr) {
        ESP_LOGW(TAG, "Invalid theme, skipping menu setup");
        lvgl_port_unlock();
        return;
    }
    
    auto text_font = lvgl_theme->text_font();
    auto icon_font = lvgl_theme->icon_font();
    if (text_font == nullptr || icon_font == nullptr) {
        ESP_LOGW(TAG, "Fonts not available, skipping menu setup");
        lvgl_port_unlock();
        return;
    }
    
    // Get main screen
    main_screen_ = lv_screen_active();
    if (main_screen_ == nullptr) {
        ESP_LOGW(TAG, "Main screen not available");
        lvgl_port_unlock();
        return;
    }
    
    // Create menu container below top_bar_ (vertical layout)
    lv_obj_t* menu_container = lv_obj_create(main_screen_);
    lv_obj_set_size(menu_container, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(menu_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(menu_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(menu_container, 0, 0);
    lv_obj_set_flex_flow(menu_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(menu_container, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    
    // Position menu container below network_label_ (left side, below top_bar_)
    // Get top_bar_ height first
    lv_coord_t top_bar_height = lv_obj_get_height(top_bar_);
    lv_obj_align(menu_container, LV_ALIGN_TOP_LEFT, lvgl_theme->spacing(4), top_bar_height + lvgl_theme->spacing(2));
    
    // Add Menu button with icon to menu_container
    menu_button_ = lv_btn_create(menu_container);
    lv_obj_set_size(menu_button_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(menu_button_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_bg_opa(menu_button_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(menu_button_, LV_OPA_TRANSP, 0);
    
    lv_obj_t* menu_label = lv_label_create(menu_button_);
    // Use Font Awesome GEAR icon (same as wifi icon approach)
    // FONT_AWESOME_GEAR = \xEF\x80\x93 (settings gear icon)
    lv_label_set_text(menu_label, FONT_AWESOME_GEAR); // Font Awesome gear icon
    lv_obj_set_style_text_font(menu_label, icon_font->font(), 0);
    lv_obj_set_style_text_color(menu_label, lvgl_theme->text_color(), 0);
    lv_obj_center(menu_label);
    
    // Set user_data for event callback
    lv_obj_set_user_data(menu_button_, this);
    lv_obj_add_event_cb(menu_button_, MenuButtonEventCallback, LV_EVENT_CLICKED, this);
    
    // Create menu screen
    menu_screen_ = lv_obj_create(nullptr);
    lv_obj_set_size(menu_screen_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(menu_screen_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_pad_all(menu_screen_, lvgl_theme->spacing(4), 0);
    lv_obj_set_flex_flow(menu_screen_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(menu_screen_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    
    // Header container: Back button (left) + Title (center)
    lv_obj_t* header_container = lv_obj_create(menu_screen_);
    lv_obj_set_width(header_container, LV_PCT(100));
    lv_obj_set_height(header_container, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(header_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(header_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(header_container, 0, 0);
    lv_obj_set_flex_flow(header_container, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header_container, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(header_container, lvgl_theme->spacing(8), 0);
    lv_obj_set_style_pad_bottom(header_container, lvgl_theme->spacing(16), 0);
    
    // Back button (left side)
    lv_obj_t* back_btn = lv_btn_create(header_container);
    lv_obj_set_size(back_btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(back_btn, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_bg_opa(back_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(back_btn, LV_OPA_TRANSP, 0);
    
    lv_obj_t* back_label = lv_label_create(back_btn);
    lv_label_set_text(back_label, " < ");
    lv_obj_set_style_text_font(back_label, text_font->font(), 0);
    lv_obj_set_style_text_color(back_label, lvgl_theme->text_color(), 0);
    lv_obj_center(back_label);
    
    lv_obj_set_user_data(back_btn, this);
    lv_obj_add_event_cb(back_btn, BackButtonEventCallback, LV_EVENT_CLICKED, this);
    
    // Title "Menu" (center) - takes remaining space
    lv_obj_t* menu_title = lv_label_create(header_container);
    lv_label_set_text(menu_title, "Menu");
    lv_obj_set_style_text_font(menu_title, text_font->font(), 0);
    lv_obj_set_style_text_color(menu_title, lvgl_theme->text_color(), 0);
    lv_obj_set_flex_grow(menu_title, 1);
    lv_obj_set_style_text_align(menu_title, LV_TEXT_ALIGN_CENTER, 0);
    
    // Spacer to balance layout (same width as back button)
    lv_obj_t* spacer = lv_obj_create(header_container);
    lv_obj_set_size(spacer, lv_obj_get_width(back_btn), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(spacer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(spacer, LV_OPA_TRANSP, 0);
    
    // Menu items
    // Settings button
    lv_obj_t* settings_btn = lv_btn_create(menu_screen_);
    lv_obj_set_width(settings_btn, lv_pct(100));
    lv_obj_set_style_pad_all(settings_btn, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_margin_bottom(settings_btn, lvgl_theme->spacing(4), 0);
    
    lv_obj_t* settings_label = lv_label_create(settings_btn);
    lv_label_set_text(settings_label, "Settings");
    lv_obj_set_style_text_font(settings_label, text_font->font(), 0);
    lv_obj_center(settings_label);
    
    lv_obj_set_user_data(settings_btn, this);
    lv_obj_add_event_cb(settings_btn, MenuItemEventCallback, LV_EVENT_CLICKED, this);
    
    // Create settings screen
    SetupSettingsScreen();
    
    lvgl_port_unlock();
    ESP_LOGI(TAG, "Menu system created successfully");
}

void CustomLcdDisplay::SetupSettingsScreen() {
    if (current_theme_ == nullptr) {
        ESP_LOGW(TAG, "Theme not initialized, skipping settings screen setup");
        return;
    }
    
    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    if (lvgl_theme == nullptr) {
        ESP_LOGW(TAG, "Invalid theme, skipping settings screen setup");
        return;
    }
    
    auto text_font = lvgl_theme->text_font();
    if (text_font == nullptr) {
        ESP_LOGW(TAG, "Text font not available, skipping settings screen setup");
        return;
    }
    
    // Create settings screen
    settings_screen_ = lv_obj_create(nullptr);
    lv_obj_set_size(settings_screen_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(settings_screen_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_pad_all(settings_screen_, lvgl_theme->spacing(4), 0);
    lv_obj_set_flex_flow(settings_screen_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(settings_screen_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    
    // Back button
    lv_obj_t* back_btn = lv_btn_create(settings_screen_);
    lv_obj_set_size(back_btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(back_btn, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_margin_bottom(back_btn, lvgl_theme->spacing(8), 0);
    
    lv_obj_t* back_label = lv_label_create(back_btn);
    lv_label_set_text(back_label, " < ");
    lv_obj_set_style_text_font(back_label, text_font->font(), 0);
    lv_obj_center(back_label);
    
    lv_obj_add_event_cb(back_btn, BackButtonEventCallback, LV_EVENT_CLICKED, this);
    
    // Title
    lv_obj_t* title = lv_label_create(settings_screen_);
    lv_label_set_text(title, "Settings");
    lv_obj_set_style_text_font(title, text_font->font(), 0);
    lv_obj_set_style_text_color(title, lvgl_theme->text_color(), 0);
    lv_obj_set_style_pad_bottom(title, lvgl_theme->spacing(8), 0);
    
    // Volume control
    lv_obj_t* volume_label = lv_label_create(settings_screen_);
    lv_label_set_text(volume_label, "Volume");
    lv_obj_set_style_text_font(volume_label, text_font->font(), 0);
    lv_obj_set_style_text_color(volume_label, lvgl_theme->text_color(), 0);
    lv_obj_set_style_pad_bottom(volume_label, lvgl_theme->spacing(2), 0);
    
    // Container for slider and value label
    lv_obj_t* volume_container = lv_obj_create(settings_screen_);
    lv_obj_set_width(volume_container, lv_pct(100));
    lv_obj_set_height(volume_container, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(volume_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(volume_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(volume_container, 0, 0);
    lv_obj_set_flex_flow(volume_container, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(volume_container, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    volume_slider_ = lv_slider_create(volume_container);
    lv_obj_set_width(volume_slider_, lv_pct(80));
    lv_slider_set_range(volume_slider_, 0, 100);
    
    // Get current volume from AudioCodec
    int current_volume = 50;
    auto& board = Board::GetInstance();
    auto codec = board.GetAudioCodec();
    if (codec != nullptr) {
        current_volume = codec->output_volume();
        ESP_LOGI(TAG, "Current volume from AudioCodec: %d", current_volume);
    } else {
        Settings audio_settings("audio");
        current_volume = audio_settings.GetInt("volume", 50);
        ESP_LOGW(TAG, "AudioCodec not available, using volume from settings: %d", current_volume);
    }
    lv_slider_set_value(volume_slider_, current_volume, LV_ANIM_OFF);
    
    // Volume value label
    volume_value_label_ = lv_label_create(volume_container);
    char volume_text[16];
    snprintf(volume_text, sizeof(volume_text), "%d%%", current_volume);
    lv_label_set_text(volume_value_label_, volume_text);
    lv_obj_set_style_text_font(volume_value_label_, text_font->font(), 0);
    lv_obj_set_style_text_color(volume_value_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_width(volume_value_label_, lv_pct(20));
    lv_obj_set_style_text_align(volume_value_label_, LV_TEXT_ALIGN_RIGHT, 0);
    
    lv_obj_add_event_cb(volume_slider_, VolumeSliderEventCallback, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_set_style_pad_bottom(volume_container, lvgl_theme->spacing(8), 0);
    
    // Brightness control
    lv_obj_t* brightness_label = lv_label_create(settings_screen_);
    lv_label_set_text(brightness_label, "Brightness");
    lv_obj_set_style_text_font(brightness_label, text_font->font(), 0);
    lv_obj_set_style_text_color(brightness_label, lvgl_theme->text_color(), 0);
    lv_obj_set_style_pad_bottom(brightness_label, lvgl_theme->spacing(2), 0);
    
    // Container for slider and value label (same as volume)
    lv_obj_t* brightness_container = lv_obj_create(settings_screen_);
    lv_obj_set_width(brightness_container, lv_pct(100));
    lv_obj_set_height(brightness_container, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(brightness_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(brightness_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(brightness_container, 0, 0);
    lv_obj_set_flex_flow(brightness_container, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brightness_container, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    brightness_slider_ = lv_slider_create(brightness_container);
    lv_obj_set_width(brightness_slider_, lv_pct(80));
    lv_slider_set_range(brightness_slider_, 0, 100);
    
    Settings display_settings("display");
    int current_brightness = display_settings.GetInt("brightness", 80);
    lv_slider_set_value(brightness_slider_, current_brightness, LV_ANIM_OFF);
    
    // Brightness value label (same as volume)
    brightness_value_label_ = lv_label_create(brightness_container);
    char brightness_text[16];
    snprintf(brightness_text, sizeof(brightness_text), "%d%%", current_brightness);
    lv_label_set_text(brightness_value_label_, brightness_text);
    lv_obj_set_style_text_font(brightness_value_label_, text_font->font(), 0);
    lv_obj_set_style_text_color(brightness_value_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_width(brightness_value_label_, lv_pct(20));
    lv_obj_set_style_text_align(brightness_value_label_, LV_TEXT_ALIGN_RIGHT, 0);
    
    lv_obj_add_event_cb(brightness_slider_, BrightnessSliderEventCallback, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_set_style_pad_bottom(brightness_container, lvgl_theme->spacing(8), 0);
    
    // Theme selector with switch
    lv_obj_t* theme_label = lv_label_create(settings_screen_);
    lv_label_set_text(theme_label, "Theme");
    lv_obj_set_style_text_font(theme_label, text_font->font(), 0);
    lv_obj_set_style_text_color(theme_label, lvgl_theme->text_color(), 0);
    lv_obj_set_style_pad_bottom(theme_label, lvgl_theme->spacing(2), 0);
    
    // Container for switch and labels
    lv_obj_t* theme_container = lv_obj_create(settings_screen_);
    lv_obj_set_width(theme_container, lv_pct(100));
    lv_obj_set_height(theme_container, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(theme_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(theme_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(theme_container, 0, 0);
    lv_obj_set_flex_flow(theme_container, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(theme_container, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    // Light label
    lv_obj_t* light_label = lv_label_create(theme_container);
    lv_label_set_text(light_label, "Light");
    lv_obj_set_style_text_font(light_label, text_font->font(), 0);
    lv_obj_set_style_text_color(light_label, lvgl_theme->text_color(), 0);
    
    // Theme switch
    theme_switch_ = lv_switch_create(theme_container);
    lv_obj_set_user_data(theme_switch_, this);
    lv_obj_add_event_cb(theme_switch_, ThemeSwitchEventCallback, LV_EVENT_VALUE_CHANGED, this);
    
    // Dark label
    lv_obj_t* dark_label = lv_label_create(theme_container);
    lv_label_set_text(dark_label, "Dark");
    lv_obj_set_style_text_font(dark_label, text_font->font(), 0);
    lv_obj_set_style_text_color(dark_label, lvgl_theme->text_color(), 0);
    
    // Set initial switch state based on current theme
    std::string current_theme = display_settings.GetString("theme", THEME_DEFAULT);
    if (current_theme == "dark") {
        lv_obj_add_state(theme_switch_, LV_STATE_CHECKED);
    } else {
        lv_obj_clear_state(theme_switch_, LV_STATE_CHECKED);
    }
    
    ESP_LOGI(TAG, "Settings screen created successfully");
}

void CustomLcdDisplay::ShowMenu() {
    if (menu_screen_ == nullptr) return;
    lv_scr_load(menu_screen_);
    ESP_LOGI(TAG, "Menu screen shown");
}

void CustomLcdDisplay::ShowSettingsScreen() {
    if (settings_screen_ == nullptr) return;
    lv_scr_load(settings_screen_);
    ESP_LOGI(TAG, "Settings screen shown");
}

void CustomLcdDisplay::ShowMainScreen() {
    if (main_screen_ == nullptr) return;
    lv_scr_load(main_screen_);
    ESP_LOGI(TAG, "Main screen shown");
}

void CustomLcdDisplay::MenuButtonEventCallback(lv_event_t* e) {
    CustomLcdDisplay* display = static_cast<CustomLcdDisplay*>(lv_event_get_user_data(e));
    if (display != nullptr) {
        display->ShowMenu();
    }
}

void CustomLcdDisplay::MenuItemEventCallback(lv_event_t* e) {
    lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
    CustomLcdDisplay* display = static_cast<CustomLcdDisplay*>(lv_obj_get_user_data(btn));
    if (display == nullptr) return;
    
    lv_obj_t* label = lv_obj_get_child(btn, 0);
    if (label != nullptr) {
        const char* text = lv_label_get_text(label);
        if (strcmp(text, "Settings") == 0) {
            display->ShowSettingsScreen();
        }
    }
}

void CustomLcdDisplay::BackButtonEventCallback(lv_event_t* e) {
    lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
    CustomLcdDisplay* display = static_cast<CustomLcdDisplay*>(lv_obj_get_user_data(btn));
    if (display == nullptr) {
        // Fallback: try to get from event user_data
        display = static_cast<CustomLcdDisplay*>(lv_event_get_user_data(e));
    }
    
    if (display != nullptr) {
        // Check which screen we're on by checking the active screen
        lv_obj_t* active_screen = lv_screen_active();
        if (active_screen == display->settings_screen_) {
            // From settings screen, go back to menu
            display->ShowMenu();
        } else if (active_screen == display->menu_screen_) {
            // From menu screen, go back to main
            display->ShowMainScreen();
        }
    }
}

void CustomLcdDisplay::VolumeSliderEventCallback(lv_event_t* e) {
    CustomLcdDisplay* display = static_cast<CustomLcdDisplay*>(lv_event_get_user_data(e));
    if (display == nullptr) return;
    
    int32_t value = lv_slider_get_value(display->volume_slider_);
    
    // Lock LVGL port before updating UI
    lvgl_port_lock(portMAX_DELAY);
    
    // Update value label with percentage
    if (display->volume_value_label_ != nullptr) {
        char volume_text[16];
        snprintf(volume_text, sizeof(volume_text), "%d%%", (int)value);
        lv_label_set_text(display->volume_value_label_, volume_text);
    }
    
    lvgl_port_unlock();
    
    // Try to get codec and set volume
    auto& board = Board::GetInstance();
    auto codec = board.GetAudioCodec();
    if (codec != nullptr) {
        codec->SetOutputVolume(value);
        ESP_LOGI(TAG, "Volume set to %d%%", value);
    }
    
    // Always save to settings
    Settings settings("audio", true);
    settings.SetInt("volume", value);
}

void CustomLcdDisplay::BrightnessSliderEventCallback(lv_event_t* e) {
    CustomLcdDisplay* display = static_cast<CustomLcdDisplay*>(lv_event_get_user_data(e));
    if (display == nullptr) return;
    
    int32_t value = lv_slider_get_value(display->brightness_slider_);
    
    // Lock LVGL port before updating UI
    lvgl_port_lock(portMAX_DELAY);
    
    // Update value label with percentage
    if (display->brightness_value_label_ != nullptr) {
        char brightness_text[16];
        snprintf(brightness_text, sizeof(brightness_text), "%d%%", (int)value);
        lv_label_set_text(display->brightness_value_label_, brightness_text);
    }
    
    lvgl_port_unlock();
    
    // Try to get backlight and set brightness
    auto& board = Board::GetInstance();
    auto backlight = board.GetBacklight();
    if (backlight != nullptr) {
        backlight->SetBrightness(value, true); // permanent = true to save
        ESP_LOGI(TAG, "Brightness set to %d%%", value);
    }
    
    // Always save to settings
    Settings settings("display", true);
    settings.SetInt("brightness", value);
}

void CustomLcdDisplay::SetTheme(Theme* theme) {
    // Call parent SetTheme first to update main screen
    LcdDisplay::SetTheme(theme);
    
    if (theme == nullptr) return;
    
    auto lvgl_theme = static_cast<LvglTheme*>(theme);
    if (lvgl_theme == nullptr) return;
    
    auto text_font = lvgl_theme->text_font();
    auto icon_font = lvgl_theme->icon_font();
    if (text_font == nullptr || icon_font == nullptr) return;
    
    lvgl_port_lock(portMAX_DELAY);
    
    // Update menu screen theme
    if (menu_screen_ != nullptr) {
        lv_obj_set_style_bg_color(menu_screen_, lvgl_theme->background_color(), 0);
        // Update all labels and buttons recursively
        UpdateScreenTheme(menu_screen_, lvgl_theme, text_font);
    }
    
    // Update settings screen theme
    if (settings_screen_ != nullptr) {
        lv_obj_set_style_bg_color(settings_screen_, lvgl_theme->background_color(), 0);
        // Update all labels and buttons recursively
        UpdateScreenTheme(settings_screen_, lvgl_theme, text_font);
        
        // Update volume value label if exists
        if (volume_value_label_ != nullptr) {
            lv_obj_set_style_text_color(volume_value_label_, lvgl_theme->text_color(), 0);
            lv_obj_set_style_text_font(volume_value_label_, text_font->font(), 0);
        }
        
        // Update brightness value label if exists
        if (brightness_value_label_ != nullptr) {
            lv_obj_set_style_text_color(brightness_value_label_, lvgl_theme->text_color(), 0);
            lv_obj_set_style_text_font(brightness_value_label_, text_font->font(), 0);
        }
        
        // Update theme switch state
        if (theme_switch_ != nullptr) {
            std::string theme_name = lvgl_theme->name();
            if (theme_name == "dark") {
                lv_obj_add_state(theme_switch_, LV_STATE_CHECKED);
            } else {
                lv_obj_clear_state(theme_switch_, LV_STATE_CHECKED);
            }
        }
    }
    
    // Update menu button theme (use icon_font for Font Awesome icon)
    if (menu_button_ != nullptr) {
        lv_obj_t* menu_label = lv_obj_get_child(menu_button_, 0);
        if (menu_label != nullptr) {
            lv_obj_set_style_text_color(menu_label, lvgl_theme->text_color(), 0);
            lv_obj_set_style_text_font(menu_label, icon_font->font(), 0);
        }
    }
    
    lvgl_port_unlock();
    ESP_LOGI(TAG, "Theme applied to all screens");
}

void CustomLcdDisplay::UpdateScreenTheme(lv_obj_t* screen, LvglTheme* lvgl_theme, std::shared_ptr<LvglFont> text_font) {
    if (screen == nullptr) return;
    
    uint32_t child_cnt = lv_obj_get_child_cnt(screen);
    for (uint32_t i = 0; i < child_cnt; i++) {
        lv_obj_t* child = lv_obj_get_child(screen, i);
        if (child == nullptr) continue;
        
        // Try to get text from child (works for labels)
        const char* text = lv_label_get_text(child);
        if (text != nullptr) {
            // This is a label
            lv_obj_set_style_text_color(child, lvgl_theme->text_color(), 0);
            lv_obj_set_style_text_font(child, text_font->font(), 0);
        }
        
        // Check children (for buttons with labels inside)
        uint32_t grandchild_cnt = lv_obj_get_child_cnt(child);
        for (uint32_t j = 0; j < grandchild_cnt; j++) {
            lv_obj_t* grandchild = lv_obj_get_child(child, j);
            if (grandchild != nullptr) {
                const char* grandchild_text = lv_label_get_text(grandchild);
                if (grandchild_text != nullptr) {
                    lv_obj_set_style_text_color(grandchild, lvgl_theme->text_color(), 0);
                    lv_obj_set_style_text_font(grandchild, text_font->font(), 0);
                }
            }
        }
        
        // Recursively update nested containers (but limit depth to avoid infinite loops)
        if (lv_obj_get_child_cnt(child) > 0 && i < 10) { // Limit to first 10 children to avoid deep recursion
            UpdateScreenTheme(child, lvgl_theme, text_font);
        }
    }
}

void CustomLcdDisplay::ThemeSwitchEventCallback(lv_event_t* e) {
    lv_obj_t* sw = static_cast<lv_obj_t*>(lv_event_get_target(e));
    CustomLcdDisplay* display = static_cast<CustomLcdDisplay*>(lv_obj_get_user_data(sw));
    if (display == nullptr) return;
    
    bool is_checked = lv_obj_has_state(sw, LV_STATE_CHECKED);
    std::string theme_name = is_checked ? "dark" : "light";
    
    auto& theme_manager = LvglThemeManager::GetInstance();
    auto theme = theme_manager.GetTheme(theme_name);
    if (theme != nullptr) {
        display->SetTheme(theme);
        ESP_LOGI(TAG, "Theme changed to %s", theme_name.c_str());
        
        // Save to settings
        Settings settings("display", true);
        settings.SetString("theme", theme_name);
    }
}

