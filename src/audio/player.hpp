#pragma once
#include <cstdint>
namespace far {
struct Player {
    virtual ~Player()=default;
    virtual bool available(uint16_t id)=0;
    virtual bool play(uint16_t id,int volume)=0;
    virtual bool playing()=0;
    virtual void stop()=0;
};
}
