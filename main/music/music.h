#ifndef XIAOZHI_MUSIC_H
#define XIAOZHI_MUSIC_H

#include <cstddef>
#include <cstdint>
#include <string>

// Minimal Music interface required by `Esp32Music` (used via `override`).
class Music {
public:
    virtual ~Music() = default;

    virtual bool Download(const std::string& song_name, const std::string& artist_name) = 0;
    virtual std::string GetDownloadResult() = 0;

    virtual bool StartStreaming(const std::string& music_url) = 0;
    virtual bool StopStreaming() = 0;

    virtual size_t GetBufferSize() const = 0;
    virtual bool IsDownloading() const = 0;
    virtual int16_t* GetAudioData() = 0;
};

#endif // XIAOZHI_MUSIC_H



