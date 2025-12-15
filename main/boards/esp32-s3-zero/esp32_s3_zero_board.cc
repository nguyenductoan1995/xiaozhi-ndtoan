#include "wifi_board.h"
#include "codecs/dummy_audio_codec.h"
#include "application.h"
#include "button.h"
#include "config.h"

#include <wifi_manager.h>
#include <ssid_manager.h>
#include <esp_log.h>

static const char *TAG = "ESP32S3ZeroBoard";

class ESP32S3ZeroBoard : public WifiBoard {
private:
    Button boot_button_;

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting && !WifiManager::GetInstance().IsConnected()) {
                SsidManager::GetInstance().Clear();
                EnterWifiConfigMode();
            }
            app.ToggleChatState();
        });
    }

public:
    ESP32S3ZeroBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeButtons();
    }

    virtual AudioCodec* GetAudioCodec() override {
        static DummyAudioCodec audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE);
        return &audio_codec;
    }
};

DECLARE_BOARD(ESP32S3ZeroBoard);


