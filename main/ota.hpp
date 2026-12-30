#pragma once
#include <string>
namespace boardota {
void window(bool open);
std::string status();
// A signed reset needs the UI task to stop using the profile. The UI parks itself and
// only shows status() until the restart, or continues when the reset did not start.
bool resetting();
void park(bool parked);
}
