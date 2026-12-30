#include "kit.hpp"
#include <algorithm>

// Shown while the power key is held: what happens when it is released now, and how far the switch-off is.
namespace far::ui::hold {
namespace {
lv_obj_t *cover=nullptr, *ring=nullptr;
int stage=-1, angle=-1;
}
void release() {
    if(cover) lv_obj_delete(cover);
    cover=ring=nullptr; stage=angle=-1;
}
void show(App& app,uint32_t now) {
    const auto hold=app.hold(now);
    if(hold==App::Hold::None) { release(); return; }
    // Out of standby the key wakes the device, there is no second rest to offer.
    const bool asleep=app.page==Page::Sleep;
    const int next=asleep?2:hold==App::Hold::Rest?1:0;
    if(next!=stage) {
        release();
        stage=next;
        cover=box(0,0,480,480,ink,0,lv_layer_top());
        ring=lv_arc_create(cover);
        lv_obj_remove_style_all(ring);
        lv_obj_remove_flag(ring,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(ring,216,216); lv_obj_set_pos(ring,132,52);
        lv_arc_set_rotation(ring,270); lv_arc_set_bg_angles(ring,0,360); lv_arc_set_angles(ring,0,0);
        for(int part:{int(LV_PART_MAIN),int(LV_PART_INDICATOR)}) lv_obj_set_style_arc_width(ring,12,part);
        lv_obj_set_style_arc_color(ring,lv_color_hex(track),LV_PART_MAIN);
        lv_obj_set_style_arc_color(ring,lv_color_hex(stage?coral:blue),LV_PART_INDICATOR);
        icon(cover,stage==2?Icon::Power:Icon::Moon,76,stage==1?blue:soft,240,160);
        text(stage==0?"Weiter halten":stage==1?"Ruhemodus":"Aufwecken",24,326,432,44,white,true,LV_TEXT_ALIGN_CENTER,cover);
        text(stage==0?"für den Ruhemodus":"Jetzt loslassen.\nWeiter halten: Aus",24,406,432,30,soft,false,LV_TEXT_ALIGN_CENTER,cover);
    }
    // First lap to standby, second lap to off. Steps of six degrees keep the redrawn part small.
    const uint32_t t=now-app.keySince, from=stage==1?timing::rest:timing::brief, to=stage==0?timing::rest:timing::off;
    const int turn=int(std::min<uint32_t>(360,(t-from)*360/(to-from)))/6*6;
    if(turn!=angle) lv_arc_set_end_angle(ring,angle=turn);
}
}
