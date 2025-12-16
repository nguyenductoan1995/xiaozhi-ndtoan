#include "sd_card.h"

#include <sys/stat.h>
#include <cerrno>
#include <cstring>

#include <esp_log.h>

#define TAG "SdCard"

#ifndef SDCARD_MOUNT_POINT
#define SDCARD_MOUNT_POINT "/sdcard"
#endif

SdCard::SdCard() {
    is_mounted_ = false;
}

SdCard::~SdCard() {}

esp_err_t SdCard::Initialize() {
    struct stat st;
    if (stat(SDCARD_MOUNT_POINT, &st) == 0 && S_ISDIR(st.st_mode)) {
        is_mounted_ = true;
        ESP_LOGI(TAG, "SD mount detected at %s", SDCARD_MOUNT_POINT);
        return ESP_OK;
    }
    is_mounted_ = false;
    int err = errno;
    ESP_LOGW(TAG, "SD mount not detected at %s (stat errno=%d: %s)",
             SDCARD_MOUNT_POINT, err, strerror(err));
    return ESP_FAIL;
}

bool SdCard::IsMounted() const {
    return is_mounted_;
}

const char* SdCard::GetMountPoint() const {
    return SDCARD_MOUNT_POINT;
}
