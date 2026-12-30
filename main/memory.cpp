#include "memory.hpp"
#include "lvgl.h"
#include "esp_heap_caps.h"
#include "mbedtls/platform.h"

// malloc() serves everything up to 4 KiB from internal RAM first. The glyph cache alone can fill it
// completely, and then FreeRTOS locks, tasks, WLAN and TLS fail. LVGL therefore gets its own rule.
namespace {
constexpr uint32_t internal=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT, external=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
constexpr size_t smallObject=256, reserve=120*1024;
// Widgets and draw tasks stay fast while there is plenty of room. Bitmaps never use internal RAM.
uint32_t place(size_t n) {
    return n<=smallObject && heap_caps_get_free_size(internal)>reserve?internal:external;
}
void* tlsAlloc(size_t count,size_t size) {
    const bool large=size && count>=512/size;
    return heap_caps_calloc_prefer(count,size,2,large?external:internal,large?internal:external);
}
}
namespace board {
void prepareTls() { mbedtls_platform_set_calloc_free(tlsAlloc,heap_caps_free); }
}

extern "C" {
void lv_mem_init(void) {}
void lv_mem_deinit(void) {}
lv_mem_pool_t lv_mem_add_pool(void*,size_t) { return nullptr; }
void lv_mem_remove_pool(lv_mem_pool_t) {}
void lv_mem_monitor_core(lv_mem_monitor_t*) {}
lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }
void* lv_malloc_core(size_t n) {
    auto p=heap_caps_malloc(n,place(n));
    return p?p:heap_caps_malloc(n,MALLOC_CAP_8BIT);
}
void* lv_realloc_core(void* old,size_t n) {
    auto p=heap_caps_realloc(old,n,place(n));
    return p || !n?p:heap_caps_realloc(old,n,MALLOC_CAP_8BIT);
}
void lv_free_core(void* p) { heap_caps_free(p); }
}
