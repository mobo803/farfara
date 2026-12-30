#include "voice.hpp"
#include "radio.hpp"
#include "microphone.hpp"
#include <mutex>
#include "voice_config.hpp"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_crt_bundle.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>
#include <cstdlib>
namespace boardvoice {
namespace {
using far::Voice;
constexpr int chunkBytes=1920;
int64_t ms() { return esp_timer_get_time()/1000; }
void delay(unsigned n) { vTaskDelay(std::max<TickType_t>(1,pdMS_TO_TICKS(n))); }
class Session final: public far::Conversation {
    std::atomic<bool> running{false},cancel{false},again{false},wanted{false};
    std::atomic<Voice> status{Voice::Ready};
    std::atomic<unsigned> heard{0};
    std::atomic<unsigned> volume{50};
    bool owned=false, audio=false, mic=false;
    std::string words,nextWords;
    std::mutex wordsLock;
    esp_transport_handle_t tls=nullptr,ws=nullptr;
    void finish() {
        if(audio) { endAudio(); audio=false; mic=false; }
        if(ws) { esp_transport_close(ws); esp_transport_destroy(ws); ws=nullptr; }
        if(tls) { esp_transport_destroy(tls); tls=nullptr; }
        if(owned) { radio().release(); owned=false; }
        heard=0;
    }
    bool socket(const Config& cfg) {
        if(!radio().clock(cancel)) { ESP_LOGE("Farfara","Sprachdienst: keine Uhrzeit"); return false; }
        tls=esp_transport_ssl_init();
        if(!tls) return false;
        esp_transport_ssl_crt_bundle_attach(tls,esp_crt_bundle_attach);
        ws=esp_transport_ws_init(tls);
        if(!ws) return false;
        char bearer[80]; snprintf(bearer,sizeof bearer,"Bearer %s",cfg.token);
        esp_log_level_set("transport_ws",ESP_LOG_WARN);
        esp_transport_ws_config_t options{};
        std::string headers="X-Farfara-Words: "+words+"\r\n"; options.headers=headers.c_str();
        options.ws_path="/talk"; options.auth=bearer; options.propagate_control_frames=true;
        if(esp_transport_ws_set_config(ws,&options)==ESP_OK && esp_transport_connect(ws,cfg.host,443,20000)>=0) return true;
        if(!cancel) ESP_LOGE("Farfara","Sprachdienst: keine Verbindung, HTTP %d, intern frei %u, groesster Block %u",
            esp_transport_ws_get_upgrade_request_status(ws),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
            (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        return false;
    }
    bool writeFrame(int opcode,void* bytes,int n) {
        return !cancel && esp_transport_ws_send_raw(ws,ws_transport_opcodes_t(opcode|WS_TRANSPORT_OPCODES_FIN),
            static_cast<const char*>(bytes),n,1000)==n;
    }
    bool stopMic() {
        if(!mic) return true;
        mic=false; heard=0;
        return capture(false);
    }
    Voice exchange() {
        alignas(int16_t) char frame[chunkBytes+1];
        int64_t last=ms(), started=last, reported=last;
        unsigned sent=0;
        // Playback has its own task. This loop only keeps its reserve filled and never waits for the loudspeaker.
        bool draining=false,answering=false;
        int64_t arrived=0; unsigned pause=0;
        while(!cancel && ms()-started<610000 && ms()-last<65000) {
            if(speechFailed()) return Voice::AudioError;
            if(speaking()) { last=ms(); if(status!=Voice::Speaking) status=Voice::Speaking; }
            if(draining && speechPlayed()) {
                draining=answering=false;
                reportSpeech(pause); pause=0;
                char heard[]="heard"; // The ESP transport masks outbound frames in place.
                if(!writeFrame(WS_TRANSPORT_OPCODES_TEXT,heard,5)) return Voice::ServiceError;
                status=Voice::Wait;
            }
            // A full reserve holds the sender back.
            if(speechRoom()<chunkBytes/2) { delay(20); continue; }
            int ready=esp_transport_poll_read(ws,mic?0:20);
            if(ready<0) return Voice::ServiceError;
            if(ready>0) {
                int n=esp_transport_read(ws,frame,chunkBytes,1000);
                if(cancel || n<0) return Voice::ServiceError;
                int op=esp_transport_ws_get_read_opcode(ws);
                int total=esp_transport_ws_get_read_payload_len(ws);
                if(total<0 || total>chunkBytes) return Voice::ServiceError;
                while(n<total && !cancel) {
                    int part=esp_transport_read(ws,frame+n,total-n,1000);
                    if(part<=0) return Voice::ServiceError;
                    n+=part;
                }
                if(cancel) break;
                frame[n]=0; last=ms();
                if(op==WS_TRANSPORT_OPCODES_CLOSE) return Voice::Finished;
                if(op==WS_TRANSPORT_OPCODES_PING) {
                    if(!writeFrame(WS_TRANSPORT_OPCODES_PONG,frame,n)) return Voice::ServiceError;
                } else if(op==WS_TRANSPORT_OPCODES_BINARY && n && !(n%2)) {
                    if(!stopMic()) return Voice::AudioError;
                    auto samples=reinterpret_cast<const int16_t*>(frame);
                    if(answering) pause=std::max(pause,unsigned(ms()-arrived));
                    answering=true; arrived=ms();
                    if(!speak(samples,n/2,volume)) return Voice::AudioError;
                } else if(op==WS_TRANSPORT_OPCODES_TEXT) {
                    if(!strcmp(frame,"listen")) {
                        if(!capture(true)) return Voice::AudioError;
                        mic=true; status=Voice::Listen; reported=ms(); sent=0;
                    } else if(!strcmp(frame,"voice")) status=Voice::Hearing;
                    else if(!strcmp(frame,"wait")) {
                        if(!stopMic()) return Voice::AudioError;
                        status=Voice::Wait;
                    } else if(!strcmp(frame,"drain")) {
                        draining=true; endSpeech();
                    } else return !strcmp(frame,"finished")?Voice::Finished:Voice::ServiceError;
                }
            }
            if(mic && !cancel) {
                int16_t buf[chunkBytes/2];
                int n=readMic(buf,chunkBytes/2);
                if(n<=0) { esp_rom_printf("Farfara Mikrofon: keine Daten vom Wandler\n"); return Voice::AudioError; }
                heard=std::min(100u,micLevel()/24);
                if(!writeFrame(WS_TRANSPORT_OPCODES_BINARY,buf,n*2)) return Voice::ServiceError;
                sent+=n*2;
                if(ms()-reported>=1000) { reportMic(sent); reported=ms(); sent=0; }
            }
        }
        return Voice::Finished;
    }
    // Takes over a requested session. Only one runs at a time.
    bool claim() {
        do {
            if(running.exchange(true)) return false;
            if(again) {
                {std::lock_guard<std::mutex> l(wordsLock);words=nextWords;}
                status=Voice::Connecting; again=false; cancel=false;
                if(!wanted) cancel=true; // stopped in this very moment
                return true;
            }
            running=false;
        } while(again);
        return false;
    }
    Voice run() {
        Config cfg{};
        if(!loadConfig(cfg)) return Voice::Setup;
        if(!volume) return Voice::AudioError;
        owned=radio().acquire(cancel);
        if(!owned || !radio().connect(cfg,{},cancel)) return Voice::WifiError;
        // Power save delays every acknowledgement and speech would back up. Off until the radio is released.
        if(esp_wifi_set_ps(WIFI_PS_NONE)!=ESP_OK) ESP_LOGE("Farfara","WLAN-Stromsparen bleibt an");
        if(cancel || !socket(cfg)) return Voice::ServiceError;
        if(cancel || !beginAudio()) return Voice::AudioError;
        audio=true;
        return exchange();
    }
public:
    void vocabulary(const std::string& v) override {std::lock_guard<std::mutex> l(wordsLock);nextWords=v;}
    void start(unsigned v) override {
        volume=v;
        // The previous session may still be closing its connection. The new one then follows directly.
        wanted=true; again=true;
        if(!claim()) return;
        if(xTaskCreatePinnedToCore([](void* arg){
            auto& self=*static_cast<Session*>(arg);
            do {
                Voice result=self.run();
                self.finish();
                self.status=self.cancel?Voice::Finished:result;
                self.running=false;
            } while(self.claim());
            vTaskDelete(nullptr);
        },"far-voice",24576,this,5,nullptr,0)!=pdPASS) { status=Voice::ServiceError; running=false; }
    }
    void stop() override { wanted=false; again=false; cancel=true; if(running) silence(); }
    Voice state() const override { return again?Voice::Connecting:status.load(); }
    unsigned level() const override { return speechLevel(); }
    unsigned input() const override { return heard; }
};
}
far::Conversation& service() { static Session s; return s; }
}
