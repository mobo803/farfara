#include "app.hpp"
#include <algorithm>
#include <chrono>
namespace far {
void App::show(Page p,uint32_t now) {
    if(page==Page::Update && p!=page) device.updateWindow(false);
    if(p==Page::Update && p!=page) {
        yield();
        device.updateWindow(true);updateMessage=device.updateStatus();
    }
    if(page==Page::Wifi && p!=page) yield();
    if(p!=Page::Answer || page!=p) waitingAudio=0;
    if(p!=Page::Answer || page!=p) { device.sound().stop(); soundError=false; }
    if(page==Page::Talk && p!=page && device.conversation()) device.conversation()->stop();
    if(p==Page::Off) yield();
    if(p==Page::Sleep) onBattery=now;
    if(p==Page::Talk) {
        voice=device.conversation()?Voice::Ready:Voice::Unavailable;
        voiceSince=hintSince=now;
        hinting=true; asking=false;
    }
    page=p;
    if(p==Page::Talk && device.conversation()) startVoice(now);
    since=exposed=now;
    guarded=true;
    refresh();
}
void App::startVoice(uint32_t now) {
    yield();
    std::string words;
    const auto& s=engine.s;
    for(unsigned i=s.pos;i<s.total && i<s.pos+6u;i++) {
        auto c=deck.find(s.queue[i]); if(!c) continue;
        std::string word(c->en);
        if(word.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz .,!?()'-")!=std::string::npos || words.size()+word.size()>350) continue;
        if(!words.empty()) words+=", ";
        words+=word;
    }
    auto service=device.conversation(); service->vocabulary(words); service->start(s.volume);
    voice=service->state(); voiceSince=now; refresh();
}
void App::connectNetwork(const std::string& password,uint32_t now) {
    if(page!=Page::WifiKey || !device.media()) return;
    task(Job::Connect,{},{selectedNetwork.name,password});
    show(Page::Wifi,now);
}
// Another task goes first. An unfinished comparison starts again afterwards.
void App::yield() {
    auto cache=device.media(); if(!cache) return;
    if(dockJob && cache->busy()) { dockPending=dockSeen; announce=dockSeen && (announce || tracking); }
    if(tracking) { tracking=false; notice={}; }
    dockJob=false;
    cache->interrupt();
}
void App::task(Job job,std::vector<uint16_t> ids,Login login) {
    yield();
    device.media()->submit(job,std::move(ids),std::move(login));
}
void App::observe(uint32_t now) {
    if(notice.done && now-notice.since>=timing::result) notice={};
    if(!tracking) return;
    if(now-notice.since<timing::step) return; // every step stays long enough to be read
    const auto st=device.media()->status();
    auto say=[&](Notice::Tone tone,std::string text,bool done) {
        if(text==notice.text) return;
        if(done || notice.text=="Abgleich …") notice.since=now;
        notice.tone=tone; notice.text=std::move(text); notice.done=done;
    };
    if(st.busy) {
        if(st.loading && st.total) say(Notice::Tone::Info,"Audios laden "+std::to_string(std::min(st.done+1,st.total))+"/"+std::to_string(st.total),false);
        return;
    }
    tracking=false;
    switch(st.outcome) {
    case Outcome::Complete: say(Notice::Tone::Good,"Alles aktuell",true); break;
    case Outcome::Loaded: say(Notice::Tone::Good,st.done==1?"1 neue Aufnahme":std::to_string(st.done)+(st.done<100?" neue Aufnahmen":" neue Audios"),true); break;
    case Outcome::Offline: say(Notice::Tone::Bad,"Kein WLAN",true); break;
    case Outcome::Failed: say(Notice::Tone::Bad,st.result=="Speicher voll" || st.result=="Uhrzeit fehlt"?st.result:
        st.result.rfind("Server",0)==0?"Server offline":"Laden gescheitert",true); break;
    default: say(Notice::Tone::Info,"Unterbrochen",true); break;
    }
}
// The note never stands in the way of learning: after a few seconds it leaves until the result, unless nobody touches the device.
bool App::noticeVisible(uint32_t now) const {
    if(notice.text.empty() || dark) return false;
    switch(page) {
    case Page::Boot: case Page::Talk: case Page::Update: case Page::Equipment: case Page::Wifi: case Page::WifiKey:
    case Page::Off: case Page::OffAsk: case Page::Error: return false;
    case Page::Fading: case Page::Sleep: return true;
    default: return notice.done || now-notice.began<timing::polite || now-idle>=timing::untouched;
    }
}
void App::supply(uint32_t now) {
    auto cache=device.media(); if(!cache || !engine.s.day) return;
    if(device.docked()!=dockSeen) {
        dockSeen=device.docked(); dockPending=announce=dockSeen;
        if(!dockSeen && dockJob) {
            const bool cut=tracking && cache->busy();
            cache->interrupt(); dockJob=false;
            if(cut) { tracking=false; notice={Notice::Tone::Info,"Unterbrochen",now,now,true}; }
        }
    }
    observe(now);
    if(dark || page==Page::Update || page==Page::Talk || page==Page::Off || page==Page::Boot || page==Page::Error) return;
    auto rev=cache->revision();
    if(rev!=mediaRevision) {
        mediaRevision=rev;
        if(page==Page::Wifi || page==Page::Equipment) refresh();
        if(page==Page::Answer && waitingAudio) {
            if(cache->contains(waitingAudio)) { soundError=!device.sound().play(waitingAudio,engine.s.volume); waitingAudio=0; refresh(); }
            else if(!cache->busy()) { waitingAudio=0; soundError=true; refresh(); }
        }
    }
    if(waitingAudio || cache->busy()) return;
    bool depleted=firstSupply && engine.daily() && !cache->contains(engine.daily()) && (!device.clockEstimated() || device.docked());
    firstSupply=false;
    // Re-evaluate long stays when learning changes or after a network failure. Hits cause no connection.
    bool check=dockSeen && (dockPending || (engine.s.events!=syncEvents && now-dockCheck>=60000) || now-dockCheck>=1800000);
    bool choosing=page==Page::Wifi || page==Page::WifiKey || page==Page::Goal || page==Page::Topics;
    if((check || depleted) && !choosing) {
        auto plan=AudioCache::priority(deck,engine); if(!dockSeen && plan.size()>20) plan.resize(20);
        cache->submit(Job::Dock,std::move(plan)); dockJob=true; dockPending=false; dockCheck=now; syncEvents=engine.s.events;
        if(dockSeen && announce) {
            announce=false; tracking=true;
            notice={Notice::Tone::Info,"Abgleich …",now,now,false};
            if(page!=Page::Fading && page!=Page::Sleep) activity(now);
        }
    }
}
void App::error(const char* title,const char* message,uint32_t now) {
    issueTitle=title; issue=message;
    show(Page::Error,now);
}
void App::activity(uint32_t now) {
    idle=now;
    if(dimmed) { dimmed=false; device.brightness(engine.s.light); }
}
bool App::commit(uint32_t now) {
    if(device.temporarySession()) return true;
    const auto from=std::chrono::steady_clock::now();
    const bool saved=profile.save(engine);
    ++saves;
    slowestSave=std::max(slowestSave,uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-from).count()));
    if(saved) return true;
    // Do not display or accept further actions on an uncommitted cursor.
    profile.load(engine);
    error("Nicht gespeichert","Die letzte Änderung fehlt. Dein übriger Lernstand bleibt erhalten. Bitte den Speicher prüfen.",now);
    return false;
}
void App::replan(bool newTopic) {
    // After midnight the next controlled entry builds a fresh round with the new settings anyway.
    if(engine.s.day!=device.today()) return;
    engine.replan(deck,newTopic);
    dockPending=dockSeen;
}
bool App::enterDay(uint32_t now) {
    auto before=engine.s.day;
    if(!engine.begin(deck,device.today())) {
        error("Datum prüfen","Bitte das Datum stellen. Dein Lernstand bleibt erhalten.",now);
        return false;
    }
    if(before!=engine.s.day) return commit(now);
    auto& s=engine.s;
    for(int i=s.pos;i<s.total;i++) {
        if(!deck.find(s.queue[i])) {
            error("Eine Karte fehlt","Bitte die passende Ausgabe installieren. Dein Lernstand bleibt erhalten.",now);
            return false;
        }
    }
    return true;
}
// About a seventh of the chosen brightness, but never too dark to be told from off.
unsigned App::restLight() const { return std::clamp(engine.s.light*3u/20u,6u,15u); }
void App::rest(uint32_t now) {
    shining=fadeFrom=dimmed?engine.s.light/3:engine.s.light;
    dimmed=false;
    show(Page::Fading,now);
}
void App::shine(unsigned percent) {
    if(percent==shining) return;
    device.brightness(shining=percent);
}
void App::switchOff(uint32_t now) {
    device.powerOff();
    // Only reached without a power switch. The display stays black.
    dark=true; shining=0;
    show(Page::Sleep,now);
    device.standby(true);
}
void App::boot(uint32_t now,bool wake) {
    device.standby(false);
    activity(now);
    dark=false;
    if(wake) device.brightness(engine.s.light);
    bootLength=wake?timing::wake:timing::start;
    show(Page::Boot,now);
}
void App::learn(bool practice,uint32_t now) {
    if(!enterDay(now)) return;
    freeMode=practice;
    current=practice?engine.practice(deck):engine.daily();
    show(current?Page::Question:(!practice && engine.s.total?Page::Complete:Page::Empty),now);
}
void App::tick(uint32_t now) {
    supply(now);
    if(page==Page::Update && now-updateChecked>=300) {
        updateChecked=now;
        auto message=device.updateStatus();
        if(message!=updateMessage) {updateMessage=message;activity(now);refresh();}
    }
    if(page==Page::Boot) {
        if(now-since<bootLength) return;
        if(!device.loadCatalog(deck)) return error("Wortschatz fehlt","Dein Lernstand bleibt erhalten. Hilft der Neustart nicht, muss Farfara neu installiert werden.",now);
        if(!device.temporarySession() && !profile.load(engine)) return error("Lernstand prüfen","Der Lernstand ist nicht lesbar und bleibt unverändert. Bitte die Sicherung prüfen.",now);
        device.brightness(engine.s.light);
        learn(false,now);
        return;
    }
    if(page==Page::Fading) {
        // The blossom appears bright and sinks to the light it keeps in standby.
        const uint32_t t=std::min(now-since,timing::fade);
        const int low=restLight();
        shine(low+(fadeFrom-low)*int(timing::fade-t)/int(timing::fade));
        if(t<timing::fade) return;
        show(Page::Sleep,now);
        device.standby(true);
    }
    if(page==Page::Off) {
        // A key still held down would switch the device on again at once.
        if(keyDown || now-since<timing::farewell) return;
        switchOff(now);
        return;
    }
    if(page==Page::Sleep) {
        // External power or a running download keep the device on.
        if(device.docked() || keyDown || (device.media() && device.media()->busy())) onBattery=now;
        else if(now-onBattery>=timing::shutdown) { switchOff(now); return; }
        // The ring of the held key needs full light, a note about the recordings must be readable.
        const unsigned low=restLight();
        shine(hold(now)!=Hold::None?engine.s.light:dark?0:noticeVisible(now)?std::max(engine.s.light/3u,low):low);
        return;
    }
    if(page==Page::Error) return;
    if(page==Page::Talk && device.conversation() && voice!=Voice::Ready) {
        auto next=device.conversation()->state();
        if(next!=voice) { voice=next; voiceSince=now; refresh(); }
        if(voice==Voice::Speaking || voice==Voice::Hearing) activity(now);
    }
    if(page==Page::Talk && (hinting || asking) && now-hintSince>=timing::hint) { hinting=asking=false; refresh(); }
    if(device.sound().playing()) idle=now;
    if(now-idle>=timing::sleep) { rest(now); return; }
    if(now-idle>=timing::dim && !dimmed) { device.brightness(engine.s.light/3); dimmed=true; }
    // A visible answer stays with the previous learning day until the user rates it.
    if((page==Page::Complete || page==Page::Empty) && device.today()!=engine.s.day)
        learn(false,now);
}
void App::tap(Action a,uint32_t now,int arg) {
    if(a==Action::Sound) { act(a,now,arg); return; }
    // Only targets that have just appeared are protected. Repeated tapping on the same page always counts.
    if(guarded && now-exposed<timing::guard) return;
    act(a,now,arg);
}
void App::act(Action a,uint32_t now,int arg) {
    activity(now);
    if(page==Page::Off) return;
    if(a==Action::Off) { device.standby(false); dark=false; device.brightness(engine.s.light); show(Page::Off,now); return; }
    if(page==Page::Fading && a==Action::Power) { boot(now,true); return; }
    if(page==Page::Boot || page==Page::Fading) return;
    if(page==Page::Sleep) {
        if(a==Action::Power) boot(now,true);
        return;
    }
    if(a==Action::Standby) { rest(now); return; }
    if(page==Page::Error) {
        if(a==Action::Retry || a==Action::Power) boot(now,true);
        return;
    }
    auto& s=engine.s;
    auto go=[&](Page p){show(p,now);};
    if(a==Action::Power || a==Action::Menu) {
        if(page==Page::Menu) a=Action::Back;
        else {
            if(page==Page::Question || page==Page::Answer || page==Page::Complete || page==Page::Empty)
                resume=page;
            go(Page::Menu);
            return;
        }
    }
    if(a==Action::Back) {
        if(page==Page::Menu) {
            if(s.day!=device.today()) learn(false,now);
            else if(freeMode && current!=engine.practice(deck)) learn(true,now);
            else if(!freeMode && current!=engine.daily()) learn(false,now); // goal or topic changed the round
            else go(resume);
        } else if(page==Page::Topics || page==Page::Goal || page==Page::Volume || page==Page::Light || page==Page::Equipment) go(Page::Settings);
        else if(page==Page::WifiKey) go(Page::Wifi);
        else if(page==Page::Update || page==Page::Wifi) go(Page::Equipment);
        else if(page==Page::Settings || page==Page::Talk || page==Page::OffAsk) go(Page::Menu);
        return;
    }
    switch(page) {
    case Page::Menu:
        if(a==Action::Daily || a==Action::Free) learn(a==Action::Free,now);
        if(a==Action::Talk) go(Page::Talk);
        if(a==Action::Settings) go(Page::Settings);
        if(a==Action::OffAsk) go(Page::OffAsk);
        break;
    case Page::Talk:
        if(a==Action::Ask) { hinting=asking=true; hintSince=exposed=now; refresh(); }
        if(a==Action::Talk && device.conversation() &&
           (voice==Voice::Ready || voice==Voice::Setup || voice==Voice::WifiError ||
            voice==Voice::ServiceError || voice==Voice::AudioError || voice==Voice::MicDenied || voice==Voice::Finished)) {
            startVoice(now);
        }
        break;
    case Page::Equipment:
        if(a==Action::Update) go(Page::Update);
        if(a==Action::Wifi) { wifiPage=0; go(Page::Wifi); if(device.media()) task(Job::Scan); }
        if(a==Action::Load && device.media()) task(Job::Manual,AudioCache::priority(deck,engine));
        break;
    case Page::Wifi:
        if(!device.media()) break;
        if(a==Action::Scan) { wifiPage=0; task(Job::Scan); }
        if(a==Action::More) { auto n=device.media()->status().networks.size(); wifiPage=(wifiPage+1)%std::max<size_t>(1,(n+2)/3); refresh(); }
        if(a==Action::Network) {
            auto nets=device.media()->status().networks;
            if(arg<0 || unsigned(arg)>=nets.size()) break;
            selectedNetwork=nets[arg];
            if(selectedNetwork.known) task(Job::Connect,{},{selectedNetwork.name,{}});
            else go(Page::WifiKey);
        }
        break;
    case Page::Settings:
        if(a==Action::Equipment) go(Page::Equipment);
        if(a==Action::Topics) go(Page::Topics);
        if(a==Action::Goal) go(Page::Goal);
        if(a==Action::Light) go(Page::Light);
        if(a==Action::Volume) go(Page::Volume);
        break;
    case Page::Topics:
        if(a==Action::Select && arg>=0 && arg<10) {
            bool changed=s.topic!=arg;
            s.topic=arg;
            if(changed) replan(true);
            if(!changed || commit(now)) go(Page::Settings);
        }
        break;
    case Page::Goal: case Page::Light: case Page::Volume:
        if(a==Action::Minus || a==Action::Plus) {
            int dir=a==Action::Plus?1:-1;
            auto& v=page==Page::Goal?s.goal:page==Page::Light?s.light:s.volume;
            int next=page==Page::Goal?std::clamp(v+5*dir,5,50):std::clamp(v+10*dir,page==Page::Light?10:0,100);
            if(next==v) break;
            v=next;
            if(page==Page::Goal) replan(false);
            if(commit(now)) { device.brightness(s.light); refresh(); }
        }
        break;
    case Page::Question:
        if(a==Action::Reveal) go(Page::Answer);
        break;
    case Page::Answer:
        if(a==Action::Sound) {
            bool failed=!device.sound().play(current,s.volume);
            if(failed && s.volume && device.media() && device.media()->listed(current)) {
                device.media()->invalidate(current); waitingAudio=current;
                task(Job::One,AudioCache::priority(deck,engine,current)); failed=false; refresh();
            }
            if(failed!=soundError) { soundError=failed; refresh(); }
        }
        if(a==Action::Known || a==Action::Unknown) {
            device.sound().stop();
            auto rating=a==Action::Known?Rating::Known:Rating::Unknown;
            if(engine.rate(deck,freeMode,current,rating,s.events) && commit(now)) learn(freeMode,now);
        }
        break;
    default: break;
    }
}
App::Hold App::hold(uint32_t now) const {
    const uint32_t t=now-keySince;
    return !keyDown || t<timing::brief || page==Page::Off?Hold::None:t<timing::rest?Hold::Early:Hold::Rest;
}
void PowerButton::update(App& app,bool down,uint32_t now) {
    const bool pressed=down && !held, released=held && !down;
    held=down;
    if(pressed) { consumed=false; app.keyDown=true; app.keySince=now; app.activity(now); }
    if(!pressed && !released && !down) return;
    const uint32_t t=now-app.keySince;
    if(released) app.keyDown=false;
    if(consumed) return;
    if(t>=timing::off) { consumed=true; app.act(Action::Off,now); return; }
    // In standby the ring needs an awake device. Nothing else wakes up yet.
    if(app.page==Page::Sleep && down && t>=timing::brief) app.device.standby(false);
    if(!released) return;
    consumed=true;
    app.activity(now);
    if(t<timing::brief || app.page==Page::Sleep) app.act(Action::Power,now);
    else if(t>=timing::rest) app.act(Action::Standby,now);
    // In between: let go early, nothing happens.
}
}
