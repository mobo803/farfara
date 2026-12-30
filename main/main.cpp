#include "board.hpp"
#include "ota.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>

static uint32_t millisNow() { return uint32_t(esp_timer_get_time()/1000); }
static void run(void*) {
    lv_init();
    lv_tick_set_cb(millisNow);
    auto board=far::initBoard();
    if(!board) {
        ESP_LOGE("Farfara","Keine verifizierte Board-Anbindung. Abbruch.");
        vTaskDelete(nullptr);
        return;
    }
    static far::App app(*board);
    app.boot(millisNow());
    esp_ota_img_states_t state;
    bool trial=esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)==ESP_OK &&
               state==ESP_OTA_IMG_PENDING_VERIFY;
    uint32_t nextReport=0, nextFrames=0, longest=0, saves=0;
    bool parked=false;
    while(true) {
        auto now=millisNow();
        if(boardota::resetting()!=parked) {
            parked=!parked;
            if(parked) {board->sound().stop();app.activity(now);}
            lv_indev_enable(nullptr,!parked);
            boardota::park(parked);
        }
        if(parked) {
            auto message=boardota::status();
            if(message!=app.updateMessage) {app.updateMessage=message;app.refresh();}
            far::ui::frame(app,now);
            lv_timer_handler();
            vTaskDelay(1);
            continue;
        }
        board->poll(app,now);
        const auto worked=millisNow();
        app.tick(now);
        far::ui::frame(app,now);
        lv_timer_handler();
        board->present();
        longest=std::max(longest,millisNow()-worked);
        // Touch, saving and drawing share this loop. Whatever is slow here is what fast tapping feels.
        if(now>=nextFrames) {
            nextFrames=now+5000;
            far::reportFrames();
            if(app.saves!=saves) esp_rom_printf("Farfara Speichern: %u Mal, laengstes %u ms\n",unsigned(app.saves-saves),unsigned(app.slowestSave));
            if(longest>=100) esp_rom_printf("Farfara Ablauf: laengster Durchlauf %u ms\n",unsigned(longest));
            saves=app.saves; app.slowestSave=0; longest=0;
        }
        if(trial && app.page!=far::Page::Boot) {
            if(app.page==far::Page::Error) {
                ESP_LOGE("Farfara","Startprüfung fehlgeschlagen");
                esp_ota_mark_app_invalid_rollback_and_reboot();
            } else if(esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK) {
                ESP_LOGE("Farfara","OTA-Start konnte nicht bestätigt werden");
            }
            trial=false;
        }
        if(now>=nextReport) {
            nextReport=now+(now<60000?3000:30000);
            esp_rom_printf("Farfara 33970: uptime=%lu ms, question=%d, cards=%u, error=%s, reset=%d, internal=%u, lowest=%u, block=%u\n",
                           (unsigned long)now, app.page==far::Page::Question,
                           (unsigned)app.deck.cards.size(), app.issue.c_str(), int(esp_reset_reason()),
                           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
                           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
                           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        }
        // In standby only the key, the battery and the charging station are watched.
        vTaskDelay(app.page==far::Page::Sleep && !app.keyDown?pdMS_TO_TICKS(30):1);
    }
}

extern "C" void app_main() {
    // Checking a certificate chain keeps core 0 busy for seconds. That is no hang.
    const esp_task_wdt_config_t watchdog{20000,1,true};
    if(esp_task_wdt_reconfigure(&watchdog)!=ESP_OK) ESP_LOGW("Farfara","Watchdog unverändert");
    // WLAN, TLS and audio run on core 0, so drawing keeps core 1 for itself.
    if(xTaskCreatePinnedToCore(run,"Farfara",24576,nullptr,4,nullptr,1)!=pdPASS)
        ESP_LOGE("Farfara","UI-Task konnte nicht starten");
}
