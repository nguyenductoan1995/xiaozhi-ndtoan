#ifndef LCD_DISPLAY_H
#define LCD_DISPLAY_H

#include "lvgl_display.h"
#include "gif/lvgl_gif.h"

#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <font_emoji.h>

#include <atomic>
#include <memory>

#define PREVIEW_IMAGE_DURATION_MS 5000

class LvglTheme;

class LcdDisplay : public LvglDisplay {
protected:
    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    
    lv_draw_buf_t draw_buf_;
    lv_obj_t* top_bar_ = nullptr;
    lv_obj_t* status_bar_ = nullptr;
    lv_obj_t* content_ = nullptr;
    lv_obj_t* container_ = nullptr;
    lv_obj_t* side_bar_ = nullptr;
    lv_obj_t* bottom_bar_ = nullptr;
    lv_obj_t* preview_image_ = nullptr;
    lv_obj_t* emoji_label_ = nullptr;
    lv_obj_t* emoji_image_ = nullptr;
    std::unique_ptr<LvglGif> gif_controller_ = nullptr;
    lv_obj_t* emoji_box_ = nullptr;
    lv_obj_t* chat_message_label_ = nullptr;
    esp_timer_handle_t preview_timer_ = nullptr;
    std::unique_ptr<LvglImage> preview_image_cached_ = nullptr;
    bool hide_subtitle_ = false;  // Control whether to hide chat messages/subtitles

    // "Control Center" (iOS-like top drawer)
    lv_obj_t* control_center_gesture_zone_ = nullptr; // top edge hit area
    lv_obj_t* control_center_backdrop_ = nullptr;     // full-screen dimmed background
    lv_obj_t* control_center_panel_ = nullptr;        // the drawer panel itself
    // Overlay mask above the panel to hide the top border + top rounded corners (LVGL has no per-corner radius).
    lv_obj_t* control_center_panel_top_mask_ = nullptr;
    lv_obj_t* control_center_controls_ = nullptr;     // container of controls (Theme/Brightness/Volume)
    lv_obj_t* control_center_theme_cb_ = nullptr;     // theme checkbox (checked = dark)
    lv_obj_t* control_center_brightness_slider_ = nullptr;
    lv_obj_t* control_center_volume_slider_ = nullptr;
    lv_coord_t control_center_panel_height_ = 0;
    bool control_center_open_ = false;
    bool control_center_tracking_ = false;
    lv_point_t control_center_start_point_{};
    lv_coord_t control_center_panel_start_y_ = 0;
    uint32_t control_center_ignore_backdrop_until_tick_ = 0;
    bool control_center_pending_open_ = false;
    bool control_center_pending_close_ = false;
    bool control_center_theme_updating_ = false;
    bool control_center_theme_apply_in_flight_ = false;
    uint32_t control_center_theme_ignore_until_tick_ = 0;

    void InitializeLcdThemes();
    void SetupUI();
    void CreateControlCenterUi(lv_obj_t* screen, LvglTheme* theme);
    void RestyleControlCenterUi(LvglTheme* theme);
    void SyncControlCenterThemeCheckbox();
    void SetControlCenterOpen(bool open, bool animate = true);
    void SetControlCenterGestureTargetsEnabled(bool enabled);

    static void ControlCenterGestureEventCb(lv_event_t* e);
    static void ControlCenterBackdropEventCb(lv_event_t* e);
    static void ControlCenterPanelEventCb(lv_event_t* e);
    static void ControlCenterThemeCheckboxEventCb(lv_event_t* e);
    static void ControlCenterBrightnessSliderEventCb(lv_event_t* e);
    static void ControlCenterVolumeSliderEventCb(lv_event_t* e);
    static void ControlCenterApplyThemeAsync(void* user_data);
    static void ControlCenterAnimSetY(void* var, int32_t y);
    static void ControlCenterHideBackdropTimerCb(lv_timer_t* t);
    virtual bool Lock(int timeout_ms = 0) override;
    virtual void Unlock() override;

protected:
    // Add protected constructor
    LcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width, int height);
    
public:
    ~LcdDisplay();
    virtual void SetEmotion(const char* emotion) override;
    virtual void SetChatMessage(const char* role, const char* content) override; 
    virtual void SetPreviewImage(std::unique_ptr<LvglImage> image) override;

    // Add theme switching function
    virtual void SetTheme(Theme* theme) override;
    
    // Set whether to hide chat messages/subtitles
    void SetHideSubtitle(bool hide);
};

// SPI LCD display
class SpiLcdDisplay : public LcdDisplay {
public:
    SpiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                  int width, int height, int offset_x, int offset_y,
                  bool mirror_x, bool mirror_y, bool swap_xy);
};

// RGB LCD display
class RgbLcdDisplay : public LcdDisplay {
public:
    RgbLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                  int width, int height, int offset_x, int offset_y,
                  bool mirror_x, bool mirror_y, bool swap_xy);
};

// MIPI LCD display
class MipiLcdDisplay : public LcdDisplay {
public:
    MipiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                   int width, int height, int offset_x, int offset_y,
                   bool mirror_x, bool mirror_y, bool swap_xy);
};

#endif // LCD_DISPLAY_H
