#pragma once
#include "vocabulary/catalog.hpp"
#include <array>

namespace far {
constexpr unsigned algorithmVersion=1;
constexpr int intervals[]={1,3,7,16,35,75,150,300};
enum class Rating { Unknown, Known };
struct Review {
    uint16_t id=0, level=0;
    uint32_t due=0, last=0, known=0, unknown=0;
};
struct Session {
    uint32_t day=0, events=0;
    uint16_t goal=10, topic=0, light=100, volume=50;
    uint16_t target=0, pos=0, total=0, previousFree=0;
    std::array<uint16_t,50> queue{};
};
struct Engine {
    Session s;
    std::vector<Review> reviews; // sorted by permanent ID, including retired cards
    const Review* lookup(uint16_t id) const;
    bool begin(const Catalog&,uint32_t today);
    // Fit today's open cards to a changed goal. A new topic also replaces open new cards.
    void replan(const Catalog&,bool newTopic);
    uint16_t daily() const { return s.pos<s.total ? s.queue[s.pos] : 0; }
    uint16_t practice(const Catalog&) const;
    bool rate(const Catalog&,bool practice,uint16_t id,Rating,uint32_t expectedEvents);
private:
    void fill(const Catalog&,unsigned wanted);
};
}
