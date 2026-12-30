#pragma once
#include "tone.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

namespace board {
// Register values of esp_codec_dev for the ES7210 at 30 dB. Four 16-bit slots with 64 bit clocks per frame, as in the
// XiaoZhi port and the factory firmware for this board at 24 kHz. Two slots with 32 clocks are the way out without DMA memory.
constexpr unsigned micDecibel=30;
// Register 08h keeps its reset value 10h: slave, single speed. A zero in the upper half is marked as reserved.
inline std::vector<std::pair<uint8_t,uint8_t>> micSetup(bool four) {
    constexpr uint8_t gain=0x10|micDecibel/3;
    std::vector<std::pair<uint8_t,uint8_t>> out{
        {0,0xff},{0,0x41},{1,0x3f},{9,0x30},{0x0a,0x30},{0x23,0x2a},{0x22,0x0a},{0x20,0x0a},{0x21,0x2a},{8,0x10},
        {0x40,0x43},{0x41,0x70},{0x42,0x70},{7,0x20},{2,0xc1},{0x11,0x60},{0x12,uint8_t(four?2:0)},
        {1,uint8_t(four?0x20:0x34)},{6,0},{0x47,8},{0x48,8},{0x49,8},{0x4a,8},
        {0x4b,0},{0x4c,uint8_t(four?0:0xff)},{0x43,gain},{0x44,gain}};
    if(four) { out.push_back({0x45,gain}); out.push_back({0x46,gain}); }
    for(auto r:{std::pair<uint8_t,uint8_t>{0x40,0x43},{0,0x71},{0,0x41}}) out.push_back(r);
    return out;
}
// Two 32-bit words carry the four slots MIC1, MIC3, MIC2, MIC4. The upper halves are the two microphones.
inline void unpackSlots(const int32_t* words,int16_t* stereo,unsigned frames) {
    for(unsigned i=0;i<2*frames;i++) stereo[i]=int16_t(words[i]>>16);
}
// One microphone since the last report.
struct Loudness {
    unsigned peak=0, clipped=0;
    uint64_t sum=0, square=0;
    int64_t offset=0;
    void add(int v) {
        const unsigned a=unsigned(std::abs(v));
        peak=std::max(peak,a); sum+=a; square+=uint64_t(a)*a; offset+=v; clipped+=a>=32700;
    }
    void add(const Loudness& o) { peak=std::max(peak,o.peak); clipped+=o.clipped; sum+=o.sum; square+=o.square; offset+=o.offset; }
    unsigned mean(unsigned frames) const { return frames?unsigned(sum/frames):0; }
    unsigned rms(unsigned frames) const { return frames?unsigned(std::sqrt(double(square)/frames)+.5):0; }
    int dc(unsigned frames) const { return frames?int(offset/int64_t(frames)):0; }
    unsigned overdriven(unsigned frames) const { return frames?unsigned(uint64_t(clipped)*1000/frames):0; } // per thousand
};
struct MicReport {
    Loudness left,right;
    int64_t product=0;
    unsigned frames=0, lost=0, waiting=0;
    bool usesLeft=true, usesRight=true;
    const char* used() const { return usesLeft && usesRight?"beide":usesRight?"rechts":"links"; }
    // How alike both microphones are, -100 to 100. The same voice gives a high value, broken bits give almost none.
    int alike() const {
        const double both=std::sqrt(double(left.square)*double(right.square));
        return both>0?int(100*double(product)/both):0;
    }
};
// Averages both microphones and leaves out one that is as good as dead. The average needs no delay:
// measured below 1.3 kHz the voice reaches both within 10 microseconds.
// Sits between the I2S task and the network. WLAN pauses must not cost speech, so it holds seconds of sound.
class Microphone {
    std::mutex lock;
    int16_t* store=nullptr;
    unsigned size=0, head=0, count=0, skip=0;
    float slow[2]{};
    MicReport seen;
    Tone tone;
    bool shaped=true;
    float share=.5f;     // of the right microphone
    float work[Tone::block];
    float target() const { return seen.usesLeft && seen.usesRight?.5f:seen.usesRight?1.f:0.f; }
    void choose() {
        // Four times quieter is as good as dead, back within half the loudness. The gap keeps it from wavering.
        const auto keep=[&](bool in,int side) { return in?slow[1-side]<=4*slow[side]+16:slow[1-side]<2*slow[side]; };
        const bool left=keep(seen.usesLeft,0),right=keep(seen.usesRight,1);
        if(left || right) { seen.usesLeft=left; seen.usesRight=right; }
    }
public:
    // The converter needs 64 ms to start (registers 09h and 0Ah) and clicks meanwhile. 80 ms at 24 kHz are dropped.
    static constexpr unsigned settle=1920;
    void attach(int16_t* memory,unsigned samples) { store=memory; size=samples; }
    bool ready() const { return store && size; }
    // Untouched sound without tone and level is only for tests.
    void restart(bool withTone=true) {
        std::lock_guard<std::mutex> hold(lock);
        shaped=withTone; tone.restart();
        head=count=0; skip=settle; seen={}; slow[0]=slow[1]=0;
        share=target();
    }
    void push(const int16_t* stereo,unsigned frames) {
        std::lock_guard<std::mutex> hold(lock);
        const unsigned drop=std::min(skip,frames);
        skip-=drop; stereo+=2*drop; frames-=drop;
        if(!frames || !ready()) return;
        Loudness block[2];
        for(unsigned i=0;i<frames;i++) {
            block[0].add(stereo[2*i]); block[1].add(stereo[2*i+1]);
            seen.product+=int64_t(stereo[2*i])*stereo[2*i+1];
        }
        for(int side:{0,1}) {
            (side?seen.right:seen.left).add(block[side]);
            slow[side]+=(float(block[side].mean(frames))-slow[side])/8;
        }
        seen.frames+=frames;
        choose();
        while(frames) {
            const unsigned n=std::min(frames,Tone::block);
            const float step=(target()-share)/float(n); // glides within 10 ms when a side drops out
            for(unsigned i=0;i<n;i++) { share+=step; work[i]=stereo[2*i]*(1-share)+stereo[2*i+1]*share; }
            share=target();
            if(shaped) tone.run(work,n);
            for(unsigned i=0;i<n;i++) {
                if(count==size) { head=(head+1)%size; --count; ++seen.lost; }
                store[(head+count++)%size]=int16_t(std::lrintf(std::clamp(work[i],-32768.f,32767.f)));
            }
            stereo+=2*n; frames-=n;
        }
    }
    unsigned waiting() { std::lock_guard<std::mutex> hold(lock); return count; }
    unsigned pop(int16_t* out,unsigned most) {
        std::lock_guard<std::mutex> hold(lock);
        const unsigned n=std::min(most,count);
        for(unsigned i=0;i<n;i++) out[i]=store[(head+i)%size];
        if(n) { head=(head+n)%size; count-=n; }
        return n;
    }
    MicReport report() {
        std::lock_guard<std::mutex> hold(lock);
        auto out=seen;
        out.waiting=count;
        seen={}; seen.usesLeft=out.usesLeft; seen.usesRight=out.usesRight;
        return out;
    }
    // Recent loudness of the microphones themselves, before tone and level control.
    unsigned level() {
        std::lock_guard<std::mutex> hold(lock);
        return unsigned(std::max(seen.usesLeft?slow[0]:0,seen.usesRight?slow[1]:0));
    }
};
}
