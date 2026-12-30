#pragma once
#include <cstdint>
namespace far::timing {
constexpr uint32_t start=1200, wake=560, fade=700, bloom=1130, hint=3600;
constexpr uint32_t dim=60000, sleep=120000, guard=230;
// Power key: a press up to brief is a tap, from rest on releasing means standby, at off the device switches off.
constexpr uint32_t brief=500, rest=1500, off=4000, farewell=900;
constexpr uint32_t shutdown=5*60000; // standby without external power ends in off
constexpr uint32_t wander=2*60000;   // the blossom of standby moves on, so that no pixel ages alone
// Note about the charging station: shortest look at a step, look at the result, room for learning after that or after a touch.
constexpr uint32_t step=900, result=4500, polite=5000, untouched=8000;
constexpr uint32_t frame=60; // longest step a continuous movement takes in one drawing
}
