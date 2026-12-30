#pragma once
#include "audio/cache.hpp"
#include "voice_config.hpp"
namespace boardvoice {
// Single ownership of STA and SNTP across scans, media transfers and voice.
class Radio {
public:
    bool acquire(const std::atomic<bool>& cancel);
    bool connect(const Config&, const far::Login&, const std::atomic<bool>& cancel);
    bool clock(const std::atomic<bool>& cancel);
    bool timeArrived(); // true once after each answer of a time server
    std::vector<far::Network> scan(const Config&);
    std::string name() const;
    void release();
    std::atomic<bool> wanted{false}; // someone waits for the radio
private:
    void askTime();
};
Radio& radio();
far::AudioCache& media();
void startMedia();
}
