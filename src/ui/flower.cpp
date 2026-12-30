#include "kit.hpp"
#include <algorithm>
#include <vector>
#include "motion/timing.hpp"
namespace far::ui::blossom {
namespace {
const Artwork* art=nullptr;
lv_obj_t* obj=nullptr;
lv_image_dsc_t image{};
std::vector<uint16_t> canvas;
int shown=-1;
}
void forget() { obj=nullptr; }
void create(const Artwork& a,int y) {
    art=&a; shown=-1;
    canvas.assign(size_t(a.w)*a.h,0);
    image.header.magic=LV_IMAGE_HEADER_MAGIC; image.header.cf=LV_COLOR_FORMAT_RGB565;
    image.header.w=a.w; image.header.h=a.h; image.header.stride=a.w*2;
    image.data=reinterpret_cast<const uint8_t*>(canvas.data()); image.data_size=canvas.size()*2;
    obj=lv_image_create(lv_screen_active());
    lv_image_set_src(obj,&image);
    lv_obj_set_pos(obj,240-a.w/2,y);
}
// Every pixel knows its moment. The last 12 steps of 262 blend it in, so petals grow with a soft tip.
void open(float part) {
    if(!obj) return;
    int now=int(std::clamp(part,0.f,1.f)*262);
    if(now==shown) return;
    int low=std::min(now,shown)-12, high=std::max(now,shown);
    shown=now;
    auto source=reinterpret_cast<const uint16_t*>(art->pixels);
    for(size_t i=0;i<canvas.size();i++) {
        int born=art->born[i];
        if(born==255 || born<low || born>high) continue;
        int k=std::clamp(now-born,0,12);
        unsigned c=source[i];
        canvas[i]=uint16_t((((c>>11)*k/12)<<11)|((((c>>5)&63)*k/12)<<5)|((c&31)*k/12));
    }
    lv_obj_invalidate(obj);
}
}
namespace far::ui::rest {
namespace {
lv_obj_t* obj=nullptr;
lv_image_dsc_t image{};
unsigned step=0;     // goes on from one rest to the next
uint32_t moved=0;
void place() {
    const auto at=wander(step);
    lv_obj_set_pos(obj,240-flowerRest.w/2+at.x,240-flowerRest.h/2+at.y);
}
}
void forget() { obj=nullptr; }
void create(bool entering) {
    if(entering) { ++step; moved=lv_tick_get(); }
    image.header.magic=LV_IMAGE_HEADER_MAGIC; image.header.cf=LV_COLOR_FORMAT_I8;
    image.header.w=image.header.stride=flowerRest.w; image.header.h=flowerRest.h;
    image.data=flowerRest.data; image.data_size=flowerRest.bytes;
    obj=lv_image_create(lv_screen_active());
    lv_image_set_src(obj,&image);
    place();
}
void animate(uint32_t now) {
    if(!obj || now-moved<timing::wander) return;
    ++step; moved=now;
    place();
}
}
