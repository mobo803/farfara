#pragma once
#include <cstdint>
#include <cstdio>

namespace far {
// Microsoft IMA ADPCM WAV, mono, 22050 Hz. One independently decodable 256-byte block.
class Pronunciation {
    FILE* file=nullptr;
    uint32_t bytes=0, remaining=0;
public:
    static constexpr unsigned blockSamples=505;
    bool open(FILE* input);
    unsigned read(int16_t (&out)[blockSamples]);
};
}
