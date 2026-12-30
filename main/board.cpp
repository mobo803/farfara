#include "ota.hpp"
#include "board.hpp"
#include "voice.hpp"
#include "voice_config.hpp"
#include "radio.hpp"
#include "audio/ima.hpp"
#include "esp_littlefs.h"
#include "esp_partition.h"
#include "version.hpp"
#include <atomic>
#include "driver/gpio.h"
#include "lvgl.h"
#include "pins.hpp"
#include "memory.hpp"
#include "protocol.hpp"
#include "panel.hpp"
#include "microphone.hpp"
#include "playback.hpp"
#include "meter.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "soc/rtc.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <sys/stat.h>
#include <sys/time.h>
#include <ctime>
#include <cerrno>
#include <cstring>
#include <algorithm>
#include <memory>
#include <mutex>

namespace {
far::App *activeApp = nullptr;
spi_device_handle_t panel;
i2c_master_bus_handle_t bus;
i2c_master_dev_handle_t touch, rtc, pmu, dac;
i2s_chan_handle_t tx,rx;
i2c_master_dev_handle_t adc;
SemaphoreHandle_t audioLock;
std::atomic<bool> rxEnabled{false};
std::atomic<bool> wideSlots{false};
std::atomic<unsigned> micFrames{0};       // since the first block of this recording
std::atomic<int64_t> micSince{0};
volatile unsigned micOverruns=0;          // DMA blocks nobody fetched in time
bool IRAM_ATTR micOverrun(i2s_chan_handle_t,i2s_event_data_t*,void*) { micOverruns=micOverruns+1; return false; }
board::Microphone microphone;
board::Playback speech;
// The session opens the gate, far-out answers with outputIdle once it no longer touches I2S.
std::atomic<bool> outputOpen{false},outputIdle{true},outputFailed{false};
std::atomic<unsigned> outputLevel{0},outputVolume{50};
constexpr int dmaBlocks=6,dmaFrames=240; // 60 ms at 24 kHz, 65 ms at 22.05 kHz
bool voiceAudioReady=false;
std::atomic<bool> streaming{false};
std::atomic<int> gainPercent{50};
std::atomic<bool> ampOn{false};
spi_transaction_t pixelJob;
bool pixelsOnTheWay=false;
board::FrameMeter meter;
bool legacyTouch;

void delayMs(unsigned n) { vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(n))); }
void reset(gpio_num_t pin) {
    ESP_ERROR_CHECK(gpio_set_direction(pin,GPIO_MODE_OUTPUT));
    gpio_set_level(pin,0); delayMs(20);
    gpio_set_level(pin,1); delayMs(150);
}

// Only the UI task talks to the panel. Pixels travel by DMA while LVGL draws the next strip.
void settle() {
    if(!pixelsOnTheWay) return;
    spi_transaction_t* done=nullptr;
    const auto from=esp_timer_get_time();
    spi_device_get_trans_result(panel,&done,portMAX_DELAY);
    meter.wait(esp_timer_get_time()-from);
    pixelsOnTheWay=false;
}
// CO5300 uses an 8-bit opcode followed by 00, register, 00. Parameters fit into the transaction itself.
void send(uint8_t reg,const uint8_t *data=nullptr,size_t bytes=0) {
    settle();
    spi_transaction_t t{};
    t.cmd=0x02;
    t.addr=uint32_t(reg)<<8;
    t.length=bytes*8;
    if(bytes) { t.flags=SPI_TRANS_USE_TXDATA; std::copy(data,data+std::min(bytes,sizeof t.tx_data),t.tx_data); }
    auto err=spi_device_polling_transmit(panel,&t);
    if(err!=ESP_OK) ESP_LOGE("Farfara","Displaybefehl %02x: %s",reg,esp_err_to_name(err));
}
void sendPixels(const void* data,size_t bytes) {
    pixelJob={};
    pixelJob.cmd=0x32;
    pixelJob.addr=0x2c<<8;
    pixelJob.flags=SPI_TRANS_MODE_QIO;
    pixelJob.length=bytes*8;
    pixelJob.tx_buffer=data;
    pixelsOnTheWay=spi_device_queue_trans(panel,&pixelJob,portMAX_DELAY)==ESP_OK;
}
void setReg(uint8_t reg,uint8_t v) { send(reg,&v,1); }
void window(uint8_t reg,int start,int end) {
    uint8_t bounds[]={uint8_t(start>>8),uint8_t(start),uint8_t(end>>8),uint8_t(end)};
    send(reg,bounds,4);
}
// The first frame switches the panel on. Until then a brightness is only noted.
uint8_t panelLight=0x80;
bool panelLit=false, framePainted=false;
struct PanelBus {
    void* strip=nullptr;
    size_t bytes=0;
    void set(uint8_t reg,uint8_t v) { setReg(reg,v); }
    void command(uint8_t reg) { send(reg); }
    void wait(unsigned ms) { delayMs(ms); }
    void black() {
        memset(strip,0,bytes);
        for(int y=0;y<480;y+=24) { window(0x2a,0,479); window(0x2b,y,y+23); sendPixels(strip,bytes); }
        settle();
    }
};
void lightTo(uint8_t level) { panelLight=level; if(panelLit) setReg(0x51,level); }
void displayInit() {
    // Two strips of 24 lines in internal RAM, one being drawn while the other is sent.
    constexpr size_t bytes=480*24*2;
    void* strips[2];
    for(auto& strip:strips) {
        strip=heap_caps_aligned_alloc(4,bytes,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
        ESP_ERROR_CHECK(strip?ESP_OK:ESP_ERR_NO_MEM);
    }
    spi_bus_config_t b{};
    b.sclk_io_num=pins::LCD_CLK;
    b.data0_io_num=pins::LCD_D0; b.data1_io_num=pins::LCD_D1;
    b.data2_io_num=pins::LCD_D2; b.data3_io_num=pins::LCD_D3;
    b.data4_io_num=b.data5_io_num=b.data6_io_num=b.data7_io_num=-1;
    b.max_transfer_sz=bytes;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST,&b,SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dev{};
    dev.command_bits=8; dev.address_bits=24; dev.clock_speed_hz=40000000;
    dev.spics_io_num=pins::LCD_CS; dev.queue_size=1;
    dev.flags=SPI_DEVICE_HALFDUPLEX;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST,&dev,&panel));
    reset(pins::LCD_RESET);
    PanelBus panelBus{strips[0],bytes};
    board::startPanel(panelBus);
    auto d=lv_display_create(480,480);
    lv_display_set_buffers(d,strips[0],strips[1],bytes,LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_add_event_cb(d,[](lv_event_t *e){
        auto a=static_cast<lv_area_t*>(lv_event_get_param(e));
        a->x1&=~1; a->x2|=1; a->y1&=~1; a->y2|=1;
    },LV_EVENT_INVALIDATE_AREA,nullptr);
    lv_display_set_flush_cb(d,[](lv_display_t*,const lv_area_t *a,uint8_t *p){
        window(0x2a,a->x1,a->x2); window(0x2b,a->y1,a->y2);
        auto n=lv_area_get_size(a);
        meter.area(n);
        lv_draw_sw_rgb565_swap(p,n);
        sendPixels(p,n*2);
        framePainted=true;
    });
    lv_display_add_event_cb(d,[](lv_event_t*){ meter.start(esp_timer_get_time()); },LV_EVENT_REFR_START,nullptr);
    lv_display_add_event_cb(d,[](lv_event_t*){
        meter.stop(esp_timer_get_time());
        if(panelLit || !framePainted) return;
        PanelBus out;
        board::lightPanel(out,panelLight); // send() waits for the last strip first
        panelLit=true;
    },LV_EVENT_REFR_READY,nullptr);
    // LVGL asks before it reuses a strip or sends the next one. Waiting leaves the processor to other tasks.
    lv_display_set_flush_wait_cb(d,[](lv_display_t*){ settle(); });
}

i2c_master_dev_handle_t device(uint8_t address) {
    i2c_device_config_t cfg{};
    cfg.device_address=address;
    cfg.scl_speed_hz=400000;
    i2c_master_dev_handle_t handle;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus,&cfg,&handle));
    return handle;
}
bool writePair(i2c_master_dev_handle_t dev,uint8_t a,uint8_t b) {
    uint8_t data[]={a,b};
    return i2c_master_transmit(dev,data,2,40)==ESP_OK;
}
bool readReg(i2c_master_dev_handle_t dev,uint8_t reg,uint8_t *out,size_t bytes=1) {
    return i2c_master_transmit_receive(dev,&reg,1,out,bytes,40)==ESP_OK;
}
// Day of the running RTC, or 0. A date before this build was never set correctly.
uint32_t today() {
    uint8_t data[7],ctl;
    if(!readReg(rtc,0,&ctl) || (ctl&0x20) || !readReg(rtc,4,data,7)) return 0;
    auto day=board::decode(data).ordinal();
    return day<buildDay?0:day;
}
bool writeClock(const far::Calendar& date,int second) {
    uint8_t bytes[8]={4};board::encode(date,bytes+1,second);
    uint8_t ctrl=0;
    if(!readReg(rtc,0,&ctrl)) return false;
    ctrl&=~0x22; // running, 24 hours
    if(!writePair(rtc,0,ctrl|0x20)) return false;
    bool ok=i2c_master_transmit(rtc,bytes,8,50)==ESP_OK;
    return writePair(rtc,0,ctrl) && ok && today()==date.ordinal();
}
int battery() {
    uint8_t status,pct;
    if(!readReg(pmu,0,&status) || !(status&8) || !readReg(pmu,0xa4,&pct) || pct>100) return -1;
    return pct;
}
// Key and power rules of the AXP2101, see protocol.hpp. Bits this firmware does not own stay as they are.
bool powerRules() {
    uint8_t off=0,key=0;
    return readReg(pmu,board::pmuOffSource,&off) && readReg(pmu,board::pmuKeyTimes,&key) &&
           writePair(pmu,board::pmuOffSource,board::offSource(off)) && writePair(pmu,board::pmuKeyTimes,board::keyTimes(key));
}
// ALDO1 of the AXP2101 supplies the microphones, 3.3 V as in the XiaoZhi port for this very board.
// The register keeps its last value while the battery is connected, so it is set explicitly.
bool powerMicrophones() {
    uint8_t volts=0,rails=0;
    if(!readReg(pmu,0x92,&volts) || !readReg(pmu,0x90,&rails)) return false;
    if((volts&0x1f)==board::micVolts && (rails&1)) return true;
    esp_rom_printf("Farfara Mikrofon: ALDO1 war %s, %u mV\n",rails&1?"an":"aus",500+100*(volts&0x1f));
    bool ok=writePair(pmu,0x92,uint8_t((volts&0xe0)|board::micVolts)) && writePair(pmu,0x90,rails|1);
    delayMs(20);
    return ok;
}
void touchRead(lv_indev_t*,lv_indev_data_t *out) {
    static lv_point_t last{};
    static bool down=false;
    uint8_t addr[]={0xd0,0}, data[27];
    if(i2c_master_transmit_receive(touch,addr,2,data,sizeof data,40)==ESP_OK) {
        uint8_t ack[]={0xd0,0,0xab};
        if(!legacyTouch) i2c_master_transmit(touch,ack,3,40);
        int x,y;
        auto event=board::touchPoint(data,x,y);
        if(event==board::Sample::Press) {
            last={x,y}; down=true; if (activeApp) activeApp->activity(lv_tick_get());
        } else if(event==board::Sample::Release) down=false;
    }
    out->point=last;
    out->state=down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}
void inputInit() {
    i2c_master_bus_config_t cfg{};
    cfg.i2c_port=I2C_NUM_0;
    cfg.clk_source=I2C_CLK_SRC_DEFAULT;
    cfg.sda_io_num=pins::SDA; cfg.scl_io_num=pins::SCL;
    cfg.glitch_ignore_cnt=7; cfg.flags.enable_internal_pullup=true;
    ESP_ERROR_CHECK(i2c_new_master_bus(&cfg,&bus));
    touch=device(0x5a); rtc=device(0x51); pmu=device(0x34); dac=device(0x18);
    adc=device(0x40);
    // AXP2101 IRQ bank 1: bit 1 falling PWR edge, bit 0 rising edge.
    uint8_t enabled;
    if (readReg(pmu, 0x41, &enabled)) {
        writePair(pmu, 0x49, 3);
        writePair(pmu, 0x41, enabled | 3);
    }
    uint8_t cause[2]={};
    if(readReg(pmu,0x20,cause,2)) esp_rom_printf("Farfara Strom: Einschaltgrund %02x, letzter Ausschaltgrund %02x\n",cause[0],cause[1]);
    if(!powerRules()) esp_rom_printf("Farfara Strom: Tastenzeiten nicht gesetzt\n");
    if(!powerMicrophones()) esp_rom_printf("Farfara Mikrofon: ALDO1 nicht erreichbar\n");
    gpio_set_direction(pins::TOUCH_IRQ,GPIO_MODE_INPUT);
    reset(pins::TOUCH_RESET);
    if(!writePair(touch,0xd1,1)) ESP_LOGE("Farfara","CST9220 nicht erreichbar");
    delayMs(30);
    uint8_t addr[]={0xd2,4}, id[4]={};
    if(i2c_master_transmit_receive(touch,addr,2,id,4,40)==ESP_OK) {
        legacyTouch=(id[0]==0x2f && id[1]==0x54);
        if(legacyTouch) writePair(touch,0xd1,9);
    }
    auto input=lv_indev_create();
    lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input,touchRead);
}
bool mountFlash(const char* label,const char* path) {
    esp_vfs_littlefs_conf_t cfg{}; cfg.partition_label=label;cfg.base_path=path;
    cfg.format_if_mount_failed=false;
    if(esp_vfs_littlefs_register(&cfg)==ESP_OK) return true;
    // A new board has no file system here yet. Create it, but never erase one that merely fails to mount.
    auto part=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,label);
    if(!part) return false;
    for(size_t block:{0,4096}) {
        char magic[8];
        if(esp_partition_read(part,block+8,magic,sizeof magic)!=ESP_OK || !memcmp(magic,"littlefs",8)) return false;
    }
    return esp_littlefs_format(label)==ESP_OK && esp_vfs_littlefs_register(&cfg)==ESP_OK;
}
// The amplifier needs time to start. Silence runs until it plays, so the first sound stays complete.
bool amplify(unsigned rate) {
    static const int16_t quiet[2*256]={};
    if(ampOn.exchange(true)) return true;
    gpio_set_level(pins::AMP,1);
    for(int left=int(rate*80/1000);left>0;left-=256) {
        size_t sent=0;
        if(i2s_channel_write(tx,quiet,sizeof quiet,&sent,120)!=ESP_OK) return false;
    }
    return true;
}
void mute() { ampOn=false; gpio_set_level(pins::AMP,0); }
// One worker owns the WAV stream and
// receives only the most recent request, with zero meaning stop.
QueueHandle_t requests;
void player(void*) {
    int id=0;
    for(;;) {
        if(!id) { xQueueReceive(requests,&id,portMAX_DELAY); continue; }
        if(xSemaphoreTake(audioLock,0)!=pdTRUE) { id=0; continue; }
        const auto path=boardvoice::media().file(id);
        id=0;
        FILE *f=fopen(path.c_str(),"rb");
        if(!f) { mute(); xSemaphoreGive(audioLock); continue; }
        far::Pronunciation wav; bool ready=wav.open(f);
        streaming=ready;
        ready=ready && amplify(22050);
        while(ready && !xQueueReceive(requests,&id,0)) {
            static int16_t mono[far::Pronunciation::blockSamples],stereo[2*far::Pronunciation::blockSamples];
            unsigned n=wav.read(mono);if(!n)break;
            int volume=gainPercent.load();
            for(unsigned i=0;i<n;i++) stereo[2*i]=stereo[2*i+1]=board::loudness(mono[i],volume);
            size_t sent=0;
            if(i2s_channel_write(tx,stereo,n*4,&sent,120)!=ESP_OK || sent!=n*4)break;
        }
        fclose(f);
        if(!id) xQueueReceive(requests,&id,pdMS_TO_TICKS(80));
        if(!id) mute(); // the next clip follows without a new start
        streaming.store(false);
        xSemaphoreGive(audioLock);
    }
}
bool play(int id) {
    if(id) {
        auto f=fopen(boardvoice::media().file(id).c_str(),"rb");
        if(!f) return false;
        far::Pronunciation wav; bool valid=wav.open(f);
        fclose(f);
        if(!valid) return false;
    }
    return xQueueOverwrite(requests,&id)==pdPASS;
}
// Empties the short DMA queue at once, whatever the network is doing.
void recorder(void*) {
    static int32_t raw[2*240];
    static int16_t stereo[2*240];
    for(;;) {
        size_t bytes=0;
        const bool wide=wideSlots;
        if(!rxEnabled || i2s_channel_read(rx,raw,wide?sizeof raw:sizeof stereo,&bytes,100)!=ESP_OK) { delayMs(15); continue; }
        const unsigned frames=bytes/(wide?8:4);
        if(wide) board::unpackSlots(raw,stereo,frames);
        else memcpy(stereo,raw,bytes);
        if(!rxEnabled) continue;
        if(!micSince) micSince=esp_timer_get_time();
        else micFrames+=frames;
        microphone.push(stereo,frames);
    }
}
// Feeds the loudspeaker independently of network and drawing.
void loudspeaker(void*) {
    static int16_t mono[480],stereo[2*480];
    for(;;) {
        if(!outputOpen) { outputLevel=0; outputIdle=true; delayMs(10); continue; }
        outputIdle=false;
        if(!outputOpen) continue;
        const unsigned n=speech.take(mono,480);
        if(!n) { outputLevel=0; delayMs(5); continue; } // DMA plays silence by itself
        unsigned sum=0;
        const int volume=int(outputVolume.load());
        for(unsigned i=0;i<n;i++) {
            sum+=unsigned(std::abs(int(mono[i])));
            stereo[2*i]=stereo[2*i+1]=board::loudness(mono[i],volume);
        }
        outputLevel=(outputLevel+std::min(100u,sum/n/32))/2;
        size_t sent=0;
        if(!amplify(24000) || i2s_channel_write(tx,stereo,n*4,&sent,200)!=ESP_OK || sent!=n*4) {
            if(outputOpen) outputFailed=true;
            outputOpen=false;
        }
    }
}
bool audioInit() {
    gpio_set_direction(pins::AMP,GPIO_MODE_OUTPUT); gpio_set_level(pins::AMP,0);
    i2s_chan_config_t cfg=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    cfg.dma_desc_num=dmaBlocks; cfg.dma_frame_num=dmaFrames; cfg.auto_clear=true;
    audioLock=xSemaphoreCreateMutex();
    if(!audioLock || i2s_new_channel(&cfg,&tx,&rx)!=ESP_OK) return false;
    i2s_std_config_t fmt{};
    fmt.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(22050);
    fmt.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
    fmt.gpio_cfg.mclk=pins::MCLK; fmt.gpio_cfg.bclk=pins::BCLK;
    fmt.gpio_cfg.ws=pins::WS; fmt.gpio_cfg.dout=pins::DOUT;
    fmt.gpio_cfg.din=pins::DIN;
    if(i2s_channel_init_std_mode(tx,&fmt)!=ESP_OK || i2s_channel_init_std_mode(rx,&fmt)!=ESP_OK ||
       i2s_channel_enable(tx)!=ESP_OK) return false;
    i2s_event_callbacks_t events{};
    events.on_recv_q_ovf=micOverrun;
    if(i2s_channel_register_event_callback(rx,&events,nullptr)!=ESP_OK) return false;
    // ES8311, external MCLK = 256 fs, I2S slave, DAC at 0 dB (BFh). More would clip loud passages.
    const uint8_t setup[][2]={
        {0,0x1f},{0,0},{1,0x3f},{2,0},{3,0x10},{4,0x10},{5,0},{6,7},{7,0},{8,255},
        {9,0x0c},{0x0d,1},{0x0e,2},{0x12,0},{0x13,0x10},{0x37,8},
        {0,0x80},{0x32,0xbf},{0x31,0}};
    for(auto &r:setup) if(!writePair(dac,r[0],r[1])) return false;
    requests=xQueueCreate(1,sizeof(int));
    // Two seconds of speech.
    constexpr unsigned room=48000;
    microphone.attach(static_cast<int16_t*>(heap_caps_malloc(room*2,MALLOC_CAP_SPIRAM)),room);
    if(!microphone.ready() || xTaskCreatePinnedToCore(recorder,"far-mic",3072,nullptr,7,nullptr,0)!=pdPASS) return false;
    constexpr unsigned reserve=8*24000;
    speech.attach(static_cast<int16_t*>(heap_caps_malloc(reserve*2,MALLOC_CAP_SPIRAM)),reserve);
    if(!speech.ready() || xTaskCreatePinnedToCore(loudspeaker,"far-out",3072,nullptr,8,nullptr,0)!=pdPASS) return false;
    return requests && xTaskCreatePinnedToCore(player,"audio",8192,nullptr,5,nullptr,0)==pdPASS;
}

} // namespace

namespace boardvoice {
// Certificates need a valid date. The RTC runs on local time and is ready before any network.
static void adoptClock(const far::Calendar& date) {
    if(date.ordinal()<buildDay) return;
    tm local{};
    local.tm_year=date.year-1900; local.tm_mon=date.month-1; local.tm_mday=date.day;
    local.tm_hour=date.hour; local.tm_min=date.minute; local.tm_isdst=-1;
    timeval now{mktime(&local),0};
    settimeofday(&now,nullptr);
}
static void startClock() {
    setenv("TZ",board::timezone,1); tzset();
    uint8_t data[7],ctl;
    if(readReg(rtc,0,&ctl) && !(ctl&0x20) && readReg(rtc,4,data,7)) adoptClock(board::decode(data));
}
bool setClock(const char* stamp) {
    int y,m,d,h,minute; char rest;
    if(sscanf(stamp,"%d-%d-%d %d:%d%c",&y,&m,&d,&h,&minute,&rest)!=5)return false;
    far::Calendar date{d,m,y,h,minute}; if(!date.ordinal())return false;
    if(!writeClock(date,0)) return false;
    adoptClock(date);
    return true;
}
bool clockKnown() { return ::today()!=0; }
// The network corrected the system time. The RTC keeps it for the next start without WLAN.
static bool keepNetworkTime() {
    time_t now=time(nullptr);
    tm local{};
    localtime_r(&now,&local);
    const auto date=board::calendar(local);
    const bool ok=date.ordinal()>=buildDay && writeClock(date,local.tm_sec);
    esp_rom_printf("Farfara Uhr: %04d-%02d-%02d %02d:%02d aus dem Netz, RTC %s\n",date.year,date.month,date.day,date.hour,date.minute,ok?"gestellt":"nicht gestellt");
    return ok;
}

// Wide: 32 bit clocks per side. The output still carries 16 bits, the input takes two ES7210 slots per word.
// The output drives the shared clock lines, so both directions always change together.
static bool clockRate(unsigned rate,bool wide) {
    i2s_std_clk_config_t clk=I2S_STD_CLK_DEFAULT_CONFIG(rate);
    i2s_std_slot_config_t in=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(wide?I2S_DATA_BIT_WIDTH_32BIT:I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
    in.slot_bit_width=wide?I2S_SLOT_BIT_WIDTH_32BIT:I2S_SLOT_BIT_WIDTH_16BIT;
    auto out=in;
    out.data_bit_width=I2S_DATA_BIT_WIDTH_16BIT;
    if(i2s_channel_disable(tx)!=ESP_OK) return false;
    bool ok=true;
    if(wide!=wideSlots) {
        ok=i2s_channel_reconfig_std_slot(tx,&out)==ESP_OK && i2s_channel_reconfig_std_slot(rx,&in)==ESP_OK;
        wideSlots=wide;
    }
    ok=ok && i2s_channel_reconfig_std_clock(tx,&clk)==ESP_OK &&
            i2s_channel_reconfig_std_clock(rx,&clk)==ESP_OK;
    return i2s_channel_enable(tx)==ESP_OK && ok;
}
void silence() { outputOpen=false; mute(); }
void endAudio() {
    capture(false);
    outputOpen=false;
    for(int i=0;i<60 && !outputIdle;i++) delayMs(5);
    mute();
    if(!clockRate(22050,false)) esp_rom_printf("Farfara Ton: Takt nicht zurueckgestellt\n");
    xSemaphoreGive(audioLock);
}
bool beginAudio() {
    if(!voiceAudioReady || xSemaphoreTake(audioLock,pdMS_TO_TICKS(350))!=pdTRUE) return false;
    if(!clockRate(24000,true)) {
        // Four slots need 6 KB more DMA memory. Rather hear with two than not at all.
        esp_rom_printf("Farfara Mikrofon: vier Slots nicht moeglich, weiter mit zwei\n");
        if(!clockRate(24000,false)) { endAudio(); return false; }
    }
    if(!powerMicrophones()) esp_rom_printf("Farfara Mikrofon: ALDO1 nicht erreichbar\n");
    speech.restart(); outputFailed=false;
    return true;
}
bool capture(bool on) {
    if(!on) {
        if(rxEnabled.exchange(false)) i2s_channel_disable(rx);
        bool ok=writePair(adc,0x4b,0xff);
        ok=writePair(adc,0x4c,0xff) && ok;
        return writePair(adc,0x06,0x07) && ok;
    }
    if(rxEnabled) return true;
    // ES7210 in I2S slave mode, 256 fs MCLK, 16-bit. Values in microphone.hpp.
    for(auto [reg,value]:board::micSetup(wideSlots)) if(!writePair(adc,reg,value)) {
        esp_rom_printf("Farfara Mikrofon: ES7210 antwortet nicht, Register %02x\n",reg);
        return false;
    }
    microphone.restart();
    micFrames=0; micSince=0; micOverruns=0;
    auto err=i2s_channel_enable(rx);
    if(err!=ESP_OK) { esp_rom_printf("Farfara Mikrofon: I2S %s\n",esp_err_to_name(err)); return false; }
    rxEnabled=true;
    return true;
}
// At least 20 ms of sound, more after a network pause. -1 if the converter delivers nothing.
int readMic(int16_t* out,unsigned most) {
    constexpr unsigned least=480;
    for(int i=0;i<100 && microphone.waiting()<least;i++) delayMs(3);
    return microphone.waiting()<least?-1:int(microphone.pop(out,most));
}
unsigned micLevel() { return microphone.level(); }
void reportMic(unsigned sent) {
    auto r=microphone.report();
    const auto line=[&](const char* side,const board::Loudness& m) {
        esp_rom_printf("Farfara Mikrofon %s: Spitze %u, RMS %u, Gleichanteil %d, uebersteuert %u Promille\n",
            side,m.peak,m.rms(r.frames),m.dc(r.frames),m.overdriven(r.frames));
    };
    line("links",r.left); line("rechts",r.right);
    const int64_t since=micSince,span=since?esp_timer_get_time()-since:0;
    esp_rom_printf("Farfara Mikrofon: %u dB, %s, genutzt %s, Gleichlauf %d Prozent, Rate %u, DMA verloren %u, gesendet %u Byte, Stau %u ms, verloren %u\n",
        board::micDecibel,wideSlots?"64 Takte":"32 Takte",
        r.used(),r.alike(),
        span>0?unsigned(int64_t(micFrames)*1000000/span):0,unsigned(micOverruns),sent,r.waiting/24,r.lost);
}
bool speak(const int16_t* mono,unsigned count,unsigned volume) {
    outputVolume=std::min(volume,100u);
    outputOpen=true;
    return !outputFailed && speech.push(mono,count);
}
unsigned speechRoom() { return speech.room(); }
void endSpeech() { speech.finish(); }
bool speaking() { return speech.active(); }
bool speechFailed() { return outputFailed; }
unsigned speechLevel() { return outputLevel; }
bool speechPlayed() {
    if(!speech.finished()) return false;
    delayMs(dmaBlocks*dmaFrames/24+30); // the DMA queue still holds the last words
    mute();
    return true;
}
void reportSpeech(unsigned longestPause) {
    auto r=speech.report();
    esp_rom_printf("Farfara Wiedergabe: %u ms, Unterlaeufe %u, kleinster Vorrat %u ms, laengste Netzpause %u ms\n",
        r.samples/24,r.gaps,r.lowest/24,longestPause);
}
}

namespace far {
extern const unsigned char builtinCatalog[];
extern const size_t builtinCatalogSize;

namespace {
class WaveshareBoard final : public Board, public Player {
public:
    bool audioReady=false, plugged=false, filling=false, clockValid=false;
    uint32_t day=0, checked=0;
    int charge=-1;
    unsigned light=100;
    bool pressed=false, asleep=false, panelOff=false;
    uint32_t speed=240;
    uint32_t keyRead=0;
    PowerButton key;

    bool loadCatalog(Catalog& deck) override {
        return deck.loadBytes(Bytes(builtinCatalog,builtinCatalog+builtinCatalogSize));
    }
    void updateWindow(bool active) override { boardota::window(active); }
    std::string updateStatus() const override { return boardota::status(); }
    std::string version() const override { return buildVersion; }
    bool docked() const override {return plugged;}
    bool charging() const override {return filling;}
    bool clockEstimated() const override {return !clockValid;}
    AudioCache* media() override {return &boardvoice::media();}
    uint32_t today() const override { return clockValid?day:(activeApp && activeApp->engine.s.day?activeApp->engine.s.day:buildDay); }
    int battery() const override { return charge; }
    std::string edition() const override { return "eingebetteter Wortschatz"; }
    std::string profilePath() const override { return "/learn/profile"; }
    Conversation* conversation() override { return &boardvoice::service(); }
    Player& sound() override { return *this; }
    bool available(uint16_t id) override {
        if(!audioReady) return false;
        return boardvoice::media().contains(id);
    }
    bool play(uint16_t id,int volume) override {
        if(!audioReady || !volume) return false;
        gainPercent.store(std::clamp(volume,0,100));
        return ::play(id);
    }
    bool playing() override { return streaming.load(); }
    void stop() override { if(audioReady) ::play(0); }
    void brightness(unsigned value) override {
        light=std::min(value,100u);
        lightTo(uint8_t(light*180/100));
    }
    void standby(bool value) override {
        if(!value && panelOff) { send(0x29); panelOff=false; }
        if(asleep==value) return;
        asleep=value;
        lv_indev_enable(nullptr,!asleep); // only the key wakes, so the touch controller is left alone
        pace();
    }
    // Standby needs little: 80 MHz keep the buses, the timers and WLAN as they are. Loading gets full speed.
    void pace() {
        const uint32_t mhz=asleep && !boardvoice::media().busy()?80:240;
        if(mhz==speed) return;
        rtc_cpu_freq_config_t conf;
        if(!rtc_clk_cpu_freq_mhz_to_config(mhz,&conf)) return;
        rtc_clk_cpu_freq_set_config_fast(&conf);
        speed=mhz;
    }
    // Cuts every rail except the RTC. Returns only if the AXP2101 did not obey.
    void powerOff() override {
        brightness(0);
        send(0x28); panelOff=true;
        mute();
        uint8_t config=0;
        for(int i=0;i<3;i++) {
            if(readReg(pmu,board::pmuConfig,&config)) writePair(pmu,board::pmuConfig,config|1);
            delayMs(300);
        }
        esp_rom_printf("Farfara Strom: Ausschalten wurde nicht ausgefuehrt\n");
    }
    void touch(int,int,bool) override {} // LVGL samples the CST9220 through touchRead.
    void power(bool down,uint32_t now) override { key.update(*activeApp,down,now); }
    void present() override {}
    void poll(App& app,uint32_t now) override {
        activeApp=&app;
        pace();
        uint8_t edges=0;
        // The PMU latches both edges, so a short press is never lost between two reads.
        const bool due=now-keyRead>=20;
        if(due) keyRead=now;
        if(due && readReg(pmu,0x49,&edges) && (edges&3) && writePair(pmu,0x49,edges&3)) {
            if(edges&2) { pressed=true; power(true,now); }
            if(edges&1) { pressed=false; power(false,now); }
        }
        if(pressed) power(true,now);
        if(now-checked>=1800) {
            checked=now;
            // The time client only raises a flag. The I2C work belongs here.
            if(boardvoice::radio().timeArrived()) boardvoice::keepNetworkTime();
            const bool known=clockValid;
            day=::today(); clockValid=day!=0;
            if(known!=clockValid) app.refresh();
            uint8_t input=0,mode=0;
            if(readReg(pmu,0,&input) && readReg(pmu,1,&mode)) {
                bool power=input&0x20,charging=power && (mode>>5)==1;
                if(power!=plugged || charging!=filling) app.refresh();
                plugged=power;filling=charging;
            }
            int latest=::battery();
            if(charge!=latest) { charge=latest; app.refresh(); }
        }
    }
};
}
void reportFrames() {
    if(!meter.frames) return;
    esp_rom_printf("Farfara Bild: %u Bilder, %u je Sekunde, Mittel %u ms, laengstes %u ms, Warten auf Anzeige %u ms, %u Prozent Flaeche je Bild\n",
        meter.frames,meter.perSecond(),unsigned(meter.busy/meter.frames/1000),unsigned(meter.longest/1000),
        unsigned(meter.waited/meter.frames/1000),meter.pixels/meter.frames/2304);
    meter={};
}
bool detachAudio() {
    // The player holds this lock while a clip is open. Nothing touches /audio without it.
    if(audioLock && xSemaphoreTake(audioLock,pdMS_TO_TICKS(1500))!=pdTRUE) return false;
    auto err=esp_vfs_littlefs_unregister("audio");
    // Not mounted is fine, for example after an interrupted reset.
    if(err==ESP_OK || err==ESP_ERR_INVALID_STATE) return true;
    if(audioLock) xSemaphoreGive(audioLock);
    return false;
}
Board* initBoard() {
    static WaveshareBoard hw;
    board::prepareTls();
    displayInit();
    inputInit();
    boardvoice::startClock();
    hw.charge=::battery();
    hw.day=::today();
    hw.clockValid=hw.day!=0;
    bool profileReady=mountFlash("learn","/learn");
    bool cacheReady=mountFlash("audio","/audio");
    voiceAudioReady=hw.audioReady=audioInit();
    boardvoice::setupUsb();
    boardvoice::startMedia();
    ESP_LOGI("Farfara","SKU33970 Lernspeicher=%d Audiocache=%d Codec=%d",profileReady,cacheReady,hw.audioReady);
    return &hw;
}
}
