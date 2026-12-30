#pragma once
#include <cstdint>
#include <vector>
#include <cstdio>
#include <string>

namespace far {
using Bytes = std::vector<uint8_t>;
inline uint32_t crc32(const uint8_t* src, size_t n) {
    uint32_t crc=~0u;
    while(n--) {
        crc ^= *src++;
        for(int i=0;i<8;i++) crc=(crc>>1) ^ ((crc&1)?0xedb88320u:0);
    }
    return ~crc;
}
inline void put(Bytes& out, uint32_t value, unsigned n=4) {
    while(n--) { out.push_back(value & 255); value >>= 8; }
}
struct Reader {
    const Bytes& buf;
    size_t pos=0;
    bool ok=true;
    uint32_t get(unsigned n=4) {
        if(pos+n>buf.size()) { ok=false; return 0; }
        uint32_t v=0;
        for(unsigned i=0;i<n;i++) v|=uint32_t(buf[pos++])<<(8*i);
        return v;
    }
};
inline bool readBytes(FILE* f, Bytes& data, long limit) {
    if(fseek(f,0,SEEK_END)) return false;
    auto length=ftell(f);
    if(length<=0 || length>limit || fseek(f,0,SEEK_SET)) return false;
    data.resize(length);
    return fread(data.data(),1,length,f)==size_t(length);
}
}
