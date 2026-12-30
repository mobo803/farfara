#pragma once
#include "storage/bytes.hpp"

namespace far {
struct Card {
    uint16_t id, mask;
    const char* de;
    const char* en;
    bool matches(int topic) const { return topic==0 || (mask & (1u<<(topic-1))); }
};
// Text points into the owned, immutable edition buffer.
struct Catalog {
    Bytes raw;
    std::vector<Card> cards;
    std::vector<uint16_t> index;
    Catalog()=default;
    Catalog(const Catalog&)=delete;
    Catalog& operator=(const Catalog&)=delete;
    bool load(const std::string& path);
    bool loadBytes(Bytes data);
    const Card* find(unsigned id) const {
        return id<index.size() && index[id] ? &cards[index[id]-1] : nullptr;
    }
};
}
