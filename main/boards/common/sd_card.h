#ifndef XIAOZHI_SD_CARD_H_
#define XIAOZHI_SD_CARD_H_

#include <esp_err.h>

class SdCard {
public:
    SdCard();
    virtual ~SdCard();

    // Board code mounts SD via VFS. This wrapper only detects mount state.
    virtual esp_err_t Initialize();
    virtual bool IsMounted() const;
    virtual const char* GetMountPoint() const;

protected:
    bool is_mounted_ = false;
};

#endif  // XIAOZHI_SD_CARD_H_
