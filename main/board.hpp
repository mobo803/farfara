#pragma once
#include "ui/view.hpp"

namespace far {
// initBoard must mount audio and learning flash separately, then attach LVGL display/input.
// No assumptions about GPIOs, PMIC, codec, RTC, enable levels or panel bus.
struct Board : Device, Display, Input {
    virtual void poll(App& app,uint32_t now)=0;
};
Board* initBoard();
// Drawing cost since the last call, on the serial port. Quiet if nothing was drawn.
void reportFrames();
// Stops playback for good and detaches the clip storage. Only before a restart.
bool detachAudio();
}
