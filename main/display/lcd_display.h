#ifndef LCD_DISPLAY_H
#define LCD_DISPLAY_H

#include "lvgl_display.h"
#include "gif/lvgl_gif.h"

#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <font_emoji.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <memory>
#include <string>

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

    // Main screen double-tap detection (to start listening)
    uint32_t main_last_tap_tick_ = 0;
    lv_point_t main_last_tap_point_{};
    static void MainDoubleTapEventCb(lv_event_t* e);


    // ===================== MUSIC/FFT UI (ported from xiaozhi-esp32_vietnam) =====================
    std::string music_info_;

    // FFT/task state
    std::atomic<bool> fft_task_should_stop_{false};
    TaskHandle_t fft_task_handle_ = nullptr;
    bool fft_data_ready_ = false;
    uint32_t last_fft_update_ = 0;
    int audio_display_last_update_ = 0;

    // FFT audio buffers
    int16_t* final_pcm_data_fft_ = nullptr;
    int16_t* audio_data_ = nullptr;
    int16_t* frame_audio_data_ = nullptr;
    float* spectrum_data_ = nullptr;
    float* fft_real_ = nullptr;
    float* fft_imag_ = nullptr;
    float* hanning_window_float_ = nullptr;

    // Canvas for spectrum + music UI
    int canvas_width_ = 0;
    int canvas_height_ = 0;
    lv_obj_t* canvas_ = nullptr;
    uint16_t* canvas_buffer_ = nullptr;
    uint16_t bar_max_hight_ = 0;

    // Music UI elements (on canvas_)
    lv_obj_t* music_root_ = nullptr;
    lv_obj_t* fft_close_btn_ = nullptr; // close/stop button shown on FFT screen
    lv_obj_t* music_date_label_ = nullptr;
    lv_obj_t* music_title_label_ = nullptr;
    lv_obj_t* music_bar_ = nullptr;
    lv_obj_t* music_time_left_ = nullptr;
    lv_obj_t* music_time_total_ = nullptr;
    lv_obj_t* music_subinfo_label_ = nullptr;
    lv_obj_t* music_time_remain_ = nullptr;
    lv_obj_t* music_next_line_ = nullptr;

    void create_canvas(int32_t status_bar_height = 0);
    void processAudioData();
    void periodicUpdateTask();
    static void periodicUpdateTaskWrapper(void* arg);
    void compute(float* real, float* imag, int n, bool forward);
    void drawSpectrumIfReady();
    uint16_t get_bar_color(int x_pos);
    void draw_spectrum(float* power_spectrum, int fft_size);
    void draw_bar(int x, int y, int bar_width, int bar_height, uint16_t color, int bar_index);
    void draw_block(int x, int y, int block_x_size, int block_y_size, uint16_t color, int bar_index);
    static void FftCloseBtnEventCb(lv_event_t* e);

    // "Control Center" (iOS-like top drawer)
    lv_obj_t* control_center_gesture_zone_ = nullptr; // top edge hit area
    lv_obj_t* control_center_backdrop_ = nullptr;     // full-screen dimmed background
    lv_obj_t* control_center_panel_ = nullptr;        // the drawer panel itself
    // Overlay mask above the panel to hide the top border + top rounded corners (LVGL has no per-corner radius).
    lv_obj_t* control_center_panel_top_mask_ = nullptr;
    lv_obj_t* control_center_controls_ = nullptr;     // container of controls (Theme/Brightness/Volume)
    lv_obj_t* control_center_theme_cb_ = nullptr;     // theme checkbox (checked = dark)
    lv_obj_t* control_center_music_mode_sw_ = nullptr; // music display mode switch (checked = spectrum)
    lv_obj_t* control_center_music_mode_label_ = nullptr; // "Spectrum"/"Lyrics"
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
    void SyncControlCenterMusicModeSwitch();
    void SetControlCenterOpen(bool open, bool animate = true);
    void SetControlCenterGestureTargetsEnabled(bool enabled);

    static void ControlCenterGestureEventCb(lv_event_t* e);
    static void ControlCenterBackdropEventCb(lv_event_t* e);
    static void ControlCenterPanelEventCb(lv_event_t* e);
    static void ControlCenterThemeCheckboxEventCb(lv_event_t* e);
    static void ControlCenterMusicModeSwitchEventCb(lv_event_t* e);
    static void ControlCenterBrightnessSliderEventCb(lv_event_t* e);
    static void ControlCenterVolumeSliderEventCb(lv_event_t* e);
    static void ControlCenterApplyThemeAsync(void* user_data);
    static void ControlCenterAnimSetY(void* var, int32_t y);
    static void ControlCenterHideBackdropTimerCb(lv_timer_t* t);

    // Roadmap/Upcoming features screen (slide-in from right)
    lv_obj_t* roadmap_gesture_zone_ = nullptr;       // right edge hit area (open)
    lv_obj_t* roadmap_root_ = nullptr;               // full-screen overlay root
    lv_obj_t* roadmap_header_ = nullptr;             // header bar
    lv_obj_t* roadmap_body_ = nullptr;               // body container
    lv_obj_t* roadmap_tiles_ = nullptr;              // container for feature tiles (flex grid)
    lv_obj_t* roadmap_close_gesture_zone_ = nullptr; // left edge hit area (close)
    lv_obj_t* roadmap_title_label_ = nullptr;
    lv_obj_t* roadmap_back_btn_ = nullptr;
    bool roadmap_open_ = false;
    bool roadmap_tracking_open_ = false;
    bool roadmap_tracking_close_ = false;
    bool roadmap_pending_open_ = false;
    bool roadmap_pending_close_ = false;
    lv_point_t roadmap_start_point_{};

    void CreateRoadmapUi(lv_obj_t* screen, LvglTheme* theme);
    void RestyleRoadmapUi(LvglTheme* theme);
    void SetRoadmapOpen(bool open, bool animate = true);
    void SetRoadmapGestureTargetsEnabled(bool enabled);
    static void RoadmapOpenGestureEventCb(lv_event_t* e);
    static void RoadmapCloseGestureEventCb(lv_event_t* e);
    static void RoadmapBackBtnEventCb(lv_event_t* e);
    static void RoadmapAnimSetX(void* var, int32_t x);
    static void RoadmapHideRootTimerCb(lv_timer_t* t);

    // SD Music list screen (navigate from Roadmap -> list -> player)
    lv_obj_t* sd_list_root_ = nullptr;
    lv_obj_t* sd_list_header_ = nullptr;
    lv_obj_t* sd_list_body_ = nullptr;
    lv_obj_t* sd_list_scroller_ = nullptr;
    lv_obj_t* sd_list_back_btn_ = nullptr;
    lv_obj_t* sd_list_status_label_ = nullptr;
    bool sd_list_open_ = false;

    void CreateSdMusicListUi(lv_obj_t* screen, LvglTheme* theme);
    void RestyleSdMusicListUi(LvglTheme* theme);
    void SetSdMusicListOpen(bool open, bool animate = true);
    void ReloadSdMusicList();
    static void RoadmapSdTileEventCb(lv_event_t* e);
    static void RoadmapOnlineTileEventCb(lv_event_t* e);
    static void SdListBackBtnEventCb(lv_event_t* e);
    static void SdListTrackEventCb(lv_event_t* e);
    static void SdListAutoCloseTimerCb(lv_timer_t* t);

    // Radio list screen (navigate from Roadmap -> list -> player)
    lv_obj_t* radio_list_root_ = nullptr;
    lv_obj_t* radio_list_header_ = nullptr;
    lv_obj_t* radio_list_body_ = nullptr;
    lv_obj_t* radio_list_scroller_ = nullptr;
    lv_obj_t* radio_list_back_btn_ = nullptr;
    lv_obj_t* radio_list_status_label_ = nullptr;
    bool radio_list_open_ = false;

    void CreateRadioListUi(lv_obj_t* screen, LvglTheme* theme);
    void RestyleRadioListUi(LvglTheme* theme);
    void SetRadioListOpen(bool open, bool animate = true);
    void ReloadRadioList();
    static void RoadmapRadioTileEventCb(lv_event_t* e);
    static void RadioListBackBtnEventCb(lv_event_t* e);
    static void RadioListStationEventCb(lv_event_t* e);
    static void RadioListAutoCloseTimerCb(lv_timer_t* t);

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

    virtual void SetMusicInfo(const char* song_name) override;

    enum class DisplaySourceType {
        NONE = 0,
        SD_CARD,
        ONLINE,
        RADIO
    };

    DisplaySourceType DetectSourceFromInfo() const;

    // FFT display methods (used by music/radio/SD modules)
    virtual void StartFFT() override;
    virtual void StopFFT() override;
    virtual void FeedAudioDataFFT(int16_t* data, size_t sample_count) override;
    virtual int16_t* MakeAudioBuffFFT(size_t sample_count) override;
    virtual void ReleaseAudioBuffFFT(int16_t* buffer = nullptr) override;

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
