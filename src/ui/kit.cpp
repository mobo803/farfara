#include "kit.hpp"
#include "src/misc/lv_text_private.h"
#include <algorithm>
#include <deque>
#include <map>
#include <vector>

namespace far::ui {
namespace {
std::map<int,lv_font_t*> fonts;
std::deque<Hit> hits;
std::vector<lv_obj_t*> content;
struct Letter { const lv_font_t* font; uint32_t code; };
std::deque<Letter> letters;
lv_image_dsc_t masks[64];

}
const lv_font_t* face(int size,bool bold) {
    auto& f=fonts[size*2+bold];
    if(!f) f=lv_tiny_ttf_create_data_ex(bold?fontBold:fontMedium,bold?fontBoldSize:fontMediumSize,size,
                                        LV_FONT_KERNING_NORMAL,96);
    return f;
}
// Montserrat's own line height is 1.22. The design uses 1.15.
int lineSpace(int size) { return -(size*7+50)/100; }
lv_obj_t* box(int x,int y,int w,int h,int color,int radius,lv_obj_t* parent) {
    auto o=lv_obj_create(parent?parent:lv_screen_active());
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE); lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o,w,h); lv_obj_set_pos(o,x,y);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,radius,0);
    return o;
}
// LVGL centres wrapped lines including their trailing space. Own breaks keep every line exact.
static std::string wrap(const std::string& value,int w,const lv_font_t* font) {
    std::string out=value;
    size_t line=0, space=std::string::npos;
    for(size_t i=0;i<=out.size();i++) {
        if(i<out.size() && out[i]!=' ' && out[i]!='\n') continue;
        if(space!=std::string::npos && lv_text_get_width(out.c_str()+line,uint32_t(i-line),font,0)>w) {
            out[space]='\n'; line=space+1;
        }
        space=i;
        if(i<out.size() && out[i]=='\n') { line=i+1; space=std::string::npos; }
    }
    return out;
}
lv_obj_t* text(const std::string& value,int x,int cy,int w,int size,int color,bool bold,lv_text_align_t align,lv_obj_t* parent) {
    auto o=lv_label_create(parent?parent:lv_screen_active());
    lv_obj_set_style_text_font(o,face(size,bold),0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_set_style_text_align(o,align,0);
    lv_obj_set_style_text_line_space(o,lineSpace(size),0);
    lv_obj_set_width(o,w);
    lv_label_set_text(o,wrap(value,w,face(size,bold)).c_str());
    lv_obj_align(o,LV_ALIGN_LEFT_MID,x,cy-(parent?lv_obj_get_style_height(parent,LV_PART_MAIN):480)/2);
    return o;
}
lv_obj_t* icon(lv_obj_t* parent,Icon which,int size,int color,int cx,int cy) {
    for(unsigned i=0;i<iconCount && i<std::size(masks);i++) {
        auto& m=iconMasks[i];
        if(m.icon!=which || m.size!=size) continue;
        auto& d=masks[i];
        d.header.magic=LV_IMAGE_HEADER_MAGIC; d.header.cf=LV_COLOR_FORMAT_A8;
        d.header.w=d.header.h=d.header.stride=size;
        d.data=m.data; d.data_size=size*size;
        auto o=lv_image_create(parent?parent:lv_screen_active());
        lv_image_set_src(o,&d);
        lv_obj_set_style_image_recolor(o,lv_color_hex(color),0);
        lv_obj_set_style_image_recolor_opa(o,LV_OPA_COVER,0);
        lv_obj_set_pos(o,cx-size/2,cy-size/2);
        return o;
    }
    LV_LOG_ERROR("Icon %d in %d px fehlt",int(which),size);
    return nullptr;
}
void pressable(lv_obj_t* o,int color) {
    lv_obj_set_style_bg_color(o,lv_color_mix(lv_color_hex(white),lv_color_hex(color),56),LV_STATE_PRESSED);
    lv_obj_set_style_transform_width(o,-4,LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(o,-4,LV_STATE_PRESSED);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
}
Hit& press(App& app,Action action,lv_obj_t* o,int arg) {
    auto& hit=hits.emplace_back(Hit{&app,action,arg,o});
    lv_obj_add_event_cb(o,[](lv_event_t* ev){
        auto h=static_cast<Hit*>(lv_event_get_user_data(ev));
        h->app->tap(h->action,lv_tick_get(),h->arg);
    },LV_EVENT_CLICKED,&hit);
    return hit;
}
lv_obj_t* tile(App& app,Action action,int x,int y,int w,int h,int color,int radius,int arg) {
    auto o=box(x,y,w,h,color,radius);
    pressable(o,color);
    press(app,action,o,arg);
    return o;
}
int textHeight(const char* value,int size,bool bold) {
    lv_point_t dim;
    lv_text_get_size(&dim,wrap(value,432,face(size,bold)).c_str(),face(size,bold),0,lineSpace(size),432,LV_TEXT_FLAG_NONE);
    return dim.y;
}
int fitSize(const char* value,int height) {
    for(int size:{80,70,62,56,50,45,40,36,32,28}) {
        bool whole=true;
        for(const char* at=value;*at && whole;) {
            auto end=at;
            while(*end && *end!=' ') ++end;
            whole=lv_text_get_width(at,uint32_t(end-at),face(size,true),0)<=432;
            at=*end?end+1:end;
        }
        if(whole && textHeight(value,size,true)<=height) return size;
    }
    return 28;
}
void prepare(const std::string& value,int size,bool bold) {
    for(uint32_t at=0;at<value.size();) letters.push_back({face(size,bold),lv_text_encoded_next(value.c_str(),&at)});
}
void prepareNext() {
    if(letters.empty()) return;
    const auto next=letters.front(); letters.pop_front();
    lv_font_glyph_dsc_t glyph{};
    if(!lv_font_get_glyph_dsc(next.font,&glyph,next.code,0) || !glyph.box_w) return;
    lv_font_get_glyph_bitmap(&glyph,nullptr);
    lv_font_glyph_release_draw_data(&glyph);
}
void guard(lv_obj_t* o) { content.push_back(o); }

bool batteryNumber(const App& a) {
    int percent=a.device.battery();
    return percent>=0 && (percent<=20 || a.device.charging());
}
int batteryColor(const App& a) {
    return a.device.charging()?mint:a.device.battery()<=20?coral:soft;
}
void battery(App& a,int x,int cy,bool always) {
    int percent=a.device.battery();
    bool number=batteryNumber(a);
    if(percent<0 || (!number && !always)) return;
    int color=batteryColor(a);
    auto shell=box(x,cy-10,34,20,ink,6);
    lv_obj_set_style_bg_opa(shell,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(shell,3,0);
    lv_obj_set_style_border_color(shell,lv_color_hex(color),0);
    box(x+36,cy-4,4,8,color,2);
    box(x+5,cy-5,std::max(4,24*percent/100),10,color,2);
}
bool kitFits() {
    lv_obj_update_layout(lv_screen_active());
    int last=56;
    for(auto o:content) {
        lv_area_t bounds;
        lv_obj_get_coords(o,&bounds);
        if(bounds.y1<last || bounds.y2>=365 || bounds.x1<0 || bounds.x2>=480) return false;
        last=bounds.y2+1;
    }
    for(auto& h:hits) {
        lv_area_t r;
        lv_obj_get_coords(h.obj,&r);
        if(r.x1<0 || r.x2>=480 || r.x2-r.x1<63 || r.y2-r.y1<63) return false;
        if(h.checked && (r.y1<0 || r.y2>=480)) return false;
        for(auto& other:hits) {
            if(&other==&h) break;
            if(!h.checked || !other.checked) continue;
            lv_area_t b;
            lv_obj_get_coords(other.obj,&b);
            if(r.x1<=b.x2 && r.x2>=b.x1 && r.y1<=b.y2 && r.y2>=b.y1) return false;
        }
        for(unsigned i=0;i<lv_obj_get_child_count(h.obj);i++) {
            auto child=lv_obj_get_child(h.obj,i);
            lv_area_t b;
            lv_obj_get_coords(child,&b);
            if(b.y1<r.y1 || b.y2>r.y2 || b.x1<r.x1 || b.x2>r.x2) return false;
        }
    }
    return true;
}
void clearKit() {
    letters.clear(); hits.clear(); content.clear();
    blossom::forget(); rest::forget();
}
void releaseKit() {
    clearKit();
    hold::release(); badge::release();
    for(auto& f:fonts) if(f.second) lv_tiny_ttf_destroy(f.second);
    fonts.clear();
}
}
