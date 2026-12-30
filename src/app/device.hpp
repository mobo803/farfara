#pragma once
#include "audio/player.hpp"
#include "audio/cache.hpp"
#include "conversation/transport.hpp"
#include "vocabulary/catalog.hpp"
#include <string>

namespace far {
struct Device {
    virtual ~Device()=default;
    virtual uint32_t today() const=0;
    virtual int battery() const=0;
    virtual bool docked() const { return false; }
    virtual bool charging() const { return false; }
    virtual bool clockEstimated() const { return false; }
    virtual AudioCache* media() { return nullptr; }
    virtual void updateWindow(bool) {}
    virtual std::string updateStatus() const { return "Am Waveshare öffnen"; }
    virtual std::string version() const { return {}; } // two lines: version with commit, build date
    virtual Player& sound()=0;
    virtual std::string edition() const=0;
    virtual bool loadCatalog(Catalog& deck) { return deck.load(edition()); }
    virtual bool temporarySession() const { return false; }
    virtual std::string profilePath() const=0;
    virtual void brightness(unsigned percent)=0;
    // Saves power while the dim blossom stays visible. Brightness still applies.
    virtual void standby(bool asleep)=0;
    // Darkens the display and cuts the power. Returns if that is impossible.
    virtual void powerOff() { brightness(0); }
    virtual Conversation* conversation() { return nullptr; }
};
struct Input {
    virtual ~Input()=default;
    virtual void power(bool down,uint32_t now)=0;
    virtual void touch(int x,int y,bool down)=0;
};
struct Display {
    virtual ~Display()=default;
    virtual void present()=0;
};
}
