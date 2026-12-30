#pragma once
#include "view.hpp"
#include <string>

// Building blocks shared by all pages. One unit is one display pixel.
namespace far::ui {
constexpr int ink=0x000000, white=0xFFF4E4, soft=0xB8B2A6, gold=0xFFD447, slate=0x221F19, track=0x3A362C,
    mint=0xA8D9B6, positive=0x1D3A29, coral=0xFFA69E, negative=0x3D2220, blue=0xA9CCF5, sky=0x1B2A3A;

// Visible corner radius of the panel, measured on a product image: 71 to 73 of 480 pixels.
constexpr int panelCorner=72, rimCorner=panelCorner+8;

// Names are shared with tools/icon_data.py.
enum class Icon { Right, Up, Down, Check, List, Speaker, WaveNear, WaveFar, Back, Next, Close, Minus, Plus, Moon,
                  Mic, Hang, Cards, Sun, Wifi, Erase, Shift, Top, WorryLeft, WorryRight, Power, Bubble, Eyes };
struct IconMask { Icon icon; uint16_t size; const unsigned char* data; };
extern const IconMask iconMasks[];
extern const unsigned iconCount;
extern const unsigned char fontMedium[], fontBold[];
extern const unsigned fontMediumSize, fontBoldSize;

struct Artwork { uint16_t w,h; const unsigned char *pixels, *born; };
extern const Artwork flowerLarge, flowerSmall;
struct Picture { uint16_t w,h; const unsigned char* data; uint32_t bytes; }; // palette of 256 colours, then one byte per pixel
extern const Picture flowerRest;
// Show the blossom opened to part 0 to 1. Only create() allocates.
namespace blossom {
void create(const Artwork&,int y);
void open(float part);
void forget();
}
// Standby shows nothing but a large, dim blossom. It wanders in small steps, so that no pixel ages alone.
namespace rest {
struct Offset { int x,y; };
constexpr int swing(int step,int turns) { const int t=step%(4*turns); return t<turns?t:t<3*turns?2*turns-t:t-4*turns; }
constexpr Offset wander(unsigned step) { return {6*swing(int(step%140),5),5*swing(int(step%140),7)}; }
void create(bool entering);
void animate(uint32_t now);
void forget();
}

const lv_font_t* face(int size,bool bold=false);
int lineSpace(int size);
lv_obj_t* box(int x,int y,int w,int h,int color,int radius=0,lv_obj_t* parent=nullptr);
// Text is centred on cy. Inside a tile the coordinates are relative to the tile.
lv_obj_t* text(const std::string& value,int x,int cy,int w,int size,int color=white,bool bold=false,
               lv_text_align_t align=LV_TEXT_ALIGN_CENTER,lv_obj_t* parent=nullptr);
lv_obj_t* icon(lv_obj_t* parent,Icon,int size,int color,int cx,int cy);
lv_obj_t* tile(App&,Action,int x,int y,int w,int h,int color=slate,int radius=26,int arg=0);
void pressable(lv_obj_t*,int color);
int textHeight(const char*,int size,bool bold);
int fitSize(const char*,int height); // largest word size whose words and lines fit the page width

// Puts letters into the font cache before they are needed, one per call of prepareNext().
void prepare(const std::string&,int size,bool bold);
void prepareNext();

struct Hit { App* app; Action action; int arg; lv_obj_t* obj; bool checked=true; };
Hit& press(App&,Action,lv_obj_t*,int arg=0);
void guard(lv_obj_t*);
bool kitFits();
void clearKit();
void releaseKit();

void battery(App&,int x,int cy,bool always);
bool batteryNumber(const App&);
int batteryColor(const App&);

// Covers any page while the power key is held.
namespace hold {
void show(App&,uint32_t now);
void release();
}
// The quiet note about the recordings that are being fetched at the charging station.
namespace badge {
void show(App&,uint32_t now);
bool fits();
void release();
}
namespace talk {
void build(App&,bool entering);
void animate(App&,uint32_t now);
}
}
