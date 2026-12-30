#pragma once
#include <algorithm>
#include <cstdint>
#include <mutex>

namespace board {
struct PlaybackReport { unsigned samples=0, gaps=0, lowest=0; };
// Sits between the network and the I2S task. Answers arrive in bursts, the loudspeaker needs an even stream.
class Playback {
    std::mutex lock;
    int16_t* store=nullptr;
    unsigned size=0, head=0, count=0, need=first;
    bool running=false, ending=false, fresh=true;
    PlaybackReport seen;
public:
    static constexpr unsigned first=6000, most=24000, ramp=96; // 250 ms, 1 s, 4 ms at 24 kHz
    void attach(int16_t* memory,unsigned samples) { store=memory; size=samples; }
    bool ready() const { return store && size>most; }
    void restart() {
        std::lock_guard<std::mutex> hold(lock);
        head=count=0; need=first; running=ending=false; fresh=true; seen={}; seen.lowest=size;
    }
    unsigned room() { std::lock_guard<std::mutex> hold(lock); return size-count; }
    bool push(const int16_t* in,unsigned n) {
        std::lock_guard<std::mutex> hold(lock);
        if(!ready() || n>size-count) return false;
        for(unsigned i=0;i<n;i++) store[(head+count+i)%size]=in[i];
        count+=n; ending=false;
        return true;
    }
    // The answer is complete. What is left plays without waiting for more.
    void finish() { std::lock_guard<std::mutex> hold(lock); ending=true; }
    bool finished() { std::lock_guard<std::mutex> hold(lock); return ending && !count; }
    bool active() { std::lock_guard<std::mutex> hold(lock); return running; }
    // 0 means silence: nothing to play yet, or a new reserve is building up after a gap.
    unsigned take(int16_t* out,unsigned limit) {
        std::lock_guard<std::mutex> hold(lock);
        if(!running) {
            if(!count || (count<need && !ending)) return 0;
            running=fresh=true;
        }
        const unsigned n=std::min(limit,count);
        for(unsigned i=0;i<n;i++) out[i]=store[(head+i)%size];
        head=(head+n)%size; count-=n; seen.samples+=n;
        const unsigned edge=std::min(ramp,n);
        if(fresh) for(unsigned i=0;i<edge;i++) out[i]=int16_t(int(out[i])*int(i)/int(edge));
        fresh=false;
        if(!ending) seen.lowest=std::min(seen.lowest,count);
        if(!count) {
            running=false;
            if(!ending) {
                // Fade out instead of clicking. A slow network gets a larger reserve for the rest of the session.
                for(unsigned i=0;i<edge;i++) out[n-1-i]=int16_t(int(out[n-1-i])*int(i)/int(edge));
                ++seen.gaps; need=std::min(most,need*2);
            }
        }
        return n;
    }
    PlaybackReport report() {
        std::lock_guard<std::mutex> hold(lock);
        auto out=seen; seen={}; seen.lowest=size;
        return out;
    }
};
}
