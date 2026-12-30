#pragma once
#include "device.hpp"
#include "storage/profile.hpp"
#include "motion/timing.hpp"

namespace far {
enum class Page { Boot, Question, Answer, Complete, Menu, Settings, Topics, Goal, Light,
                  Volume, Equipment, Update, Wifi, WifiKey, Talk, Empty, Error, Fading, Sleep,
                  OffAsk, Off };
enum class Action { Back, Menu, Daily, Free, Talk, Settings, Standby, Reveal, Sound,
                    Unknown, Known, Topics, Goal, Light, Volume, Minus, Plus, More,
                    Select, Retry, Power, Equipment, Update, Wifi, Load, Scan, Network, Ask, OffAsk, Off };
struct App {
    explicit App(Device& hw): device(hw) { profile.base=device.profilePath(); }
    Device& device;
    Catalog deck;
    Profile profile;
    Engine engine;
    Page page=Page::Boot, resume=Page::Question;
    uint16_t current=0;
    bool awaitingAudio() const { return waitingAudio!=0; }
    bool freeMode=false, soundError=false, dimmed=false;
    bool dark=false;         // switched off, although the program still runs: on the Mac, or without a power switch
    unsigned restLight() const; // brightness of the blossom in standby
    // Short note about the recordings, only after the device has been put on the charging station.
    struct Notice { enum class Tone { Info, Good, Bad } tone=Tone::Info; std::string text; uint32_t began=0, since=0; bool done=false; } notice;
    bool noticeVisible(uint32_t now) const;
    std::string issueTitle, issue, updateMessage;
    uint32_t updateChecked=0;
    unsigned wifiPage=0;
    Network selectedNetwork;
    void connectNetwork(const std::string& password,uint32_t now);

    uint32_t since=0, idle=0, bootLength=timing::start;
    uint32_t exposed=0;      // when the present touch targets appeared
    bool guarded=false;
    bool keyDown=false;      // the power key is pressed since keySince
    uint32_t keySince=0;
    uint32_t saves=0, slowestSave=0; // profile writes and their longest duration in ms
    // How far the key was held: nothing to show, on the way to standby, standby on release.
    enum class Hold { None, Early, Rest };
    Hold hold(uint32_t now) const;
    Voice voice=Voice::Ready;
    uint32_t voiceSince=0;
    // Conversation page: brief pointer to the top key, and the touch fallback after a tap.
    bool hinting=false, asking=false;
    uint32_t hintSince=0;
    uint32_t revision=0;
    void boot(uint32_t now,bool wake=false);
    void tick(uint32_t now);
    void act(Action action,uint32_t now,int arg=0);
    void tap(Action action,uint32_t now,int arg=0);
    void activity(uint32_t now);
    void show(Page p,uint32_t now);
    void refresh() { ++revision; }
    const Card* card() const { return deck.find(current); }
private:
    unsigned mediaRevision=0;
    uint16_t waitingAudio=0;
    bool dockJob=false, dockSeen=false, dockPending=false, firstSupply=true;
    uint32_t dockCheck=0, syncEvents=0, onBattery=0;
    bool announce=false, tracking=false; // tell about the next, about the running comparison
    void observe(uint32_t now);
    void yield();
    void task(Job,std::vector<uint16_t> ids={},Login login={});
    unsigned shining=0;
    int fadeFrom=0;
    void shine(unsigned percent);
    void switchOff(uint32_t now);
    void rest(uint32_t now);
    void startVoice(uint32_t now);
    void supply(uint32_t now);
    void error(const char* title,const char* message,uint32_t now);
    void replan(bool newTopic);
    bool enterDay(uint32_t now);
    void learn(bool practice,uint32_t now);
    bool commit(uint32_t now);
};
struct PowerButton {
    bool held=false, consumed=false;
    void update(App& app,bool down,uint32_t now);
};
}
