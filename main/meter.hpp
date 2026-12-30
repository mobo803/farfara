#pragma once
#include <algorithm>
#include <cstdint>

namespace board {
// Cost of drawing since the last report. Times in microseconds.
struct FrameMeter {
    unsigned frames=0, pixels=0, now=0;
    int64_t begun=0, first=0, end=0, busy=0, longest=0, waited=0;
    void start(int64_t t) { begun=t; now=0; }
    void area(unsigned n) { now+=n; }
    void wait(int64_t t) { waited+=t; }
    void stop(int64_t t) {
        if(!now) return; // nothing had changed
        if(!frames) first=begun;
        ++frames; pixels+=now; end=t;
        busy+=t-begun; longest=std::max(longest,t-begun);
    }
    // While something moves this is the real frame rate. Pauses in between lower it.
    unsigned perSecond() const { return frames>1 && end>first?unsigned(frames*int64_t(1000000)/(end-first)):0; }
};
}
