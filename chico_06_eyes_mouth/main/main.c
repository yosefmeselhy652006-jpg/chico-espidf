/* ==========================================================================
   شيكو - الخطوة 6 : العيون + بق بيتكلم   [ESP-IDF]
   --------------------------------------------------------------------------
   نفس عيون شيكو بالظبط، بس زوّدنا بق بيتحرك زي الكلام، ووضع الاستماع بقى
   أوضح. المشروع ده بيشتغل لوحده ويعرض الدورة كاملة (ساكت / بيسمع / بيفكر /
   بيتكلم / مبسوط) عشان تشوف الشكل من غير ما توصّل حاجة.

   التوصيل (زي الخطوة 1):
       OLED VCC -> 3V3      OLED GND -> GND
       OLED SDA -> GPIO21   OLED SCL -> GPIO22
   ========================================================================== */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "ssd1306.h"
#include "eyes.h"

#define SCREEN_W 128
#define SCREEN_H 64
#define OLED_ADDR 0x3C

#define PIN_SDA 21
#define PIN_SCL 22

static const char *TAG = "chico6";

static uint32_t millis(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static i2c_master_bus_handle_t bus;
static ssd1306_t disp;

static esp_err_t oled_init(void)
{
    i2c_master_bus_config_t buscfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_SDA,
        .scl_io_num = PIN_SCL,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&buscfg, &bus));
    return ssd1306_init(&disp, bus, OLED_ADDR, SCREEN_W, SCREEN_H);
}

/* شكل الكلام: مقاطع سريعة ورا بعضها وسكتة كل شوية (من غير أي صوت) */
static int speech_env(uint32_t t)
{
    static const int syl[12] = {20, 70, 35, 90, 45, 80, 25, 65, 95, 40, 75, 30};
    if ((t / 1200) % 4 == 3) return 6;             /* وقفة قصيرة */
    return syl[(t / 110) % 12];
}

/* مستوى المايك في وضع الاستماع (تمثيل بصري) */
static int listen_env(uint32_t t)
{
    return 12 + (int)((t / 180) % 5) * 16;
}

typedef struct {
    face_t face;
    uint32_t ms;
} step_t;

static const step_t cycle[] = {
    {FACE_IDLE,   2200},
    {FACE_LISTEN, 3200},
    {FACE_THINK,  1800},
    {FACE_SPEAK,  4200},
    {FACE_HAPPY,  1600},
};
#define CYCLE_LEN (sizeof(cycle) / sizeof(cycle[0]))

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "=== Chico step 6: eyes + speaking mouth ===");

    if (oled_init() != ESP_OK) {
        ESP_LOGE(TAG, "الشاشة مش موجودة: اتأكد SDA=21 و SCL=22 والعنوان 0x3C");
        while (true) vTaskDelay(pdMS_TO_TICKS(1000));
    }

    ssd1306_clear(&disp);
    ssd1306_set_cursor(&disp, 26, 26);
    ssd1306_print(&disp, "Chico 6");
    ssd1306_display(&disp);
    vTaskDelay(pdMS_TO_TICKS(1000));

    size_t i = 0;
    uint32_t phase_start = millis();

    while (true) {
        uint32_t now = millis();
        if (now - phase_start > cycle[i].ms) {
            phase_start = now;
            i = (i + 1) % CYCLE_LEN;
            ESP_LOGI(TAG, "state -> %d", (int)cycle[i].face);
        }
        uint32_t pt = now - phase_start;

        int mouth = 0;
        if (cycle[i].face == FACE_SPEAK) {
            mouth = speech_env(pt);
        }
        int mic = (cycle[i].face == FACE_LISTEN) ? listen_env(pt) : 0;

        eyes_render(&disp, cycle[i].face, now, mic, mouth);
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}
