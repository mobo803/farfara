#include "cache.hpp"
#include "ima.hpp"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
namespace far {
namespace {
uint32_t allocation(uint32_t n) { return (n+4095u)&~4095u; }
bool verify(FILE* f,uint32_t size,uint32_t expected) {
    if(fseek(f,0,SEEK_END) || ftell(f)!=long(size) || fseek(f,0,SEEK_SET)) return false;
    uint8_t buf[2048]; uint32_t crc=~0u;
    while(size) {
        unsigned n=std::min<unsigned>(sizeof buf,size);
        if(fread(buf,1,n,f)!=n) return false;
        for(unsigned j=0;j<n;j++) { crc^=buf[j]; for(int i=0;i<8;i++) crc=(crc>>1)^((crc&1)?0xedb88320u:0); }
        size-=n;
    }
    Pronunciation wav;
    return ~crc==expected && fseek(f,0,SEEK_SET)==0 && wav.open(f);
}
}
AudioCache::Entry* AudioCache::entry(uint16_t id) {
    auto it=std::lower_bound(entries.begin(),entries.end(),id,[](const Entry& e,uint16_t key){return e.id<key;});
    return it!=entries.end() && it->id==id ? &*it : nullptr;
}
std::string AudioCache::file(uint16_t id) const {
    auto e=const_cast<AudioCache*>(this)->entry(id);
    return e?root+"/"+object(*e):std::string{};
}
std::string AudioCache::object(const Entry& e) {
    char key[40]; snprintf(key,sizeof key,"v%04u-",unsigned(e.id));
    for(unsigned i=0;i<sizeof e.hash;i++) snprintf(key+6+2*i,3,"%02x",e.hash[i]);
    return std::string(key)+".wav";
}
bool AudioCache::open(const std::string& index,const std::string& directory) {
    auto f=fopen(index.c_str(),"rb"); if(!f) return false;
    Bytes raw; bool ok=readBytes(f,raw,250000); fclose(f);
    return ok && open(raw,directory);
}
bool AudioCache::open(const Bytes& raw,const std::string& directory) {
    root=directory;
    Reader rd{raw}; if(rd.get()!=0x31494146) return false;
    unsigned n=rd.get(),crc=rd.get();
    if(n>9999 || raw.size()!=12+n*22 || crc32(raw.data()+12,n*22)!=crc) return false;
    entries.reserve(n);
    for(unsigned i=0;i<n;i++) {
        Entry e{}; e.id=rd.get(2); e.size=rd.get(); e.crc=rd.get();
        if(!e.id || (!entries.empty() && e.id<=entries.back().id) || !e.size || e.size>256*1024) return false;
        for(auto& c:e.hash) c=rd.get(1);
        entries.push_back(e);
    }
    auto d=opendir(root.c_str()); if(!d) return false;
    while(auto p=readdir(d)) {
        unsigned id; char hash[25]{},extra;
        if(strlen(p->d_name)!=34 || sscanf(p->d_name,"v%4u-%24[0-9a-f].wav%c",&id,hash,&extra)!=2 || strlen(hash)!=24) continue;
        auto e=entry(id); struct stat st{};
        if(!e || object(*e)!=p->d_name) {unlink((root+"/"+p->d_name).c_str()); continue;}
        if(stat(file(id).c_str(),&st)==0 && st.st_size==long(e->size)) {
            e->present=true; used+=allocation(e->size); ++state.cached;
        }
    }
    closedir(d); unlink((root+"/.incoming").c_str()); storageReady=true; return true;
}
bool AudioCache::contains(uint16_t id) const { std::lock_guard<std::mutex> l(guard); auto e=const_cast<AudioCache*>(this)->entry(id); return e && e->present; }
bool AudioCache::listed(uint16_t id) const { return const_cast<AudioCache*>(this)->entry(id)!=nullptr; }
void AudioCache::invalidate(uint16_t id) {
    std::lock_guard<std::mutex> l(guard); auto e=entry(id);
    if(e && e->present) {e->present=false; used-=allocation(e->size); --state.cached; ++state.revision;}
}
MediaStatus AudioCache::status() const { std::lock_guard<std::mutex> l(guard); return state; }
bool AudioCache::busy() const { std::lock_guard<std::mutex> l(guard); return state.busy; }
unsigned AudioCache::revision() const { std::lock_guard<std::mutex> l(guard); return state.revision; }
void AudioCache::message(const std::string& msg,Outcome how) { std::lock_guard<std::mutex> l(guard); state.result=msg; state.outcome=how; ++state.revision; }
void AudioCache::submit(Job job,std::vector<uint16_t> ids,Login login) {
    std::lock_guard<std::mutex> l(guard);
    if(job==Job::Dock && (queued||working)) return;
    cancel=working || held; pending={job,std::move(ids),std::move(login)}; queued=true;
    state.busy=true; state.loading=false; state.outcome=Outcome::None; state.done=state.total=0; state.result=job==Job::Scan?"Suche WLAN …":"Wird vorbereitet …"; ++state.revision;
}
void AudioCache::interrupt() { std::lock_guard<std::mutex> l(guard); cancel=true; if(queued) state.outcome=Outcome::Interrupted; queued=false; state.busy=working; ++state.revision; }
// The radio is off between tasks to save the battery. That is not the same as having no WLAN.
void AudioCache::rest() {
    const char* idle=link.configured()?"Bereit":"Aus";
    std::lock_guard<std::mutex> l(guard);
    if(held || working || state.network==idle) return;
    state.network=idle; ++state.revision;
}
void AudioCache::work() {
    Request req;
    bool release=false;
    { std::lock_guard<std::mutex> l(guard);
      if(held && (queued || cancel)) {held=false; release=true;} }
    if(release) link.disconnect();
    rest();
    { std::lock_guard<std::mutex> l(guard); if(!queued || working) return;
      queued=false; working=true; cancel=false; req=std::move(pending); state.done=state.total=0; }
    run(req);
    bool keep=req.job==Job::Connect && !cancel && !link.connected().empty();
    if(!keep) link.disconnect();
    {
    std::lock_guard<std::mutex> l(guard);
    working=false; held=keep; state.busy=queued; state.loading=false; if(cancel&&!queued) { state.result="Laden unterbrochen"; state.outcome=Outcome::Interrupted; }
    ++state.revision;
    }
    rest();
}
void AudioCache::run(const Request& req) {
    if(req.job==Job::Scan) {
        auto nets=link.scan(); std::lock_guard<std::mutex> l(guard);
        state.networks=std::move(nets); state.result=state.networks.empty()?"Kein WLAN gefunden":"Netz auswählen"; ++state.revision; return;
    }
    if(req.job!=Job::Connect && !storageReady) { message("Audiospeicher prüfen",Outcome::Failed); return; }
    std::vector<uint16_t> desired,downloads;
    uint32_t totalBytes=0;
    for(auto id:req.ids) {
        auto e=entry(id); if(!e) continue;
        if(totalBytes+allocation(e->size)>capacity) break;
        desired.push_back(id); totalBytes+=allocation(e->size);
        if(!contains(id) && (req.job!=Job::One || id==req.ids.front()) && (req.job!=Job::Manual || downloads.size()<75)) downloads.push_back(id);
        if(req.job==Job::Dock && desired.size()>=220) break;
    }
    if(downloads.empty() && req.job!=Job::Connect) { message("Vorrat ist vollständig",Outcome::Complete); return; }
    { std::lock_guard<std::mutex> l(guard); state.total=downloads.size(); state.network="Verbinde …"; ++state.revision; }
    if(!link.connect(req.login,cancel)) { message("Kein WLAN erreichbar",Outcome::Offline); return; }
    auto net=link.connected();
    { std::lock_guard<std::mutex> l(guard); state.network=net; state.loading=req.job!=Job::Connect; ++state.revision; }
    if(req.job==Job::Connect) { message("Verbunden: "+net); return; }
    for(auto id:downloads) {
        if(cancel) return;
        if(!install(*entry(id),desired)) return;
        std::lock_guard<std::mutex> l(guard); ++state.done; state.result="Audiodateien laden"; ++state.revision;
    }
    message("Vorrat geladen",Outcome::Loaded);
}
bool AudioCache::install(Entry& e,const std::vector<uint16_t>& priority) {
    auto key=object(e);
    const auto temp=root+"/.incoming";
    if(link.freeBytes()<allocation(e.size)+8192) { message("Speicher voll",Outcome::Failed); return false; }
    auto f=fopen(temp.c_str(),"wb"); if(!f) { message("Speicher nicht bereit",Outcome::Failed); return false; }
    bool ok=link.fetch(key,f,e.size,cancel) && !cancel && fflush(f)==0 && fsync(fileno(f))==0;
    if(fclose(f)!=0) ok=false;
    if(ok) { f=fopen(temp.c_str(),"rb"); ok=f && verify(f,e.size,e.crc); if(f) fclose(f); }
    if(!ok || cancel) { unlink(temp.c_str()); auto why=cancel?std::string{}:link.problem(); message(why.empty()?"Laden unterbrochen":why,Outcome::Failed); return false; }
    // The complete replacement is staged before discarding a lower-priority clip.
    std::lock_guard<std::mutex> l(guard);
    for(auto it=entries.rbegin();used+allocation(e.size)>capacity && it!=entries.rend();++it) {
        if(!it->present || std::find(priority.begin(),priority.end(),it->id)!=priority.end()) continue;
        if(unlink(file(it->id).c_str())==0) { it->present=false; used-=allocation(it->size); --state.cached; }
    }
    if(cancel || used+allocation(e.size)>capacity || rename(temp.c_str(),file(e.id).c_str())) {
        unlink(temp.c_str()); state.result=cancel?"Laden unterbrochen":"Speicher voll"; state.outcome=Outcome::Failed; ++state.revision; return false;
    }
    e.present=true; used+=allocation(e.size); ++state.cached; ++state.revision; return true;
}
std::vector<uint16_t> AudioCache::priority(const Catalog& deck,const Engine& engine,uint16_t first) {
    std::vector<uint16_t> ids; std::vector<bool> seen(deck.index.size());
    auto add=[&](uint16_t id){ if(id && id<seen.size() && !seen[id] && deck.find(id)) { seen[id]=true; ids.push_back(id); } };
    add(first);
    const auto& s=engine.s;
    for(unsigned i=s.pos;i<s.total;i++) add(s.queue[i]);
    std::vector<const Review*> due;
    for(auto& r:engine.reviews) if(r.due<=s.day+7) due.push_back(&r);
    std::stable_sort(due.begin(),due.end(),[](auto a,auto b){return a->due<b->due;});
    for(auto r:due) add(r->id);
    add(engine.practice(deck));
    for(auto& c:deck.cards) if(c.matches(s.topic) && !engine.lookup(c.id)) add(c.id);
    for(auto& c:deck.cards) if(!engine.lookup(c.id)) add(c.id);
    for(auto& c:deck.cards) add(c.id);
    return ids;
}
}
