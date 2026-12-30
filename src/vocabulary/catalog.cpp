#include "catalog.hpp"
#include <cstring>

namespace far {
bool Catalog::load(const std::string& path) {
    auto f=fopen(path.c_str(),"rb");
    if(!f) return false;
    Bytes data;
    bool valid=readBytes(f,data,1024*1024);
    fclose(f);
    return valid && loadBytes(std::move(data));
}
bool Catalog::loadBytes(Bytes data) {
    if(data.size()<16) return false;
    Reader r{data};
    if(r.get()!=0x31524146) return false;
    auto n=r.get();
    if(!n || n>9999 || r.get()!=data.size()-16 || r.get()!=crc32(data.data()+16,data.size()-16)) return false;
    std::vector<Card> next;
    std::vector<uint16_t> byId(10000);
    next.reserve(n);
    auto field=[&]() -> const char* {
        size_t start=r.pos;
        while(r.pos<data.size() && data[r.pos]) ++r.pos;
        if(start==r.pos || r.pos>=data.size() || r.pos-start>=512) return nullptr;
        ++r.pos;
        return reinterpret_cast<const char*>(data.data()+start);
    };
    for(unsigned i=0;i<n;i++) {
        unsigned id=r.get(2), mask=r.get(2);
        if(!r.ok || id==0 || id>=byId.size() || byId[id] || !mask || mask>=512) return false;
        auto de=field(), en=field();
        if(!de || !en) return false;
        next.push_back({uint16_t(id),uint16_t(mask),de,en});
        byId[id]=i+1;
    }
    if(r.pos!=data.size()) return false;
    raw.swap(data);
    cards.swap(next);
    index.swap(byId);
    return true;
}
}
