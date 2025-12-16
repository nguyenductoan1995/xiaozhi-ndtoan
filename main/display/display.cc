#include <esp_log.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <string>
#include <cstdlib>
#include <cstring>
#include <font_awesome.h>

#include "display.h"
#include "board.h"
#include "application.h"
#include "audio_codec.h"
#include "settings.h"
#include "assets/lang_config.h"

#define TAG "Display"

Display::Display() {
}

Display::~Display() {
}

void Display::SetStatus(const char* status) {
    ESP_LOGW(TAG, "SetStatus: %s", status);
}

void Display::ShowNotification(const std::string &notification, int duration_ms) {
    ShowNotification(notification.c_str(), duration_ms);
}

void Display::ShowNotification(const char* notification, int duration_ms) {
    ESP_LOGW(TAG, "ShowNotification: %s", notification);
}

void Display::UpdateStatusBar(bool update_all) {
}


void Display::SetEmotion(const char* emotion) {
    ESP_LOGW(TAG, "SetEmotion: %s", emotion);
}

void Display::SetChatMessage(const char* role, const char* content) {
    ESP_LOGW(TAG, "Role:%s", role);
    ESP_LOGW(TAG, "     %s", content);
}

void Display::SetTheme(Theme* theme) {
    current_theme_ = theme;
    Settings settings("display", true);
    settings.SetString("theme", theme->name());
}

void Display::SetPowerSaveMode(bool on) {
    ESP_LOGW(TAG, "SetPowerSaveMode: %d", on);
}


void Display::SetMusicInfo(const char* song_name) {
    ESP_LOGW(TAG, "SetMusicInfo: %s", song_name ? song_name : "(null)");
}

int16_t* Display::MakeAudioBuffFFT(size_t sample_count) {
    // sample_count is BYTES in current callers
    if (sample_count == 0) return fft_buffer_;
    if (fft_buffer_ && fft_buffer_bytes_ >= sample_count) {
        return fft_buffer_;
    }
    if (fft_buffer_) {
        heap_caps_free(fft_buffer_);
        fft_buffer_ = nullptr;
        fft_buffer_bytes_ = 0;
    }
    void* p = heap_caps_malloc(sample_count, MALLOC_CAP_8BIT);
    if (!p) {
        // Try PSRAM if available
        p = heap_caps_malloc(sample_count, MALLOC_CAP_SPIRAM);
    }
    if (!p) {
        ESP_LOGE(TAG, "MakeAudioBuffFFT: alloc failed (%u bytes)", (unsigned)sample_count);
        return nullptr;
    }
    fft_buffer_ = (int16_t*)p;
    fft_buffer_bytes_ = sample_count;
    return fft_buffer_;
}

void Display::FeedAudioDataFFT(int16_t* data, size_t sample_count) {
    if (!data || sample_count == 0) return;
    if (!fft_buffer_ || fft_buffer_bytes_ < sample_count) {
        if (!MakeAudioBuffFFT(sample_count)) return;
    }
    memcpy(fft_buffer_, data, sample_count);
}

void Display::ReleaseAudioBuffFFT(int16_t* buffer) {
    // If caller passes nullptr, release the internal buffer
    if (buffer == nullptr) {
        buffer = fft_buffer_;
    }
    if (buffer && buffer == fft_buffer_) {
        heap_caps_free(fft_buffer_);
        fft_buffer_ = nullptr;
        fft_buffer_bytes_ = 0;
    } else if (buffer) {
        // Unknown buffer ownership; free anyway to match callers expectations
        heap_caps_free(buffer);
    }
}
