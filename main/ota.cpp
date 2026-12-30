#include "ota.hpp"
#include "ota_public.hpp"
#include "radio.hpp"
#include "board.hpp"
#include "storage/flash_image.hpp"
#include "storage/profile.hpp"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "lwip/sockets.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <mutex>

namespace boardota {
namespace {
#ifndef FAR_OTA_PORT
#define FAR_OTA_PORT 3232
#define FAR_OTA_IDLE 30
#endif
constexpr unsigned port=FAR_OTA_PORT;
// The window is open for two minutes. Once the Mac is connected it only has to keep sending.
constexpr int64_t second=1000000, windowTime=120*second, transferTime=600*second, idleTime=FAR_OTA_IDLE*second;
std::mutex guard;
std::string message;
bool running=false, again=false; // both under guard
std::atomic<bool> closing{false}, reset{false}, uiParked{false};
// Only the update task uses these two.
int64_t deadline;
std::string fault;
bool expired() {return closing || esp_timer_get_time()>=deadline;}
void report(std::string value) {std::lock_guard<std::mutex> l(guard);message=std::move(value);}
void trace(const char* step) {
    esp_rom_printf("Farfara OTA: %s, internal=%u, block=%u\n",step,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
}
// The first cause counts. Later steps only fail because of it.
bool fail(const std::string& why) {
    if(fault.empty()) {
        fault=why;
        ESP_LOGE("Farfara","OTA abgebrochen: %s",why.c_str());
        trace("Abbruch");
    }
    return false;
}
bool fail(const char* what,int code) {
    char text[64];snprintf(text,sizeof text,"%s %s0x%x",what,code<0?"-":"",code<0?-code:code);
    return fail(std::string(text));
}
bool failExpired() {return fail(closing?"Am Gerät beendet":"Zeitfenster abgelaufen");}
bool failSlot(esp_err_t err) {
    if(err==ESP_ERR_NO_MEM)return fail("Zu wenig Speicher");
    if(err==ESP_ERR_OTA_VALIDATE_FAILED)return fail("Image ungültig");
    return fail("Slot-Fehler",err);
}
std::string hex(const unsigned char* data,size_t n) {
    constexpr char digits[]="0123456789abcdef";
    std::string result;
    for(size_t i=0;i<n;++i){result+=digits[data[i]>>4];result+=digits[data[i]&15];}
    return result;
}
bool verify(const std::string& statement,const unsigned char* sig,size_t len) {
    unsigned char hash[32];
    mbedtls_pk_context pk;mbedtls_pk_init(&pk);
    int err=mbedtls_sha256(reinterpret_cast<const unsigned char*>(statement.data()),statement.size(),hash,0);
    if(!err)err=mbedtls_pk_parse_public_key(&pk,reinterpret_cast<const unsigned char*>(otaPublicKey),sizeof otaPublicKey);
    const bool parsed=!err;
    if(!err)err=mbedtls_pk_verify(&pk,MBEDTLS_MD_SHA256,hash,sizeof hash,sig,len);
    mbedtls_pk_free(&pk);
    if(!err)return true;
    // mbedTLS adds a low-level code to a high-level one, both negative.
    const int low=-err&0x7f, high=-err&0xff80;
    if(low==0x10 || low==0x6a || high==0x3f80 || high==0x4d80 || high==0x1180 || high==0x5180)return fail("Zu wenig Speicher");
    if(parsed && (high==0x4e00 || high==0x4c00 || high==0x3900))return fail("Signatur ungültig");
    return fail("Signaturprüfung",err);
}
// Waits in short steps, so the back arrow works at once and a quiet Mac is told apart from a closed one.
bool receive(int fd,void* dst,size_t count) {
    auto out=static_cast<unsigned char*>(dst);
    auto heard=esp_timer_get_time();
    while(count) {
        if(expired())return failExpired();
        int n=recv(fd,out,count,0);
        if(n>0) {out+=n;count-=n;heard=esp_timer_get_time();continue;}
        if(!n)return fail("Mac hat die Verbindung beendet");
        if(errno==EINTR)continue;
        if(errno!=EAGAIN && errno!=EWOULDBLOCK)return fail("Verbindung verloren");
        if(esp_timer_get_time()-heard>=idleTime)return fail("Zeitüberschreitung beim Empfang");
    }
    return true;
}
bool sendLine(int fd,const std::string& line) {return send(fd,line.data(),line.size(),0)==int(line.size());}
bool answer(int fd,const std::string& line) {return sendLine(fd,line) || fail("Senden an den Mac fehlgeschlagen");}
// Switching the radio off right after close() loses the last words, and the Mac waits for nothing.
// Closing with unread data has the same effect. So read on until the Mac has hung up.
void hangUp(int fd,bool ok) {
    if(!ok)sendLine(fd,"ERROR "+fault+"\n");
    shutdown(fd,SHUT_WR);
    unsigned char rest[512];
    const auto end=esp_timer_get_time()+4*second;
    while(esp_timer_get_time()<end) {
        int n=recv(fd,rest,sizeof rest,0);
        if(!n || (n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR))break;
    }
    close(fd);
}
// Nothing is for no change on the device. Damaged needs a restart and another attempt.
enum class Outcome { Nothing, Done, Damaged };
struct Partition final:far::FlashArea {
    const esp_partition_t* part;
    explicit Partition(const esp_partition_t* p):part(p){}
    bool erase(uint32_t pos,uint32_t n) override {vTaskDelay(1);return esp_partition_erase_range(part,pos,n)==ESP_OK;}
    bool write(uint32_t pos,const uint8_t* data,uint32_t n) override {return esp_partition_write(part,pos,data,n)==ESP_OK;}
};
// Reset buffers live on the heap. The task stack already carries the update path.
constexpr unsigned chunk=4096;
struct Workspace {
    unsigned char buf[chunk];
    Partition flash;
    far::FlashImage image;
    explicit Workspace(const esp_partition_t* p):flash(p),image(flash,p->size){}
};
bool matches(const esp_partition_t* part,const unsigned char* digest,unsigned char* buf) {
    unsigned char actual[32];
    mbedtls_sha256_context sha;mbedtls_sha256_init(&sha);
    bool ok=mbedtls_sha256_starts(&sha,0)==0;
    for(uint32_t pos=0;ok && pos<part->size;pos+=chunk) {
        if(pos%(64*1024)==0)vTaskDelay(1);
        ok=esp_partition_read(part,pos,buf,chunk)==ESP_OK && mbedtls_sha256_update(&sha,buf,chunk)==0;
    }
    ok=ok && mbedtls_sha256_finish(&sha,actual)==0 && !memcmp(actual,digest,32);
    mbedtls_sha256_free(&sha);return ok;
}
bool receiveAudio(int fd,const esp_partition_t* part,const unsigned char* digest,Workspace& work) {
    if(!work.image.begin())return fail("Audiospeicher nicht löschbar");
    int last=-1;
    for(uint32_t done=0;done<part->size;done+=chunk) {
        if(!receive(fd,work.buf,chunk))return false;
        if(!work.image.add(work.buf,chunk))return fail("Audiospeicher nicht beschreibbar");
        int percent=100ull*(done+chunk)/part->size;
        if(percent!=last){last=percent;report("Startaudios "+std::to_string(percent)+" %");}
    }
    report("Startaudios prüfen …");
    if(work.image.commit() && matches(part,digest,work.buf))return true;
    esp_partition_erase_range(part,0,far::FlashImage::head);return fail("Startaudios fehlerhaft");
}
// The whole start image replaces the clip storage. Clips from testing disappear and start
// clips that the cache had displaced come back. NVS with WiFi and key is never touched.
Outcome factoryReset(int fd,const esp_partition_t* part,const unsigned char* digest) {
    std::unique_ptr<Workspace> work(new(std::nothrow) Workspace(part));
    if(!work){fail("Zu wenig Speicher");return Outcome::Nothing;}
    reset=true;
    for(int i=0;i<300 && !uiParked;i++)vTaskDelay(pdMS_TO_TICKS(10));
    // From here on the UI can neither save the profile nor close the window.
    if(!uiParked || expired() || !far::detachAudio()) {
        if(expired())failExpired(); else fail("Gerät ist beschäftigt");
        reset=false;return Outcome::Nothing;
    }
    deadline=esp_timer_get_time()+transferTime;
    report("Wird zurückgesetzt …");
    if(!answer(fd,"READY\n") || !receiveAudio(fd,part,digest,*work))return Outcome::Damaged;
    // Last step, so an interrupted transfer keeps the learner profile.
    far::Profile profile{"/learn/profile"};
    if(!profile.erase()){fail("Lernstand nicht löschbar");return Outcome::Damaged;}
    report("Zurückgesetzt. Neustart …");sendLine(fd,"RESET\n");return Outcome::Done;
}
Outcome install(int fd) {
    unsigned char nonce[16];esp_fill_random(nonce,sizeof nonce);
    const auto challenge="FARFARA-33970-OTA1 "+hex(nonce,sizeof nonce)+"\n";
    if(!answer(fd,challenge))return Outcome::Nothing;
    // Network order: image length, SHA-256, one-byte DER signature length, signature.
    uint32_t length;unsigned char digest[32],sigLen,sig[80];
    if(!receive(fd,&length,4)||!receive(fd,digest,32)||!receive(fd,&sigLen,1))return Outcome::Nothing;
    if(!sigLen || sigLen>sizeof sig){fail("Signatur ungültig");return Outcome::Nothing;}
    if(!receive(fd,sig,sigLen))return Outcome::Nothing;
    trace("Anfrage erhalten");
    length=ntohl(length);
    // No app slot can hold an image of this size. The signed statement names the reset as well,
    // so a signature for one command is never valid for the other.
    auto clips=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"audio");
    if(clips && length==clips->size) {
        if(!verify(challenge+"RESET "+std::to_string(length)+" "+hex(digest,32)+"\n",sig,sigLen))return Outcome::Nothing;
        return factoryReset(fd,clips,digest);
    }
    if(!verify(challenge+std::to_string(length)+" "+hex(digest,32)+"\n",sig,sigLen))return Outcome::Nothing;
    auto slot=esp_ota_get_next_update_partition(nullptr);
    if(!slot || slot==esp_ota_get_running_partition()){fail("Slot-Fehler: kein freier Slot");return Outcome::Nothing;}
    if(length<256 || length>slot->size){fail("Image hat die falsche Größe");return Outcome::Nothing;}
    // The Mac has proven its key. From here the transfer time counts, not what is left of the window.
    deadline=esp_timer_get_time()+transferTime;
    report("Übertragung beginnt …");
    esp_ota_handle_t handle;
    auto err=esp_ota_begin(slot,OTA_WITH_SEQUENTIAL_WRITES,&handle);
    if(err!=ESP_OK){failSlot(err);return Outcome::Nothing;}
    trace("Slot bereit");
    mbedtls_sha256_context sha;mbedtls_sha256_init(&sha);
    bool ok=answer(fd,"READY\n") && (mbedtls_sha256_starts(&sha,0)==0 || fail("Prüfsumme nicht berechenbar"));
    unsigned char buf[4096];uint32_t done=0;int last=-1;
    while(ok && done<length) {
        unsigned n=std::min<uint32_t>(sizeof buf,length-done);
        ok=receive(fd,buf,n) && (mbedtls_sha256_update(&sha,buf,n)==0 || fail("Prüfsumme nicht berechenbar"));
        if(ok && (err=esp_ota_write(handle,buf,n))!=ESP_OK)ok=failSlot(err);
        if(ok) {done+=n;int percent=100ull*done/length;if(percent!=last){last=percent;report("Übertragung "+std::to_string(percent)+" %");}}
    }
    unsigned char actual[32];
    ok=ok && ((mbedtls_sha256_finish(&sha,actual)==0 && !memcmp(actual,digest,32)) || fail("Prüfsumme falsch"));
    mbedtls_sha256_free(&sha);
    if(ok && expired())ok=failExpired();
    if(!ok){esp_ota_abort(handle);return Outcome::Nothing;}
    report("Wird geprüft …");
    if((err=esp_ota_end(handle))!=ESP_OK){failSlot(err);return Outcome::Nothing;}
    if(expired()){failExpired();return Outcome::Nothing;}
    if((err=esp_ota_set_boot_partition(slot))!=ESP_OK){failSlot(err);return Outcome::Nothing;}
    trace("Installiert");
    report("Installiert. Neustart …");sendLine(fd,"INSTALLED\n");return Outcome::Done;
}
void serve() {
    auto iface=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");esp_netif_ip_info_t ip{};
    if(!iface || esp_netif_get_ip_info(iface,&ip)!=ESP_OK){report("Keine WLAN-Adresse");return;}
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(port);addr.sin_addr.s_addr=ip.ip.addr;
    int fd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(fd<0){report("Update-Port fehlt");return;}
    int reuse=1;setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof reuse);
    auto outcome=Outcome::Nothing;
    if(bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr)==0 && listen(fd,1)==0) {
        char address[16];inet_ntop(AF_INET,&addr.sin_addr,address,sizeof address);
        report(std::string("Bereit: ")+address);
        trace("Bereit");
        bool served=false;
        while(!expired()) {
            fd_set rd;FD_ZERO(&rd);FD_SET(fd,&rd);timeval wait{0,250000};
            int ready=select(fd+1,&rd,nullptr,nullptr,&wait);
            if(ready<0){fail("Netzwerkfehler");break;}
            if(!ready)continue;
            int peer=accept(fd,nullptr,nullptr);if(peer<0)continue;
            served=true;
            trace("Mac verbunden");report("Mac verbunden …");
            // A connection in the last second still gets enough time to sign.
            deadline=std::max(deadline,esp_timer_get_time()+idleTime);
            timeval poll{1,0}, patience{15,0};
            setsockopt(peer,SOL_SOCKET,SO_RCVTIMEO,&poll,sizeof poll);
            setsockopt(peer,SOL_SOCKET,SO_SNDTIMEO,&patience,sizeof patience);
            outcome=install(peer);hangUp(peer,outcome==Outcome::Done);break;
        }
        if(!served)failExpired();
        if(outcome==Outcome::Nothing)report(fault+".\nErneut öffnen.");
        if(outcome==Outcome::Damaged)report(fault+".\nNeustart …");
    } else report("Update-Port belegt");
    close(fd);
    if(outcome==Outcome::Done || outcome==Outcome::Damaged){vTaskDelay(pdMS_TO_TICKS(outcome==Outcome::Done?350:4000));esp_restart();}
}
void session() {
    fault.clear();
    deadline=esp_timer_get_time()+windowTime;
    report("WLAN verbinden …");
    boardvoice::Config cfg{};
    if(!boardvoice::loadConfig(cfg)){report("Zuerst WLAN einrichten");return;}
    if(!boardvoice::radio().acquire(closing)){report("WLAN beschäftigt");return;}
    if(boardvoice::radio().connect(cfg,{},closing) && !expired()) {
        // Power save delays every packet to the next beacon. release() ends this setting with the driver.
        if(esp_wifi_set_ps(WIFI_PS_NONE)!=ESP_OK)ESP_LOGW("Farfara","WLAN-Stromsparen bleibt an");
        serve();
    } else report("Kein bekanntes WLAN");
    boardvoice::radio().release();
}
void task(void*) {
    for(;;) {
        session();
        std::lock_guard<std::mutex> l(guard);
        if(!again){running=false;break;}
        again=false;closing=false;
    }
    vTaskDelete(nullptr);
}
}
std::string status(){std::lock_guard<std::mutex> l(guard);return message;}
bool resetting(){return reset;}
void park(bool parked){uiParked=parked;}
void window(bool open) {
    std::lock_guard<std::mutex> l(guard);
    if(!open){closing=true;again=false;return;}
    if(running) {
        // Reopened while the closed window is still winding down. The task then starts over.
        if(closing){again=true;message="WLAN verbinden …";}
        return;
    }
    running=true;closing=false;message="WLAN verbinden …";
    if(xTaskCreate(task,"lan-update",16384,nullptr,3,nullptr)!=pdPASS){message="Zu wenig Speicher";running=false;}
}
}
