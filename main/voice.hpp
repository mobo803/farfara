#pragma once
#include "conversation/transport.hpp"
#include <cstddef>
#include <cstdint>
namespace boardvoice {
far::Conversation& service();
void setupUsb();
bool setClock(const char* stamp);
bool clockKnown(); // the RTC holds a plausible date
// Owned by the session task while it holds the board audio lock.
bool beginAudio();
void endAudio();
bool capture(bool on);
int readMic(int16_t* out, unsigned most);
unsigned micLevel(); // loudness before tone and level control
void reportMic(unsigned sentBytes); // levels since the last call, on the serial port
// Playback runs in its own task behind a reserve. speak() refuses a block without room for it.
bool speak(const int16_t* samples, unsigned count, unsigned volume);
unsigned speechRoom();
void endSpeech();       // the answer is complete
bool speaking();        // sound is really coming out
bool speechPlayed();    // everything was audible, the amplifier is off again
bool speechFailed();
unsigned speechLevel();
void reportSpeech(unsigned longestPauseMs);
void silence();         // at once
}
