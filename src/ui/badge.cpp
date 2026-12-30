#include "kit.hpp"

namespace far::ui::badge {
namespace {
lv_obj_t *pill=nullptr, *label=nullptr;
std::string shown;
App::Notice::Tone tone=App::Notice::Tone::Info;
int place=0;
}
void release() {
    if(pill) lv_obj_delete(pill);
    pill=label=nullptr; shown.clear();
}
void show(App& app,uint32_t now) {
    if(!app.noticeVisible(now) || app.hold(now)!=App::Hold::None) { release(); return; }
    const auto& n=app.notice;
    // It covers the title of a page, on a card only the row above the text. In standby it stands at the bottom.
    const int next=app.page==Page::Fading || app.page==Page::Sleep?2:app.page==Page::Question || app.page==Page::Answer?1:0;
    if(!pill || n.tone!=tone || next!=place) {
        release();
        tone=n.tone; place=next;
        const int h=place?54:72;
        pill=box(place==2?52:place?24:12,place==2?400:place?12:14,376,h,slate,h/2,lv_layer_top());
        const bool good=tone==App::Notice::Tone::Good, bad=tone==App::Notice::Tone::Bad;
        icon(pill,good?Icon::Check:bad?Icon::Close:Icon::Wifi,good?38:bad?36:42,good?mint:bad?coral:blue,36,h/2);
        label=text("",62,h/2,306,28,white,false,LV_TEXT_ALIGN_LEFT,pill);
    }
    if(n.text!=shown) lv_label_set_text(label,(shown=n.text).c_str());
}
bool fits() {
    if(!label) return true;
    lv_obj_update_layout(label);
    return lv_obj_get_height(label)<48; // one line
}
}
