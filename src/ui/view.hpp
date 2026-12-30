#pragma once
#include "app/app.hpp"
#include "lvgl.h"
namespace far {
extern const char* const topics[10];
namespace ui {
void frame(App&,uint32_t now);
bool fits();
void release();
}
}
