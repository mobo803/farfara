#pragma once
#include <string>
namespace far {
enum class Voice { Ready, Connecting, Listen, Hearing, Wait, Speaking, Finished,
                   Setup, WifiError, ServiceError, AudioError, MicDenied, MicPermission, Unavailable };
struct Conversation {
    virtual ~Conversation()=default;
    virtual void vocabulary(const std::string&) {}
    virtual void start(unsigned volume)=0;
    virtual void stop()=0;
    virtual Voice state() const=0;
    virtual unsigned level() const=0;            // loudness of the playing answer, 0 to 100
    virtual unsigned input() const { return 0; } // loudness at the open microphone, 0 to 100
};
}
