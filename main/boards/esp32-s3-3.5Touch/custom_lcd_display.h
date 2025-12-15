#ifndef __CUSTOM_LCD_DISPLAY_H__
#define __CUSTOM_LCD_DISPLAY_H__

#include "lcd_display.h"

// Forward declarations
class LvglTheme;
class LvglFont;

// // SPI LCD显示器
class CustomLcdDisplay : public LcdDisplay {
public:
    CustomLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                  int width, int height, int offset_x, int offset_y,
                  bool mirror_x, bool mirror_y, bool swap_xy);
    
    virtual void SetTheme(Theme* theme) override;
    
private:
    static bool lvgl_port_flush_io_ready_callback(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t *edata, void *user_ctx);
    static void lvgl_port_flush_callback(lv_display_t *drv, const lv_area_t *area, uint8_t *color_map);
    
    void SetupMenu();
    void SetupSettingsScreen();
    void ShowMenu();
    void ShowSettingsScreen();
    void ShowMainScreen();
    void UpdateScreenTheme(lv_obj_t* screen, LvglTheme* lvgl_theme, std::shared_ptr<LvglFont> text_font);
    
    static void MenuButtonEventCallback(lv_event_t* e);
    static void MenuItemEventCallback(lv_event_t* e);
    static void BackButtonEventCallback(lv_event_t* e);
    static void VolumeSliderEventCallback(lv_event_t* e);
    static void BrightnessSliderEventCallback(lv_event_t* e);
    static void ThemeSwitchEventCallback(lv_event_t* e);
    
    lv_obj_t* menu_button_ = nullptr;
    lv_obj_t* menu_screen_ = nullptr;
    lv_obj_t* settings_screen_ = nullptr;
    lv_obj_t* main_screen_ = nullptr;
    
    // Settings screen controls
    lv_obj_t* volume_slider_ = nullptr;
    lv_obj_t* volume_value_label_ = nullptr;
    lv_obj_t* brightness_slider_ = nullptr;
    lv_obj_t* brightness_value_label_ = nullptr;
    lv_obj_t* theme_switch_ = nullptr;
};



#endif // __CUSTOM_LCD_DISPLAY_H__

