#include "kit.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

// The conversation page is a face. Blue rim: the microphone is open. Yellow rim: Farfara speaks.
namespace far::ui::talk {
namespace {
struct Spring {
    float at=0, speed=0;
    void jump(float v) { at=v; speed=0; }
    void follow(float target,float dt) { speed+=((target-at)*220-speed*23)*dt; at+=speed*dt; }
};
Spring high, centre, side, tilt;
constexpr int rimBase=8, rimSwing=12;
float loud=0, rimOpa=0, rimGold=0, shade=0, voicing=0;
int rimWidth=rimBase, rimAlpha=0, rimColor=blue;
// Own clocks for pulse and blink. They advance with the drawn time, so a stalled frame never skips a phase.
float pulse=0, blink=0;
uint32_t last=0;
lv_obj_t *eyes[2]{}, *rim=nullptr, *arrow=nullptr;
int drawn[2][4];
bool slanted=false;

bool trouble(Voice v) {
    return v==Voice::Setup || v==Voice::WifiError || v==Voice::ServiceError || v==Voice::AudioError ||
           v==Voice::MicDenied || v==Voice::Unavailable;
}
bool again(Voice v) { return v==Voice::Ready || v==Voice::Finished || (trouble(v) && v!=Voice::Unavailable); }
bool raised(Voice v) { return again(v) || v==Voice::Unavailable || v==Voice::MicPermission; }
struct Pose { float h,y,side,tilt; };
Pose pose(Voice v) {
    if(trouble(v)) return {74,168,0,0};
    if(raised(v)) return {150,178,0,0};
    switch(v) {
    case Voice::Connecting: return {14,240,0,0};
    case Voice::Hearing: return {218,240,0,6};
    case Voice::Wait: return {112,197,38,0};
    case Voice::Speaking: return {164,240,0,0};
    default: return {200,240,0,0};
    }
}
void drawRim(lv_event_t* ev) {
    if(rimAlpha<3) return;
    lv_draw_border_dsc_t d;
    lv_draw_border_dsc_init(&d);
    // The band reaches past the visible glass on purpose, so the housing forms its outer edge.
    // The larger inner radius makes it a little thicker in the corners.
    constexpr int beyond=12;
    d.color=lv_color_hex(rimColor); d.opa=rimAlpha; d.width=rimWidth+beyond; d.radius=rimCorner+beyond; d.side=LV_BORDER_SIDE_FULL;
    lv_area_t area{-beyond,-beyond,479+beyond,479+beyond};
    lv_draw_border(lv_event_get_layer(ev),&d,&area);
}
// Redraw only the frame itself, a quarter of the screen. The display transfer is the bottleneck on the device.
void refreshRim() {
    constexpr int arc=60, wide=28; // beyond 60 pixels from the corner the arc stays within 28 of the edge, even at full width
    constexpr int far=479, in=far-arc, edge=far-wide+1;
    for(lv_area_t strip:{lv_area_t{0,0,arc-1,arc-1},{in+1,0,far,arc-1},{0,in+1,arc-1,far},{in+1,in+1,far,far},
                         {arc,0,in,wide-1},{arc,edge,in,far},{0,arc,wide-1,in},{edge,arc,far,in}})
        lv_obj_invalidate_area(rim,&strip);
}
int blend(int a,int b,float part) {
    int out=0;
    for(int s:{16,8,0}) {
        int u=(a>>s)&255, v=(b>>s)&255;
        out|=int(u+(v-u)*part)<<s;
    }
    return out;
}
}
namespace {
// Moves everything on by the given time. Drawing happens in paint().
void advance(App& app,float seconds) {
    const auto v=app.voice;
    auto service=app.device.conversation();
    const bool speaking=v==Voice::Speaking, listening=v==Voice::Listen || v==Voice::Hearing;
    float level=!service?0:speaking?service->level()/100.f:listening?service->input()/100.f:0;
    level=std::min(1.f,std::sqrt(level)); // quiet speech should stay visible
    loud+=(level-loud)*(1-std::exp(-seconds/(level>loud?.05f:.14f)));
    auto target=pose(v);
    for(float left=seconds;left>0;left-=.008f) {
        float dt=std::min(left,.008f);
        high.follow(target.h,dt); centre.follow(target.y,dt); side.follow(target.side,dt); tilt.follow(target.tilt,dt);
    }
    const float fade=1-std::exp(-seconds/.09f);
    rimOpa+=((speaking||listening?1:0)-rimOpa)*fade;
    if(speaking || listening) rimGold+=((speaking?1:0)-rimGold)*fade;
    voicing+=((speaking?1:0)-voicing)*fade;
    float opa=app.asking && !raised(v)?90:255;
    if(v==Voice::Connecting) {
        pulse=std::fmod(pulse+seconds,2.8f);
        opa=std::min(opa,178+77*std::cos(pulse*6.2832f/2.8f));
        blink=0;
    } else {
        pulse=0;
        blink=std::fmod(blink+seconds,4.8f);
    }
    shade+=(opa-shade)*fade;
}
void paint(App& app) {
    int width=rimBase+2*int(rimSwing/2*loud+.5f), alpha=int(rimOpa*255+.5f), color=blend(blue,gold,rimGold);
    if(width!=rimWidth || std::abs(alpha-rimAlpha)>9 || (alpha!=rimAlpha && (alpha<3 || alpha>252)) || color!=rimColor) {
        rimWidth=width; rimAlpha=alpha; rimColor=color;
        refreshRim();
    }
    const float lid=blink>4.5f?1-.94f*std::pow(std::sin((blink-4.5f)*3.1416f/.3f),2):1;
    const float stretch=1+voicing*(.26f*loud-.1f);
    const int h=std::max(8,int(high.at*stretch*lid+.5f)), opa=std::clamp(int(shade+.5f),0,255);
    for(int i=0;i<2;i++) {
        int x=(i?270:88)+int(std::lround(side.at));
        int y=int(std::lround(centre.at+(i?-tilt.at:tilt.at)-16*loud*voicing))-(slanted?61:h/2);
        int next[]={x,y,h,opa};
        auto& old=drawn[i];
        if(next[0]!=old[0] || next[1]!=old[1]) lv_obj_set_pos(eyes[i],x,y);
        if(next[2]!=old[2] && !slanted) lv_obj_set_height(eyes[i],h);
        if(next[3]!=old[3]) lv_obj_set_style_opa(eyes[i],opa,0);
        std::copy(next,next+4,old);
    }
    if(arrow) {
        // Four nods. Derived from the hint's own start, so a redraw in between changes nothing.
        const uint32_t t=lv_tick_get()-app.hintSince;
        lv_obj_set_style_translate_y(arrow,t<3360?int(std::lround(-8*std::pow(std::sin(t*3.1416f/840),2))):0,0);
    }
}
}
void build(App& app,bool entering) {
    const auto v=app.voice;
    auto p=pose(v);
    if(entering) {
        high.jump(14); centre.jump(p.y); side.jump(0); tilt.jump(0);
        loud=rimOpa=rimGold=voicing=pulse=blink=0; shade=255;
        rimWidth=rimBase; rimAlpha=0; rimColor=blue;
        last=app.since;
    }
    for(auto& eye:drawn) for(int& n:eye) n=-999;
    if(!raised(v)) {
        auto screen=box(0,0,480,480,ink);
        lv_obj_set_style_bg_opa(screen,LV_OPA_TRANSP,0);
        lv_obj_add_flag(screen,LV_OBJ_FLAG_CLICKABLE);
        press(app,Action::Ask,screen).checked=false;
    }
    // The worried eyes are other shapes. They fade in instead of popping up.
    if(trouble(v)!=slanted && !entering) shade=0;
    slanted=trouble(v); arrow=nullptr;
    rim=box(0,0,480,480,ink);
    lv_obj_set_style_bg_opa(rim,LV_OPA_TRANSP,0);
    lv_obj_add_event_cb(rim,drawRim,LV_EVENT_DRAW_MAIN,nullptr);
    for(int i=0;i<2;i++) {
        eyes[i]=slanted?icon(nullptr,i?Icon::WorryRight:Icon::WorryLeft,122,gold,0,0):box(i?270:88,0,122,74,gold,56);
    }
    paint(app); // a rebuilt page shows the eyes at once where they were
    battery(app,46,56,true); // clear of the rim in the corner, even at full width
    if(batteryNumber(app)) text(std::to_string(app.device.battery())+" %",90,56,90,28,app.device.charging()?mint:coral,false,LV_TEXT_ALIGN_LEFT);
    if(raised(v)) {
        const char* title=""; const char* more="";
        switch(v) {
        case Voice::Finished: title="Gespräch beendet"; break;
        case Voice::Setup: title="Noch nicht verbunden"; more="Am Mac einrichten"; break;
        case Voice::WifiError: title="Kein WLAN"; break;
        case Voice::ServiceError: title="Dienst nicht erreichbar"; break;
        case Voice::AudioError: title="Ton prüfen"; more="Lautstärke oder Audiogerät"; break;
        case Voice::MicDenied: title="Mikrofon gesperrt"; more="Mac: Datenschutz, Mikrofon"; break;
        case Voice::MicPermission: title="Mikrofon erlauben"; more="Im Mac-Fenster bestätigen"; break;
        case Voice::Unavailable: title="Nur am Gerät"; break;
        default: break;
        }
        text(title,24,*more?286:306,432,36,white,true);
        if(*more) text(more,24,330,432,28,soft);
        if(again(v)) {
            icon(tile(app,Action::Back,24,368,210,96,negative),Icon::Hang,50,coral,105,48);
            icon(tile(app,Action::Talk,246,368,210,96,positive),Icon::Mic,48,mint,105,48);
        } else icon(tile(app,Action::Back,192,368,96,96,negative,48),Icon::Hang,50,coral,48,48);
        return;
    }
    if(app.hinting) {
        auto pill=box(166,14,148,64,negative,32);
        arrow=icon(pill,Icon::Top,36,coral,48,34);
        icon(pill,Icon::Hang,42,coral,100,32);
    }
    if(app.asking) {
        auto end=tile(app,Action::Back,192,368,96,96,negative,48);
        icon(end,Icon::Hang,50,coral,48,48);
    }
}
void animate(App& app,uint32_t now) {
    if(!rim) return;
    const uint32_t passed=now-last;
    if(passed<33) return; // 30 even frames per second rather than 40 with gaps
    last=now;
    // After a stall the movement continues where it was. Catching up in one frame looks like a jump.
    advance(app,std::min<uint32_t>(passed,timing::frame)/1000.f);
    paint(app);
}
}
