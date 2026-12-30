#include "engine.hpp"
#include <algorithm>
#include <tuple>

namespace far {
static bool before(const Review& r, uint16_t id) { return r.id<id; }
const Review* Engine::lookup(uint16_t id) const {
    auto it=std::lower_bound(reviews.begin(),reviews.end(),id,before);
    return it!=reviews.end() && it->id==id ? &*it : nullptr;
}
bool Engine::begin(const Catalog& cat,uint32_t today) {
    if(!today || today<s.day || (s.day && today-s.day>366)) return false;
    if(s.day==today) return true;
    s.day=today;
    s.target=s.goal;
    s.total=s.pos=0;
    s.queue.fill(0);
    fill(cat,s.goal);
    return true;
}
void Engine::fill(const Catalog& cat,unsigned wanted) {
    if(s.total>=wanted) return;
    const unsigned room=wanted-s.total;
    const auto taken=s.queue.begin()+s.total;
    // Keep at most the free places as candidates. File order is canonical rank.
    using Key=std::tuple<int,uint32_t,int,unsigned,uint16_t>;
    std::vector<Key> best;
    best.reserve(room+1);
    unsigned rank=0;
    for(const auto& c:cat.cards) {
        ++rank;
        auto r=lookup(c.id);
        if(r && r->due>s.day) continue;
        if(std::find(s.queue.begin(),taken,c.id)!=taken) continue;
        Key k{r?0:(c.matches(s.topic)?1:2),r?r->due:0,r?r->level:0,rank,c.id};
        best.insert(std::lower_bound(best.begin(),best.end(),k),k);
        if(best.size()>room) best.pop_back();
    }
    for(auto& k:best) s.queue[s.total++]=std::get<4>(k);
}
void Engine::replan(const Catalog& cat,bool newTopic) {
    if(!s.day) return;
    auto open=s.queue.begin()+s.pos, end=s.queue.begin()+s.total;
    // Rated cards and due repetitions stay. Open cards without history are interchangeable.
    if(newTopic) end=std::remove_if(open,end,[&](uint16_t id){return !lookup(id);});
    const unsigned wanted=std::max(s.goal,s.pos);
    s.total=std::min<unsigned>(end-s.queue.begin(),wanted);
    std::fill(s.queue.begin()+s.total,s.queue.end(),0);
    fill(cat,wanted);
    // The stored format requires a step of five that covers every card of the round.
    s.target=std::min(50,(std::max(s.goal,s.total)+4)/5*5);
}
uint16_t Engine::practice(const Catalog& cat) const {
    // Topic is strict in free mode. Do not steal pending cards from today's queue.
    using Key=std::tuple<int,int,uint32_t,uint32_t,unsigned>;
    Key best;
    uint16_t choice=0;
    unsigned rank=0;
    for(const auto& c:cat.cards) {
        ++rank;
        if(!c.matches(s.topic)) continue;
        auto end=s.queue.begin()+s.total;
        if(std::find(s.queue.begin()+s.pos,end,c.id)!=end) continue;
        auto r=lookup(c.id);
        int group=!r?1:(r->due<=s.day?0:2);
        Key k{c.id==s.previousFree,group,r?r->due:0,r?r->known+r->unknown:0,rank};
        if(!choice || k<best) { best=k; choice=c.id; }
    }
    return choice;
}
bool Engine::rate(const Catalog& cat,bool freeMode,uint16_t id,Rating rating,uint32_t event) {
    if(!id || event!=s.events || !s.day || (rating!=Rating::Known && rating!=Rating::Unknown)
       || id!=(freeMode?practice(cat):daily()) || !cat.find(id)) return false;
    auto it=std::lower_bound(reviews.begin(),reviews.end(),id,before);
    if(it==reviews.end() || it->id!=id) it=reviews.insert(it,Review{id});
    auto& r=*it;
    r.last=s.day;
    if(rating==Rating::Unknown) {
        ++r.unknown;
        r.level=0;
        r.due=s.day+intervals[0];
    } else {
        ++r.known;
        if(r.due<=s.day) {
            r.level=std::min(unsigned(r.level)+1,unsigned(std::size(intervals)));
            r.due=s.day+intervals[r.level-1];
        }
    }
    if(freeMode) s.previousFree=id;
    else ++s.pos;
    ++s.events;
    return true;
}
}
