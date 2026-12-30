#include "ima.hpp"
#include <algorithm>
#include <cstring>
namespace far {
namespace {
unsigned u16(const uint8_t* p) { return p[0]|unsigned(p[1])<<8; }
uint32_t u32(const uint8_t* p) { return u16(p)|(uint32_t(u16(p+2))<<16); }
constexpr int steps[]={7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
constexpr int adjustments[]={-1,-1,-1,-1,2,4,6,8};
}
bool Pronunciation::open(FILE* input) {
    file=nullptr; bytes=remaining=0;
    uint8_t h[20];
    if(!input || fread(h,1,12,input)!=12 || memcmp(h,"RIFF",4) || memcmp(h+8,"WAVE",4)) return false;
    bool format=false;
    while(fread(h,1,8,input)==8) {
        unsigned n=u32(h+4);
        if(n>2000000) return false;
        if(!memcmp(h,"fmt ",4)) {
            if(n!=20 || fread(h,1,20,input)!=20) return false;
            format=u16(h)==17 && u16(h+2)==1 && u32(h+4)==22050 && u16(h+12)==256 && u16(h+14)==4 && u16(h+18)==blockSamples;
        } else if(!memcmp(h,"fact",4)) {
            if(n!=4 || fread(h,1,4,input)!=4) return false;
            remaining=u32(h);
        } else if(!memcmp(h,"data",4)) {
            if(!format || n%256 || !remaining || remaining>n/256*blockSamples) return false;
            long pos=ftell(input);
            if(pos<0 || fseek(input,0,SEEK_END) || ftell(input)-pos!=long(n) || fseek(input,pos,SEEK_SET)) return false;
            bytes=n; file=input; return true;
        } else if(fseek(input,n+(n&1),SEEK_CUR)) return false;
    }
    return false;
}
unsigned Pronunciation::read(int16_t (&out)[blockSamples]) {
    uint8_t b[256];
    if(!file || !bytes || !remaining || fread(b,1,sizeof b,file)!=sizeof b || b[2]>88) return 0;
    bytes-=sizeof b;
    int sample=int16_t(u16(b)),index=b[2];
    unsigned count=std::min<unsigned>(blockSamples,remaining);
    remaining-=count; out[0]=sample;
    for(unsigned i=1;i<count;i++) {
        unsigned nib=(b[4+(i-1)/2]>>(4*((i-1)%2)))&15;
        int step=steps[index];
        int delta=(step>>3) + ((nib&1)?step>>2:0) + ((nib&2)?step>>1:0) + ((nib&4)?step:0);
        sample=std::clamp(sample+((nib&8)?-delta:delta),-32768,32767);
        index=std::clamp(index+adjustments[nib&7],0,88);
        out[i]=int16_t(sample);
    }
    return count;
}
}
