#pragma once
#include "learning/engine.hpp"
namespace far {
struct Profile {
    std::string base;
    uint32_t seq=0;
    bool recovered=false;
    bool load(Engine&);
    bool save(const Engine&);
    // Factory reset. The caller must prevent any later save and restart.
    bool erase();
};
}
