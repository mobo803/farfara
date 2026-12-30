#pragma once
#include <cstdint>
#include <cstdio>
#include "app/calendar.hpp"
#include <cstring>
#include <ctime>

namespace board {
inline int bcd(uint8_t b) {
    return (b&15)>9 || b>0x99 ? -1 : (b>>4)*10+(b&15);
}
// PCF85063 registers 04h..0Ah, including the oscillator-stop flag.
inline far::Calendar decode(const uint8_t *p) {
    return {bcd(p[3]&63),bcd(p[5]&31),(p[0]&128)?0:2000+bcd(p[6]),bcd(p[2]&63),bcd(p[1]&127)};
}
inline far::Calendar calendar(const std::tm& t) {
    return {t.tm_mday,t.tm_mon+1,t.tm_year+1900,t.tm_hour,t.tm_min};
}
// Berlin with its change between winter and summer time.
constexpr const char* timezone="CET-1CEST,M3.5.0,M10.5.0/3";
inline void encode(const far::Calendar &t,uint8_t *out,int second=0) {
    auto pack=[](int v){return uint8_t((v/10)*16+v%10);};
    out[0]=pack(second>59?59:second); out[1]=pack(t.minute); out[2]=pack(t.hour); out[3]=pack(t.day);
    out[4]=t.ordinal()%7; out[5]=pack(t.month); out[6]=pack(t.year-2000);
}

// CO5300 memory access: 80h mirrors rows, 40h mirrors columns, 20h swaps both. The panel sits turned in
// the housing. Mirroring both axes shows the picture upright, a quarter turn left of the vendor default A0h.
// The touch controller reports panel columns and rows, so touchPoint() mirrors both as well.
constexpr uint8_t orientation=0xc0;

// AXP2101 ALDO1 in steps of 100 mV above 500 mV. The microphones of SKU 33970 need 3.3 V.
constexpr uint8_t micVolts=(3300-500)/100;

// AXP2101 power key. A press of half a second switches on. The hardware cut-off moves to 10 s,
// far behind the 4 s after which the software switches off in an orderly way.
constexpr uint8_t pmuConfig=0x10, pmuOffSource=0x22, pmuKeyTimes=0x27;
constexpr uint8_t offSource(uint8_t v) { return uint8_t((v&~1)|2); }       // long press cuts the power, no restart
constexpr uint8_t keyTimes(uint8_t v) { return uint8_t((v&0xf0)|3<<2|1); } // off after 10 s, on after 512 ms

// Hearing is roughly logarithmic. The square gives even steps, 100 % passes samples unchanged.
inline int16_t loudness(int16_t sample,int volume) { return int16_t(int(sample)*volume*volume/10000); }

enum class Sample { Skip, Press, Release };
inline Sample touchPoint(const uint8_t *p,int &x,int &y) {
    if(p[6]!=0xab || (p[5]&0x7f)>1) return Sample::Skip;
    if(!(p[5]&0x7f) || !(p[0]&0xf)) return Sample::Release;
    if((p[0]&0xf)!=6 && (p[0]&0xf)!=7) return Sample::Skip;
    int u=(p[1]<<4)|(p[3]>>4), v=(p[2]<<4)|(p[3]&15);
    if(u>=480 || v>=480) return Sample::Skip;
    x=479-u; y=479-v;
    return Sample::Press;
}

// PCM16 mono. Walk RIFF chunks so metadata is never played as samples.
inline uint32_t samples(FILE *f) {
    uint8_t buf[16];
    auto read=[&](size_t n){return fread(buf,1,n,f)==n;};
    auto le=[&](int i){return uint32_t(buf[i])|(uint32_t(buf[i+1])<<8)|
        (uint32_t(buf[i+2])<<16)|(uint32_t(buf[i+3])<<24);};
    if(!read(12) || memcmp(buf,"RIFF",4) || memcmp(buf+8,"WAVE",4)) return 0;
    bool pcm=false;
    for(int i=0;i<64 && read(8);i++) {
        uint32_t size=le(4);
        if(size>4000000) return 0;
        if(!memcmp(buf,"data",4)) {
            long start=ftell(f);
            if(!pcm || (size&1) || start<0 || fseek(f,0,SEEK_END) ||
               ftell(f)-start<long(size) || fseek(f,start,SEEK_SET)) return 0;
            return size;
        }
        if(!memcmp(buf,"fmt ",4)) {
            if(size<16 || !read(16)) return 0;
            pcm=le(0)==0x10001 && le(4)==22050 && le(12)==0x100002;
            size-=16;
        }
        if(fseek(f,size+(size&1),SEEK_CUR)) return 0;
    }
    return 0;
}
}
