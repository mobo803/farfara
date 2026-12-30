#pragma once
#include <cstdint>
#include "protocol.hpp"

namespace board {
// After power-up the picture memory of the CO5300 holds noise. Switched on before the first frame it flashes in
// a random colour, so the panel stays off and dark until it holds a picture. Bus: set, command, wait, black.
template<class Bus> void startPanel(Bus& bus) {
    bus.set(0x51,0);
    bus.set(0xfe,0x20); bus.set(0x19,0x10); bus.set(0x1c,0xa0);
    bus.set(0xfe,0); bus.set(0xc4,0x80);
    bus.set(0x3a,0x55); bus.set(0x36,orientation);
    bus.set(0x35,0); bus.set(0x53,0x20); bus.set(0x51,0); bus.set(0x63,0xff);
    bus.command(0x11); bus.wait(120);
    bus.black();
}
// Only once the first frame has arrived completely. The light follows after the panel has settled.
template<class Bus> void lightPanel(Bus& bus,uint8_t level) {
    bus.command(0x29); bus.wait(20);
    bus.set(0x51,level);
}
}
