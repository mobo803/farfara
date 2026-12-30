#include "voice_config.hpp"
#include "voice.hpp"
#include "cJSON.h"
#include "nvs_flash.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <cstring>
#include <cctype>
namespace boardvoice {
static bool storage=false;
static std::atomic<bool> known{false};
bool networkKnown() { return known; }
bool loadConfig(Config& cfg) {
    nvs_handle_t n;
    if(!storage || nvs_open("far_voice",NVS_READONLY,&n)!=ESP_OK) return false;
    size_t sz=sizeof cfg;
    auto err=nvs_get_blob(n,"setup1",&cfg,&sz);
    nvs_close(n);
    const bool ok=err==ESP_OK && sz==sizeof cfg;
    if(ok) known=cfg.ssid[0][0] || cfg.ssid[1][0];
    return ok;
}
void rememberNetwork(const char* ssid,const char* password) {
    if(!storage || !*ssid || strlen(ssid)>32 || strlen(password)>63) return;
    Config cfg{};
    loadConfig(cfg);
    int slot=-1;
    for(int i=0;i<2;i++) {
        if(strcmp(cfg.ssid[i],ssid)==0) {slot=i;break;}
        if(!cfg.ssid[i][0] && slot<0) slot=i;
    }
    if(slot<0 || (!strcmp(cfg.ssid[slot],ssid) && !strcmp(cfg.pass[slot],password))) return;
    strcpy(cfg.ssid[slot],ssid);
    strcpy(cfg.pass[slot],password);
    nvs_handle_t n;
    if(nvs_open("far_voice",NVS_READWRITE,&n)!=ESP_OK) return;
    if(nvs_set_blob(n,"setup1",&cfg,sizeof cfg)==ESP_OK && nvs_commit(n)==ESP_OK) known=true;
    nvs_close(n);
}
static bool field(cJSON* obj,const char* key,char* dst,size_t cap) {
    const char* s=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj,key));
    if(!s || strlen(s)>=cap) return false;
    strcpy(dst,s);
    return true;
}
static bool save(const char* line) {
    Config cfg{};
    cJSON* j=cJSON_Parse(line);
    if(!j) return false;
    bool ok=field(j,"host",cfg.host,sizeof cfg.host) && field(j,"token",cfg.token,sizeof cfg.token) &&
        field(j,"ssid",cfg.ssid[0],33) && field(j,"pass",cfg.pass[0],65) &&
        field(j,"ssid2",cfg.ssid[1],33) && field(j,"pass2",cfg.pass[1],65);
    cJSON_Delete(j);
    ok=ok && strchr(cfg.host,'.') && cfg.ssid[0][0] && strlen(cfg.token)==64 &&
       strspn(cfg.token,"0123456789abcdef")==64;
    for(char c:cfg.host) { if(!c) break; if(!isalnum((unsigned char)c) && c!='-' && c!='.') ok=false; }
    for(int i=0;i<2;i++) if(cfg.ssid[i][0] && strlen(cfg.pass[i])<8) ok=false;
    nvs_handle_t n;
    if(!storage || !ok || nvs_open("far_voice",NVS_READWRITE,&n)!=ESP_OK) return false;
    ok=nvs_set_blob(n,"setup1",&cfg,sizeof cfg)==ESP_OK && nvs_commit(n)==ESP_OK;
    nvs_close(n);
    if(ok) known=true;
    return ok;
}
static void usb(void*) {
    char line[1024]; size_t used=0; bool discard=false;
    for(;;) {
        char bytes[128];
        int n=usb_serial_jtag_read_bytes(bytes,sizeof bytes,pdMS_TO_TICKS(250));
        for(int i=0;i<n;i++) {
            char c=bytes[i];
            if(c=='\n') {
                line[used]=0;
                // The time line also starts with "FAR1 ", so it must be matched before the setup line.
                if(!discard && !strncmp(line,"FAR1 TIME ",10)) {
                    const char* reply=setClock(line+10)?"FAR1 CLOCK OK\n":"FAR1 CLOCK ERROR\n";
                    usb_serial_jtag_write_bytes(reply,strlen(reply),pdMS_TO_TICKS(500));
                } else if(!discard && !strncmp(line,"FAR1 ",5)) {
                    const char* reply=save(line+5)?"FAR1 OK\n":"FAR1 ERROR\n";
                    usb_serial_jtag_write_bytes(reply,strlen(reply),pdMS_TO_TICKS(500));
                } else if(!discard && !strcmp(line,"FAR1?")) {
                    usb_serial_jtag_write_bytes("FAR1 READY\n",11,pdMS_TO_TICKS(500));
                }
                memset(line,0,sizeof line); used=0; discard=false;
            } else if(used+1<sizeof line && c!='\0') line[used++]=c;
            else discard=true;
        }
    }
}
void setupUsb() {
    storage=nvs_flash_init()==ESP_OK;
    {
        Config stored{};
        loadConfig(stored);
        memset(&stored,0,sizeof stored);
    }
    usb_serial_jtag_driver_config_t cfg{1024,1024};
    if(usb_serial_jtag_is_driver_installed() || usb_serial_jtag_driver_install(&cfg)==ESP_OK)
        xTaskCreatePinnedToCore(usb,"voice-setup",6144,nullptr,2,nullptr,0);
}
}
