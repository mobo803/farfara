#include "radio.hpp"
#include "voice.hpp"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_littlefs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstring>
#include <ctime>
namespace boardvoice {
namespace {
SemaphoreHandle_t lock;
esp_netif_t* iface=nullptr;
bool initialized=false,started=false,timesync=false;
std::atomic<bool> timeAnswer{false};
std::string connectedName;
far::Login preferred;
void pause(unsigned n) { vTaskDelay(std::max<TickType_t>(1,pdMS_TO_TICKS(n))); }
bool wifi() {
    if(!iface) {
        if(esp_netif_init()!=ESP_OK) return false;
        auto e=esp_event_loop_create_default();if(e!=ESP_OK && e!=ESP_ERR_INVALID_STATE) return false;
        iface=esp_netif_create_default_wifi_sta();if(!iface)return false;
    }
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();init.nvs_enable=false;
    if(esp_wifi_init(&init)!=ESP_OK) return false;
    initialized=true;
    if(esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK || esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK || esp_wifi_start()!=ESP_OK) return false;
    started=true;return true;
}
class MediaLink final:public far::AudioLink {
    bool owned=false;
    Config cfg{};
    // One TLS connection serves the whole batch. Every new handshake costs seconds.
    esp_http_client_handle_t http=nullptr;
    std::string trouble;
    void hangUp() { if(http) esp_http_client_cleanup(http); http=nullptr; }
    // Status of the opened request, or 0 without a usable answer.
    int request(const std::string& url,const std::string& auth,uint32_t expected) {
        if(!http) {
            esp_http_client_config_t options{};options.url=url.c_str();options.timeout_ms=15000;options.disable_auto_redirect=true;
            options.crt_bundle_attach=esp_crt_bundle_attach;options.keep_alive_enable=true;
            http=esp_http_client_init(&options);if(!http)return 0;
        } else if(esp_http_client_set_url(http,url.c_str())!=ESP_OK)return 0;
        esp_http_client_set_header(http,"Authorization",auth.c_str());
        auto err=esp_http_client_open(http,0);
        if(err!=ESP_OK) {
            ESP_LOGE("Farfara","Audioabruf: %s, intern frei %u, groesster Block %u",esp_err_to_name(err),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            return 0;
        }
        auto length=esp_http_client_fetch_headers(http);
        int status=length<0?0:esp_http_client_get_status_code(http);
        return status==200 && length!=expected?0:status;
    }
public:
    std::vector<far::Network> scan() override {
        std::atomic<bool> stop{false}; owned=radio().acquire(stop); if(!owned)return {};
        loadConfig(cfg); return radio().scan(cfg);
    }
    bool connect(const far::Login& login,const std::atomic<bool>& cancel) override {
        owned=radio().acquire(cancel); if(!owned)return false;
        loadConfig(cfg); return radio().connect(cfg,login,cancel);
    }
    std::string connected() const override {return radio().name();}
    bool configured() const override {return networkKnown() || !preferred.name.empty();}
    std::string problem() const override {return trouble;}
    void disconnect() override {hangUp();if(owned)radio().release();owned=false;memset(&cfg,0,sizeof cfg);}
    uint64_t freeBytes() const override {size_t size=0,used=0;return esp_littlefs_info("audio",&size,&used)==ESP_OK && used<=size?size-used:0;}
    bool fetch(const std::string& object,FILE* out,uint32_t expected,const std::atomic<bool>& cancel) override {
        trouble.clear();
        if(!cfg.host[0] || !cfg.token[0]) {trouble="Am Mac einrichten";return false;}
        if(!radio().clock(cancel)) {trouble="Uhrzeit fehlt";return false;}
        std::string url=std::string("https://")+cfg.host+"/audio/"+object;
        const std::string auth=std::string("Bearer ")+cfg.token;
        const bool reused=http;
        int status=request(url,auth,expected);
        // The server may have closed an idle connection. That deserves one fresh attempt.
        if(!status && reused && !cancel) {hangUp();status=request(url,auth,expected);}
        bool ok=status==200;
        if(!ok)trouble=!status?"Server nicht erreichbar":status==401?"Schlüssel abgelehnt":"Server meldet "+std::to_string(status);
        char buffer[2048]; uint32_t n=0;
        while(ok && !cancel && n<expected) {
            int got=esp_http_client_read(http,buffer,std::min<uint32_t>(sizeof buffer,expected-n));
            ok=got>0 && fwrite(buffer,1,got,out)==size_t(got);
            if(ok)n+=got;
        }
        if(status==200 && !ok)trouble="Verbindung abgebrochen";
        ok=ok && n==expected && !cancel;
        if(!ok)hangUp();
        return ok;
    }
};
}
Radio& radio() { static Radio service;return service; }
bool Radio::acquire(const std::atomic<bool>& cancel) {
    if(!lock)return false;
    for(int i=0;i<130 && !cancel;i++) {if(xSemaphoreTake(lock,pdMS_TO_TICKS(100))==pdTRUE)return true;wanted=true;}
    return false;
}
std::vector<far::Network> Radio::scan(const Config& cfg) {
    std::vector<far::Network> nets;
    if(!wifi())return nets;
    wifi_scan_config_t sc{};sc.scan_time.active.max=120;
    if(esp_wifi_scan_start(&sc,true)!=ESP_OK)return nets;
    wifi_ap_record_t records[16];uint16_t n=16;
    if(esp_wifi_scan_get_ap_records(&n,records)!=ESP_OK)return nets;
    for(unsigned i=0;i<n;i++) {
        std::string name(reinterpret_cast<const char*>(records[i].ssid));
        if(name.empty() || std::any_of(nets.begin(),nets.end(),[&](auto& v){return v.name==name;})) continue;
        nets.push_back({name,name==cfg.ssid[0] || name==cfg.ssid[1] || name==preferred.name});
    }
    return nets;
}
bool Radio::connect(const Config& cfg,const far::Login& requested,const std::atomic<bool>& cancel) {
    auto nets=scan(cfg);if(cancel)return false;
    for(auto& n:nets) {
        if(!requested.name.empty() && n.name!=requested.name)continue;
        const char* pw=nullptr;
        if(!requested.password.empty())pw=requested.password.c_str();
        else if(n.name==preferred.name)pw=preferred.password.c_str();
        else for(int i=0;i<2;i++)if(n.name==cfg.ssid[i])pw=cfg.pass[i];
        if(!pw || strlen(pw)<8 || strlen(pw)>63)continue;
        wifi_config_t profile{};memcpy(profile.sta.ssid,n.name.data(),std::min(n.name.size(),sizeof profile.sta.ssid));
        memcpy(profile.sta.password,pw,strlen(pw));profile.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
        if(esp_wifi_set_config(WIFI_IF_STA,&profile)!=ESP_OK || esp_wifi_connect()!=ESP_OK)continue;
        for(int i=0;i<65 && !cancel;i++) {
            esp_netif_ip_info_t ip{}; wifi_ap_record_t active{};
            if(esp_wifi_sta_get_ap_info(&active)==ESP_OK && n.name==reinterpret_cast<char*>(active.ssid) && esp_netif_get_ip_info(iface,&ip)==ESP_OK && ip.ip.addr) {
                connectedName=n.name;
                askTime();
                if(!requested.password.empty())rememberNetwork(n.name.c_str(),pw);
                if(!requested.name.empty())preferred={n.name,pw};
                return true;
            }
            pause(100);
        }
        esp_wifi_disconnect();if(cancel)break;
    }
    return false;
}
// Every connection also corrects the clock. The board writes the answer into the RTC.
void Radio::askTime() {
    if(timesync)return;
    esp_sntp_config_t conf=ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2,ESP_SNTP_SERVER_LIST("pool.ntp.org","time.cloudflare.com"));
    conf.sync_cb=[](timeval*){timeAnswer=true;};
    if(esp_netif_sntp_init(&conf)==ESP_OK)timesync=true;
}
bool Radio::timeArrived() {return timeAnswer.exchange(false);}
bool Radio::clock(const std::atomic<bool>& cancel) {
    // The RTC usually provides the time already. The network then only corrects it in the background.
    askTime();
    for(int i=0;i<200 && !cancel && time(nullptr)<1704067200;i++)pause(100);
    return !cancel && time(nullptr)>=1704067200;
}
std::string Radio::name() const {return connectedName;}
void Radio::release() {
    if(timesync)esp_netif_sntp_deinit();
    if(started)esp_wifi_stop();
    if(initialized)esp_wifi_deinit();
    timesync=started=initialized=false;connectedName.clear();xSemaphoreGive(lock);
}
far::AudioCache& media() {static MediaLink link;static far::AudioCache cache(link);return cache;}
void startMedia() {
    lock=xSemaphoreCreateMutex();
    // This edition comes without recordings: an index with zero entries.
    media().open(far::Bytes{'F','A','I','1',0,0,0,0,0,0,0,0},"/audio");
    xTaskCreatePinnedToCore([](void*){for(;;){media().work();pause(70);}},"audio-sync",16384,nullptr,3,nullptr,0);
    // Without a valid date the device fetches the time by itself. Anyone else who needs the radio goes first.
    if(!clockKnown())xTaskCreatePinnedToCore([](void*){
        const std::atomic<bool> never{false};
        for(unsigned wait=5000;!clockKnown();wait=std::min(wait*4,1800000u)) {
            pause(wait);
            if(clockKnown() || !networkKnown() || !radio().acquire(never))continue;
            radio().wanted=false;
            Config cfg{};loadConfig(cfg);
            if(radio().connect(cfg,{},radio().wanted))
                for(int i=0;i<150 && !clockKnown() && !radio().wanted;i++)pause(100);
            memset(&cfg,0,sizeof cfg);
            radio().release();
        }
        vTaskDelete(nullptr);
    },"far-clock",8192,nullptr,2,nullptr,0);
}
}
