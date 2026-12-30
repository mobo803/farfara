#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace far {
struct FlashArea {
    virtual ~FlashArea()=default;
    virtual bool erase(uint32_t pos,uint32_t n)=0;
    virtual bool write(uint32_t pos,const uint8_t* data,uint32_t n)=0;
};
// Replaces a whole LittleFS image. Both superblocks stay erased until commit(), so an
// interrupted transfer leaves an unmountable area instead of a directory with broken clips.
class FlashImage {
public:
    static constexpr uint32_t head=2*4096, step=64*1024;
    FlashImage(FlashArea& area,uint32_t bytes):flash(area),size(bytes){}
    bool begin() {pos=0;return size>head && size%4096==0 && flash.erase(0,head);}
    bool add(const uint8_t* data,uint32_t n) {
        if(n>size-pos) return false;
        while(n) {
            // The rest of the first step is erased together with the already blank head.
            if(pos%step==0 && !flash.erase(pos,std::min(step,size-pos))) return false;
            uint32_t part=std::min(n,step-pos%step);
            if(pos<head) {part=std::min(part,head-pos);memcpy(first+pos,data,part);}
            else if(!flash.write(pos,data,part)) return false;
            pos+=part;data+=part;n-=part;
        }
        return true;
    }
    bool commit() {return pos==size && flash.write(0,first,head);}
private:
    FlashArea& flash;
    uint32_t size,pos=0;
    uint8_t first[head];
};
}
