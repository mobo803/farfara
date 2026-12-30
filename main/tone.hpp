#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace board {
// Second-order filters after the well-known audio cookbook by Robert Bristow-Johnson, transposed direct form II.
struct Biquad {
    float b0=1,b1=0,b2=0,a1=0,a2=0, z1=0,z2=0;
    float run(float x) {
        const float y=b0*x+z1;
        z1=b1*x-a1*y+z2; z2=b2*x-a2*y;
        return y;
    }
    void clear() { z1=z2=0; }
    static Biquad highpass(float hz,float rate,float q) {
        const float w=turn(hz,rate),c=std::cos(w),a=std::sin(w)/(2*q);
        return make((1+c)/2,-(1+c),(1+c)/2,1+a,-2*c,1-a);
    }
    static Biquad peak(float hz,float rate,float q,float decibel) {
        const float w=turn(hz,rate),c=std::cos(w),a=std::sin(w)/(2*q),g=std::pow(10.f,decibel/40);
        return make(1+a*g,-2*c,1-a*g,1+a/g,-2*c,1-a/g);
    }
    static Biquad highshelf(float hz,float rate,float decibel) {
        const float w=turn(hz,rate),c=std::cos(w),g=std::pow(10.f,decibel/40),s=std::sin(w)*std::sqrt(g)*1.41421356f;
        return make(g*((g+1)+(g-1)*c+s),-2*g*((g-1)+(g+1)*c),g*((g+1)+(g-1)*c-s),
                    (g+1)-(g-1)*c+s,2*((g-1)-(g+1)*c),(g+1)-(g-1)*c-s);
    }
private:
    static float turn(float hz,float rate) { return 6.28318531f*hz/rate; }
    static Biquad make(float b0,float b1,float b2,float a0,float a1,float a2) {
        Biquad f; f.b0=b0/a0; f.b1=b1/a0; f.b2=b2/a0; f.a1=a1/a0; f.a2=a2/a0; return f;
    }
};
// Makes the voice behind the case clearer: 15 multiplications per sample for the tone, one for the level.
// The values follow a test recording. Compared with ordinary speech
// it had about 8 dB too much around 500 Hz and 20 to 30 dB too little above 1 kHz. This takes back roughly half,
// so that a microphone that is less covered does not turn shrill. No noise suppression, the language service does that.
class Tone {
public:
    static constexpr unsigned rate=24000, block=240;
    static constexpr float target=3000;    // RMS of speech, about -21 dB below full scale
    static constexpr float most=8, least=.5f, begin=4;
    static constexpr float limit=24000;    // no sample passes it, 2.7 dB below full scale
    void restart() {
        for(auto& f:filters) f.clear();
        gain=begin; duck=1; applied=begin; level=target/begin; floor=1000;
    }
    // In place, at most `block` samples.
    void run(float* x,unsigned n) {
        if(!n) return;
        float square=0,peak=0;
        for(unsigned i=0;i<n;i++) {
            float v=x[i];
            for(auto& f:filters) v=f.run(v);
            x[i]=v; square+=v*v; peak=std::max(peak,std::fabs(v));
        }
        const float rms=std::sqrt(square/n);
        // The floor falls at once and rises by 4 dB per second. Only what stands out from it counts as speech,
        // so pauses keep their level instead of being pumped up.
        floor=std::max(1.f,std::min(rms,floor*1.005f));
        if(rms>4*floor && rms>60) {
            level+=(rms-level)*(rms>level?.15f:.02f);
            const float want=std::clamp(target/level,least,most);
            gain=want<gain?std::max(want,gain*.98f):std::min(want,gain*1.004f); // -18 and +3.5 dB per second
        }
        duck=std::min(1.f,duck*1.03f);
        if(peak*gain*duck>limit) duck=limit/(peak*gain);
        const float to=gain*duck;
        for(unsigned i=0;i<n;i++) {
            if(i<ramp) applied+=(to-applied)/float(ramp-i);
            x[i]=std::clamp(x[i]*applied,-limit,limit); // only the first 2 ms of a sudden shout reach it
        }
        applied=to;
    }
    float now() const { return applied; }
private:
    static constexpr unsigned ramp=48; // 2 ms
    Biquad filters[3]{Biquad::highpass(110,rate,.7071f),Biquad::peak(500,rate,.8f,-8),Biquad::highshelf(1000,rate,14)};
    float gain=begin,duck=1,applied=begin,level=target/begin,floor=1000;
};
}
