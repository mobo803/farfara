#pragma once
#include "learning/engine.hpp"
#include <atomic>
#include <mutex>

namespace far {
struct Network { std::string name; bool known=false; };
struct Login { std::string name,password; };
struct AudioLink {
    virtual ~AudioLink()=default;
    virtual std::vector<Network> scan()=0;
    virtual bool connect(const Login&,const std::atomic<bool>& cancel)=0;
    virtual std::string connected() const=0;
    virtual void disconnect()=0;
    // A network is stored, so the radio can join it whenever a task needs it.
    virtual bool configured() const { return false; }
    // Short German reason for the last failed fetch, empty if unknown.
    virtual std::string problem() const { return {}; }
    virtual bool fetch(const std::string& object, FILE* out,uint32_t expected,const std::atomic<bool>& cancel)=0;
    virtual uint64_t freeBytes() const=0;
};
enum class Job { Dock, Manual, One, Scan, Connect };
enum class Outcome { None, Complete, Loaded, Offline, Failed, Interrupted };
struct MediaStatus {
    std::string result="Bereit",network="Aus";
    std::vector<Network> networks;
    unsigned done=0,total=0,cached=0,revision=0;
    bool busy=false, loading=false; // loading: the network is there and recordings arrive
    Outcome outcome=Outcome::None;  // of the last task
};
// UI submits immutable plans. One background worker owns transfers and commits.
class AudioCache {
    struct Entry { uint16_t id; uint32_t size,crc; uint8_t hash[12]; bool present=false; };
    struct Request { Job job; std::vector<uint16_t> ids; Login login; };
    AudioLink& link;
    std::vector<Entry> entries;
    std::string root;
    uint32_t capacity,used=0;
    mutable std::mutex guard;
    MediaStatus state;
    Request pending{};
    bool queued=false,working=false,held=false,storageReady=false;
    std::atomic<bool> cancel{false};
    Entry* entry(uint16_t id);
    static std::string object(const Entry&);
    bool install(Entry&,const std::vector<uint16_t>& priority);
    void run(const Request&);
    void message(const std::string&,Outcome=Outcome::None);
    void rest();
public:
    explicit AudioCache(AudioLink& adapter,uint32_t budget=0x660000):link(adapter),capacity(budget){}
    void limitBeforeStart(uint32_t bytes) {capacity=bytes;}
    bool open(const std::string& index,const std::string& directory);
    bool open(const Bytes& index,const std::string& directory);
    std::string file(uint16_t id) const;
    bool contains(uint16_t id) const;
    bool listed(uint16_t id) const;
    void invalidate(uint16_t id);
    MediaStatus status() const;
    unsigned revision() const;
    bool busy() const;
    void submit(Job,std::vector<uint16_t> ids={},Login login={});
    void interrupt();
    // Call only from the platform's single background worker.
    void work();
    static std::vector<uint16_t> priority(const Catalog&,const Engine&,uint16_t first=0);
};
}
