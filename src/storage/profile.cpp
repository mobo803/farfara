#include "profile.hpp"
#include <algorithm>
#include <cerrno>
#include <unistd.h>

namespace far {
namespace {
constexpr uint32_t magic=0x39464152;
Bytes encode(const Engine& e,uint32_t seq) {
    Bytes b;
    b.reserve(150+20*e.reviews.size());
    const auto& s=e.s;
    for(uint32_t v:{magic,uint32_t(algorithmVersion),seq,s.day,s.events,uint32_t(e.reviews.size())}) put(b,v);
    for(auto v:{s.goal,s.topic,s.light,s.volume,s.target,s.pos,s.total,s.previousFree}) put(b,v,2);
    for(auto id:s.queue) put(b,id,2);
    for(auto& r:e.reviews) {
        put(b,r.id,2); put(b,r.level,2);
        for(auto v:{r.due,r.last,r.known,r.unknown}) put(b,v);
    }
    put(b,crc32(b.data(),b.size()));
    return b;
}
bool decode(const Bytes& b,Engine& e,uint32_t& seq) {
    if(b.size()<144) return false;
    Reader rd{b};
    if(rd.get()!=magic || rd.get()!=algorithmVersion) return false;
    seq=rd.get();
    auto& s=e.s;
    s.day=rd.get(); s.events=rd.get();
    auto n=rd.get();
    if(!seq || !s.day || n>9999 || b.size()!=144+n*20) return false;
    for(auto field:{&s.goal,&s.topic,&s.light,&s.volume,&s.target,&s.pos,&s.total,&s.previousFree})
        *field=rd.get(2);
    for(auto id:{s.goal,s.target}) if(id<5 || id>50 || id%5) return false;
    if(s.topic>9 || s.total>s.target || s.pos>s.total || s.light<10 || s.light>100 || s.volume>100) return false;
    for(auto& id:s.queue) id=rd.get(2);
    for(unsigned i=0;i<s.total;i++) {
        if(!s.queue[i] || std::find(s.queue.begin(),s.queue.begin()+i,s.queue[i])!=s.queue.begin()+i) return false;
    }
    e.reviews.resize(n);
    unsigned prev=0;
    uint64_t count=0;
    for(auto& r:e.reviews) {
        r.id=rd.get(2); r.level=rd.get(2);
        r.due=rd.get(); r.last=rd.get(); r.known=rd.get(); r.unknown=rd.get();
        if(r.id<=prev || r.id>9999 || r.level>std::size(intervals) || r.last>s.day || !r.last || !r.due) return false;
        prev=r.id;
        count+=uint64_t(r.known)+r.unknown;
    }
    return rd.ok && count==s.events && rd.get()==crc32(b.data(),b.size()-4);
}
}
bool Profile::save(const Engine& e) {
    if(base.empty() || seq==UINT32_MAX) return false;
    auto b=encode(e,seq+1);
    auto dest=base+((seq+1)&1?".1":".0");
    auto tmp=base+".tmp";
    auto f=fopen(tmp.c_str(),"wb");
    if(!f) return false;
    bool ok=fwrite(b.data(),1,b.size(),f)==b.size() && fflush(f)==0 && fsync(fileno(f))==0;
    if(fclose(f)) ok=false;
    if(!ok) return false;
#ifdef ESP_PLATFORM
    // FatFs cannot replace a file by rename. Only remove the inactive slot.
    if(unlink(dest.c_str()) != 0 && errno != ENOENT) return false;
#endif
    if(rename(tmp.c_str(),dest.c_str())) return false;
    ++seq;
    recovered=false;
    return true;
}
bool Profile::erase() {
    if(base.empty()) return false;
    // The temp file goes first. Alone it would look like a damaged profile on the next start.
    for(auto suffix:{".tmp",".0",".1"})
        if(unlink((base+suffix).c_str())!=0 && errno!=ENOENT) return false;
    seq=0;recovered=false;
    return true;
}
bool Profile::load(Engine& e) {
    uint32_t newest=0;
    bool found=false, bad=false;
    Engine best;
    for(auto suffix:{".0",".1"}) {
        auto f=fopen((base+suffix).c_str(),"rb");
        if(!f) { if(errno!=ENOENT) return false; continue; }
        found=true;
        Bytes b;
        Engine candidate;
        uint32_t generation=0;
        bool valid=readBytes(f,b,220000) && decode(b,candidate,generation);
        fclose(f);
        if(!valid) bad=true;
        else if(generation>newest) { best=std::move(candidate); newest=generation; }
    }
    // A temp file is never a commit. If both slots are unreadable, freeze writes.
    if(!newest && (found || seq || access((base+".tmp").c_str(),F_OK)==0)) return false;
    e=std::move(best);
    seq=newest;
    recovered=bad;
    return true;
}
}
