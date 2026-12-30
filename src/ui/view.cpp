#include "kit.hpp"
#include <algorithm>
#include <cmath>

namespace far::ui {
namespace {
using std::to_string;
const char* const shortNames[]={"Alles","Basis","Alltag","Reisen","Apotheke","Kontakt","Essen","Freizeit","Einkauf","Zeit"};
lv_obj_t *waves[2]{}, *topics_=nullptr;
int topicScroll=0;
bool pending=false; // the next texts are not prepared yet
struct Shown { // what the previous drawing showed
    uint32_t revision=0, since=0;
    Page page=Page::Sleep;
} before;

void top(App& a,const std::string& name,Action action=Action::Back,Icon mark=Icon::Back) {
    text(name,24,50,360,38,white,true,LV_TEXT_ALIGN_LEFT);
    icon(tile(a,action,392,14,72,72,slate,36),mark,36,white,36,36);
}
// Names from outside stay on one line and end in dots.
void oneLine(lv_obj_t* label,const std::string& value) {
    lv_label_set_long_mode(label,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(label,38);
    lv_label_set_text(label,value.c_str());
    if(lv_obj_get_parent(label)!=lv_screen_active()) lv_obj_set_y(label,0);
}
std::string percent(int v) { return to_string(v)+" %"; }

void progress(App& a) {
    auto& s=a.engine.s;
    const int x=24, width=(batteryNumber(a)?306:456)-x, n=s.total;
    if(a.freeMode || !n) return;
    if(n>20) {
        box(x,32,width,8,track,4);
        if(s.pos) box(x,32,std::max(8,width*s.pos/n),8,gold,4);
        return;
    }
    const int gap=n>10?4:6;
    const float part=float(width-(n-1)*gap)/n;
    for(int i=0;i<n;i++) {
        int left=x+int(i*(part+gap)+.5f), right=x+int(i*(part+gap)+part+.5f);
        box(left,32,right-left,8,i==s.pos?white:i<s.pos?gold:track,4);
    }
}
constexpr int upper=66, lower=352; // card text
int promptSize(const Card& c) { return fitSize(c.de,lower-upper-20); }
int answerSize(const Card& c) { return fitSize(c.en,lower-upper-textHeight(c.de,30,false)-18); }
// Rasterizing large letters is slow on the device. It happens while the current card is being read.
void lookAhead(App& a) {
    auto c=a.card();
    if(!c) return;
    if(a.page==Page::Question) { prepare(c->en,answerSize(*c),true); prepare(c->de,30,false); }
    auto& s=a.engine.s;
    if(a.freeMode || s.pos+1>=s.total) return;
    if(auto next=a.deck.find(s.queue[s.pos+1])) prepare(next->de,promptSize(*next),true);
}
void card(App& a) {
    auto c=a.card();
    auto& s=a.engine.s;
    const bool answer=a.page==Page::Answer;
    if(a.profile.recovered) text("Stand gerettet",24,36,batteryNumber(a)?282:432,28,gold);
    else progress(a);
    if(batteryNumber(a)) {
        text(percent(a.device.battery()),316,36,90,28,a.device.charging()?mint:coral,false,LV_TEXT_ALIGN_RIGHT);
        battery(a,416,36,true);
    }
    if(!answer) {
        guard(text(c->de,24,(upper+lower)/2,432,promptSize(*c),white,true));
        icon(tile(a,Action::Reveal,24,368,432,96),Icon::Right,52,gold,216,48);
        return;
    }
    const int small=textHeight(c->de,30,false), size=answerSize(*c);
    const int main=textHeight(c->en,size,true), start=(upper+lower-small-18-main)/2;
    guard(text(c->de,24,start+small/2,432,30,soft));
    guard(text(c->en,24,start+small+18+main/2,432,size,white,true));
    auto down=tile(a,Action::Unknown,24,368,136,96,negative);
    icon(down,Icon::Down,50,coral,68,48);
    auto up=tile(a,Action::Known,320,368,136,96,positive);
    icon(up,Icon::Up,50,mint,68,48);
    const char* quiet=a.awaitingAudio()?"Lädt …":!s.volume?"Ton aus":a.soundError?"Offline":
        !a.device.sound().available(a.current) && (!a.device.media() || !a.device.media()->listed(a.current))?"Kein Ton":nullptr;
    if(quiet && !a.soundError) text(quiet,4,48,128,28,a.awaitingAudio()?blue:soft,false,LV_TEXT_ALIGN_CENTER,box(172,368,136,96,slate,26));
    else {
        auto sound=tile(a,Action::Sound,172,368,136,96,sky);
        if(quiet) text(quiet,4,48,128,28,blue,false,LV_TEXT_ALIGN_CENTER,sound);
        else {
            icon(sound,Icon::Speaker,48,blue,68,48);
            waves[0]=icon(sound,Icon::WaveNear,48,blue,68,48); waves[1]=icon(sound,Icon::WaveFar,48,blue,68,48);
        }
    }
}
void menu(App& a) {
    auto& s=a.engine.s;
    top(a,a.device.temporarySession()?"Testmenü":"Menü",Action::Back,Icon::Close);
    battery(a,330,50,true);
    // The menu always names the exact charge. Cards stay quiet until it matters.
    if(a.device.battery()>=0) text(percent(a.device.battery()),220,50,100,28,batteryColor(a),false,LV_TEXT_ALIGN_RIGHT);
    const int left=s.total-s.pos;
    auto o=tile(a,Action::Daily,24,98,432,126);
    text(!s.total?"Heute frei":left?"Heute üben":"Heute geschafft",24,44,340,38,white,true,LV_TEXT_ALIGN_LEFT,o);
    text(!s.total?"Nichts ist fällig":!left?"Morgen geht es weiter":left==1?"Noch 1 Karte":"Noch "+to_string(left)+" von "+to_string(s.total)+" Karten",
         24,90,340,28,soft,false,LV_TEXT_ALIGN_LEFT,o);
    icon(o,left?Icon::Right:Icon::Check,48,gold,384,63);
    o=tile(a,Action::Free,24,236,210,120);
    icon(o,Icon::Cards,42,mint,42,40); text("Frei üben",22,88,180,30,white,true,LV_TEXT_ALIGN_LEFT,o);
    o=tile(a,Action::Talk,246,236,210,120);
    icon(o,Icon::Bubble,42,blue,42,40); icon(o,Icon::Eyes,42,gold,42,40); text("Plaudern",22,88,180,30,white,true,LV_TEXT_ALIGN_LEFT,o);
    text("Einstellungen",4,48,208,28,white,true,LV_TEXT_ALIGN_CENTER,tile(a,Action::Settings,24,368,216,96));
    icon(tile(a,Action::Standby,252,368,96,96),Icon::Moon,42,soft,48,48);
    icon(tile(a,Action::OffAsk,360,368,96,96),Icon::Power,42,coral,48,48);
}
void offAsk(App& a) {
    top(a,"Ausschalten?");
    icon(nullptr,Icon::Power,76,coral,240,152);
    text("Zum Einschalten die Taste oben eine Sekunde drücken.",24,274,432,30,soft);
    text("Zurück",4,48,202,32,white,true,LV_TEXT_ALIGN_CENTER,tile(a,Action::Back,24,368,210,96));
    text("Aus",4,48,202,32,coral,true,LV_TEXT_ALIGN_CENTER,tile(a,Action::Off,246,368,210,96,negative));
}
void settings(App& a) {
    auto& s=a.engine.s;
    top(a,"Einstellungen");
    const struct { const char* name; std::string value; Action action; } options[]={
        {"Thema",shortNames[s.topic],Action::Topics},{"Tagesziel",to_string(s.goal),Action::Goal},
        {"Helligkeit",percent(s.light),Action::Light},{"Lautstärke",percent(s.volume),Action::Volume}};
    for(int i=0;i<4;i++) {
        auto o=tile(a,options[i].action,24+i%2*222,98+i/2*134,210,122);
        text(options[i].name,18,36,186,28,soft,false,LV_TEXT_ALIGN_LEFT,o);
        text(options[i].value,18,82,190,i?40:36,white,true,LV_TEXT_ALIGN_LEFT,o);
    }
    auto o=tile(a,Action::Equipment,24,368,432,96);
    icon(o,Icon::Wifi,42,blue,46,48); text("Gerät und WLAN",84,48,290,30,white,true,LV_TEXT_ALIGN_LEFT,o);
    icon(o,Icon::Next,34,soft,398,48);
}
void topicList(App& a,bool fresh) {
    top(a,"Thema",Action::Back);
    auto list=box(0,96,480,384,ink);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLLABLE); lv_obj_add_flag(list,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(list,LV_DIR_VER); lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_OFF);
    for(int i=0;i<10;i++) {
        bool chosen=a.engine.s.topic==i;
        auto o=box(0,i*78,480,78,ink,0,list);
        lv_obj_set_style_bg_color(o,lv_color_hex(slate),LV_STATE_PRESSED);
        lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
        press(a,Action::Select,o,i).checked=false;
        int size=32;
        const int room=chosen?384:440;
        while(size>28 && lv_text_get_width(topics[i],uint32_t(std::string(topics[i]).size()),face(size,chosen),0)>room) --size;
        text(topics[i],24,39,room,size,chosen?mint:white,chosen,LV_TEXT_ALIGN_LEFT,o);
        if(chosen) icon(o,Icon::Check,38,mint,436,39);
    }
    auto fade=box(0,418,480,62,ink);
    lv_obj_set_style_bg_grad_color(fade,lv_color_black(),0); lv_obj_set_style_bg_grad_dir(fade,LV_GRAD_DIR_VER,0);
    lv_obj_set_style_bg_main_opa(fade,LV_OPA_TRANSP,0); lv_obj_set_style_bg_grad_opa(fade,LV_OPA_COVER,0);
    lv_obj_update_layout(list);
    if(fresh) topicScroll=std::clamp(int(a.engine.s.topic)*78-156,0,396);
    lv_obj_scroll_to_y(list,topicScroll,LV_ANIM_OFF);
    topics_=list;
}
void value(App& a) {
    auto& s=a.engine.s;
    const bool goal=a.page==Page::Goal, light=a.page==Page::Light;
    top(a,goal?"Tagesziel":light?"Helligkeit":"Lautstärke");
    const int v=goal?s.goal:light?s.light:s.volume;
    text(goal?to_string(v):percent(v),24,goal?196:170,432,goal?150:100,white,true);
    if(goal) text("Karten pro Tag",24,306,432,32,soft);
    else {
        box(24,244,432,80,slate,26);
        const int w=std::max(80,432*v/100);
        box(24,244,w,80,gold,26);
        icon(nullptr,light?Icon::Sun:Icon::Speaker,light?42:40,0x1B1810,64,284);
        if(!light) { icon(nullptr,Icon::WaveNear,40,0x1B1810,64,284); icon(nullptr,Icon::WaveFar,40,0x1B1810,64,284); }
    }
    const bool down=v>(goal?5:light?10:0), up=v<(goal?50:100);
    icon(down?tile(a,Action::Minus,24,368,210,96):box(24,368,210,96,slate,26),Icon::Minus,52,down?white:0x5A554B,105,48);
    icon(up?tile(a,Action::Plus,246,368,210,96):box(246,368,210,96,slate,26),Icon::Plus,52,up?white:0x5A554B,105,48);
}
void equipment(App& a) {
    auto cache=a.device.media(); auto st=cache?cache->status():MediaStatus{};
    if(a.page==Page::Update) {
        top(a,"WLAN-Update");
        text(a.updateMessage,24,176,432,32,mint,true);
        text("Am Mac:\nWLAN-Update öffnen",24,300,432,28,soft);
        text("Version "+a.device.version(),24,414,432,28,white);
        return;
    }
    top(a,"Gerät");
    if(a.device.clockEstimated()) text("Uhrzeit kommt\nüber WLAN",150,50,230,28,soft,false,LV_TEXT_ALIGN_RIGHT);
    auto o=tile(a,Action::Wifi,24,98,432,76);
    icon(o,Icon::Wifi,42,blue,44,38); text("WLAN",80,38,120,30,white,true,LV_TEXT_ALIGN_LEFT,o);
    auto net=text(st.network,200,38,214,28,st.network=="Aus"?soft:mint,false,LV_TEXT_ALIGN_RIGHT,o);
    oneLine(net,st.network);
    o=box(24,186,432,102,slate,26);
    icon(o,Icon::Speaker,40,blue,44,34); icon(o,Icon::WaveNear,40,blue,44,34); icon(o,Icon::WaveFar,40,blue,44,34);
    text("Aussprache",80,34,180,30,white,true,LV_TEXT_ALIGN_LEFT,o);
    text(to_string(st.cached)+" bereit",250,34,164,28,soft,false,LV_TEXT_ALIGN_RIGHT,o);
    text(st.total && st.busy?to_string(st.done)+" von "+to_string(st.total)+" geladen":
         st.result=="Bereit" || st.result=="Netz auswählen"?"Neue lädt die Station":st.result,24,75,390,28,st.busy?blue:soft,false,LV_TEXT_ALIGN_LEFT,o);
    o=st.busy?box(24,300,432,76,slate,26):tile(a,Action::Load,24,300,432,76);
    text(st.busy?"Lädt …":"Nachladen",4,38,424,30,st.busy?soft:white,true,LV_TEXT_ALIGN_CENTER,o);
    o=tile(a,Action::Update,24,388,432,76);
    text("WLAN-Update",24,38,340,30,white,true,LV_TEXT_ALIGN_LEFT,o); icon(o,Icon::Next,34,soft,398,38);
}
void networks(App& a) {
    auto cache=a.device.media(); auto st=cache?cache->status():MediaStatus{};
    top(a,"WLAN"); text(st.result,24,108,432,28,soft,false,LV_TEXT_ALIGN_LEFT);
    for(unsigned i=3*a.wifiPage;i<st.networks.size() && i<3*(a.wifiPage+1);i++) {
        auto o=tile(a,Action::Network,24,136+int(i%3)*76,432,68,slate,26,i);
        const bool known=st.networks[i].known;
        auto name=text(st.networks[i].name,24,34,known?250:384,30,white,true,LV_TEXT_ALIGN_LEFT,o);
        oneLine(name,st.networks[i].name);
        if(known) text("bekannt",280,34,134,28,mint,false,LV_TEXT_ALIGN_RIGHT,o);
    }
    const bool more=st.networks.size()>3;
    text("Neu suchen",4,48,more?202:424,30,white,true,LV_TEXT_ALIGN_CENTER,tile(a,Action::Scan,24,368,more?210:432,96));
    if(more) text("Weitere",4,48,202,30,white,true,LV_TEXT_ALIGN_CENTER,tile(a,Action::More,246,368,210,96));
}
// Every printable character of a WLAN password is reachable on these boards.
struct Keyboard {
    App* app;
    std::string entry;
    int board=0; // a–z, A–Z, digits and signs, further signs
    lv_obj_t *field=nullptr, *keys[30]{}, *labels[27]{};
    void show() {
        static const char* const sets[]={"abcdefghijklmnopqrstuvwxyz","ABCDEFGHIJKLMNOPQRSTUVWXYZ",
            "1234567890.,-_!?@#$%&*+=/:"," ;'\"()[]{}<>\\|^~`"};
        auto set=sets[board]; const int n=int(std::string(set).size());
        for(int i=0;i<26;i++) lv_label_set_text(labels[i],i>=n?"":set[i]==' '?"leer":std::string(1,set[i]).c_str());
        lv_label_set_text(labels[26],board<2?"12#":"abc");
        // Keep the end of a long entry in view.
        auto tail=entry; bool cut=false;
        while(lv_text_get_width(tail.c_str(),tail.size(),face(30,true),0)>(cut?376:404)) { tail.erase(0,1); cut=true; }
        lv_label_set_text(field,((cut?"…":"")+tail).c_str());
    }
    void hit(int i) {
        if(i<26) {
            std::string t=lv_label_get_text(labels[i]);
            if(!t.empty() && entry.size()<63) entry+=t=="leer"?" ":t;
        } else if(i==26) board=board<2?1-board:5-board;
        else if(i==27) board=board<2?2:0;
        else if(i==28) { if(!entry.empty()) entry.pop_back(); }
        else { if(entry.size()>=8) { auto secret=std::move(entry); entry.clear(); app->connectNetwork(secret,lv_tick_get()); } return; }
        show();
    }
} keyboard;
void password(App& a,bool fresh) {
    if(fresh) { keyboard.entry.clear(); keyboard.board=0; }
    keyboard.app=&a;
    auto name=text(a.selectedNetwork.name,24,38,360,30,white,true,LV_TEXT_ALIGN_LEFT);
    oneLine(name,a.selectedNetwork.name); lv_obj_align(name,LV_ALIGN_TOP_LEFT,24,19);
    icon(tile(a,Action::Back,400,4,68,68,slate,34),Icon::Back,36,white,34,34);
    keyboard.field=text("",20,31,408,30,white,true,LV_TEXT_ALIGN_LEFT,box(16,78,448,62,slate,26));
    for(int i=0;i<30;i++) {
        const int color=i==29?positive:slate;
        auto key=box(3+i%6*159/2,149+i/6*66,76,64,color,20);
        pressable(key,color);
        lv_obj_add_event_cb(key,[](lv_event_t* ev){ keyboard.hit(int(intptr_t(lv_event_get_user_data(ev)))); },LV_EVENT_CLICKED,reinterpret_cast<void*>(intptr_t(i)));
        keyboard.keys[i]=key;
        if(i==26) icon(key,Icon::Shift,36,white,38,32);
        else if(i==28) icon(key,Icon::Erase,36,white,38,32);
        else if(i==29) icon(key,Icon::Check,38,mint,38,32);
        else keyboard.labels[i==27?26:i]=text("",0,32,76,i==27?26:32,white,true,LV_TEXT_ALIGN_CENTER,key);
    }
    keyboard.show();
}
void notice(App& a) {
    const bool error=a.page==Page::Error;
    icon(nullptr,Icon::Cards,76,error?coral:soft,240,70);
    text(error?a.issueTitle:"Keine Karten",24,150,432,44,white,true);
    text(error?a.issue:a.freeMode?"In diesem Thema sind gerade keine weiteren Karten frei.":"Heute ist nichts mehr fällig.",24,262,432,30,soft);
    text(error?"Neu versuchen":"Zum Menü",4,48,424,34,white,true,LV_TEXT_ALIGN_CENTER,tile(a,error?Action::Retry:Action::Menu,24,368,432,96));
}
void render(App& app,bool fresh) {
    auto root=lv_screen_active();
    if(topics_) topicScroll=lv_obj_get_scroll_y(topics_);
    topics_=nullptr;
    clearKit(); pending=false;
    lv_obj_clean(root);
    waves[0]=waves[1]=nullptr;
    lv_obj_remove_style_all(root);
    lv_obj_remove_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(root,lv_color_black(),0);
    lv_obj_set_style_bg_opa(root,LV_OPA_COVER,0);
    auto& s=app.engine.s;
    switch(app.page) {
    case Page::Boot: blossom::create(flowerLarge,60); text("farfara",24,376,432,52,white); break;
    case Page::Fading: case Page::Sleep:
        if(!app.dark) rest::create(before.page!=Page::Fading && before.page!=Page::Sleep);
        break;
    case Page::Question: case Page::Answer: card(app); pending=true; break;
    case Page::Complete: {
        blossom::create(flowerSmall,18);
        text("Geschafft!",24,276,432,64,white,true);
        text(to_string(s.total)+(s.total==1?" Karte geübt":" Karten geübt"),24,328,432,30,soft);
        icon(tile(app,Action::Menu,24,368,96,96),Icon::List,44,white,48,48);
        auto done=tile(app,Action::Standby,132,368,324,96,positive);
        icon(done,Icon::Moon,42,mint,62,48); text("Fertig",104,48,200,36,mint,true,LV_TEXT_ALIGN_LEFT,done);
        break;
    }
    case Page::Menu: menu(app); break;
    case Page::Settings: settings(app); break;
    case Page::Topics: topicList(app,fresh); break;
    case Page::Goal: case Page::Light: case Page::Volume: value(app); break;
    case Page::Update: case Page::Equipment: equipment(app); break;
    case Page::Wifi: networks(app); break;
    case Page::WifiKey: password(app,fresh); break;
    case Page::Talk: talk::build(app,fresh); break;
    case Page::Empty: case Page::Error: notice(app); break;
    case Page::OffAsk: offAsk(app); break;
    case Page::Off: icon(nullptr,Icon::Power,76,soft,240,190); text("Ausschalten …",24,300,432,40,white,true); break;
    }
    lv_obj_update_layout(root);
}
}
void frame(App& app,uint32_t now) {
    if(before.revision!=app.revision) {
        const bool fresh=before.page!=app.page || before.since!=app.since;
        render(app,fresh);
        before.revision=app.revision; before.page=app.page; before.since=app.since;
    } else if(pending) { pending=false; lookAhead(app); } // only after the new page is on the display
    else prepareNext();
    badge::show(app,now);
    hold::show(app,now);
    const uint32_t t=now-app.since;
    if(app.page==Page::Boot) blossom::open(t/(app.bootLength*.94f));
    if(app.page==Page::Complete) blossom::open(t/float(timing::bloom));
    rest::animate(now);
    if(app.page==Page::Talk) talk::animate(app,now);
    if(waves[0]) {
        bool active=app.device.sound().playing();
        for(int i=0;i<2;i++) {
            int opa=active && (now/200)%2==unsigned(i)?70:255;
            if(lv_obj_get_style_opa(waves[i],LV_PART_MAIN)!=opa) lv_obj_set_style_opa(waves[i],opa,0);
        }
    }
}
bool fits() {
    if(!kitFits() || !badge::fits()) return false;
    if(before.page==Page::WifiKey) for(auto key:keyboard.keys) {
        lv_area_t r;
        lv_obj_get_coords(key,&r);
        if(r.x1<0 || r.x2>=480 || r.y2>=480 || r.x2-r.x1<63 || r.y2-r.y1<63) return false;
    }
    return true;
}
void release() {
    clearKit();
    lv_obj_clean(lv_screen_active());
    releaseKit();
    waves[0]=waves[1]=nullptr; topics_=nullptr;
    before=Shown{};
}
}
