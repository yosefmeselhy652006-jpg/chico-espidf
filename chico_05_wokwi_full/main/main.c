/* ==========================================================================
   شيكو - محاكاة كاملة على Wokwi   [ESP-IDF]
   --------------------------------------------------------------------------
   بوتنشيومتر (GPIO34) بدل المايك  |  بازر (GPIO25) بدل المكبر والسماعة
   شاشة OLED: SDA=21 SCL=22

   الدورة:  idle -> (لفّ المقبض لفوق) listen -> (رجّعه لتحت) think -> speak -> idle
   ========================================================================== */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "ssd1306.h"
#include "eyes.h"

#define SCREEN_W 128
#define SCREEN_H 64
#define OLED_ADDR 0x3C
#define PIN_SDA 21
#define PIN_SCL 22
#define PIN_BUZZER 25
#define POT_CHANNEL ADC_CHANNEL_6     /* GPIO34 */

#define LISTEN_ON    20    /* مستوى الصوت (0..100) اللي يبدأ الاستماع */
#define LISTEN_OFF   12    /* تحت ده = سكت */
#define SILENCE_MS   1200  /* سكوت بالمللي ثانية قبل ما يفكر */
#define THINK_MS     2200
#define COOLDOWN_MS  800

static const char *TAG = "chico5";

static i2c_master_bus_handle_t bus;
static ssd1306_t disp;
static adc_oneshot_unit_handle_t adc;

static uint32_t millis(void) { return (uint32_t)(esp_timer_get_time() / 1000ULL); }

static void oled_init(void)
{
    i2c_master_bus_config_t cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_SDA,
        .scl_io_num = PIN_SCL,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &bus));
    ESP_ERROR_CHECK(ssd1306_init(&disp, bus, OLED_ADDR, SCREEN_W, SCREEN_H));
}

static void adc_init(void)
{
    adc_oneshot_unit_init_cfg_t u = { .unit_id = ADC_UNIT_1 };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&u, &adc));
    adc_oneshot_chan_cfg_t c = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12 };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, POT_CHANNEL, &c));
}

static int read_level(void)             /* 0..100 */
{
    int raw = 0;
    if (adc_oneshot_read(adc, POT_CHANNEL, &raw) != ESP_OK) return 0;
    int v = raw * 100 / 4095;
    return v < 0 ? 0 : (v > 100 ? 100 : v);
}

static void buzzer_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0, .freq_hz = 440, .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    ledc_channel_config_t c = {
        .gpio_num = PIN_BUZZER, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0, .duty = 0, .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&c));
}

static void tone(int hz)                 /* hz = 0 يسكّت البازر */
{
    if (hz <= 0) {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    } else {
        ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, hz);
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 512);
    }
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/* "كلام" شيكو: نغمات قصيرة بتتغير. كل خطوة 110 مللي ثانية */
static const int talk[] = { 523, 659, 784, 659, 0, 587, 740, 880, 740, 0,
                            523, 698, 784, 988, 784, 0, 659, 523, 0, 784, 1047, 0 };
#define TALK_N ((int)(sizeof(talk) / sizeof(talk[0])))
#define TALK_STEP_MS 140

typedef enum { S_IDLE, S_LISTEN, S_THINK, S_SPEAK, S_COOL } st_t;

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "=== Chico: full simulation ===");
    oled_init();
    adc_init();
    buzzer_init();

    st_t st = S_IDLE;
    uint32_t t_state = millis();
    uint32_t quiet_since = 0;
    uint32_t above_since = 0;
    int heard = 0;                 /* اتكلم فعلا؟ */
    int lvl_smooth = 0;
    int last_step = -1;
    uint32_t boot = millis();

    while (true) {
        uint32_t now = millis();
        int lvl = read_level();
        lvl_smooth = (lvl_smooth * 2 + lvl) / 3;

        switch (st) {
        case S_IDLE:
            if (lvl_smooth >= LISTEN_ON) {
                if (!above_since) above_since = now;
                if (now - above_since > 250) {
                    st = S_LISTEN; t_state = now; heard = 0; quiet_since = 0; above_since = 0;
                    ESP_LOGI(TAG, "state: LISTEN");
                }
            } else above_since = 0;
            eyes_hint = (now - boot < 15000) ? "turn the knob up" : 0;
            break;

        case S_LISTEN:
            eyes_hint = 0;
            if (lvl_smooth >= LISTEN_ON) { heard = 1; quiet_since = 0; }
            else if (lvl_smooth < LISTEN_OFF) {
                if (!quiet_since) quiet_since = now;
                if (heard && now - quiet_since > SILENCE_MS) {
                    st = S_THINK; t_state = now;
                    ESP_LOGI(TAG, "state: THINK");
                } else if (!heard && now - quiet_since > 4000) {
                    st = S_IDLE; t_state = now;
                    ESP_LOGI(TAG, "state: IDLE");
                }
            }
            break;

        case S_THINK:
            if (now - t_state > THINK_MS) {
                st = S_SPEAK; t_state = now; last_step = -1;
                ESP_LOGI(TAG, "state: SPEAK");
            }
            break;

        case S_SPEAK: {
            int step = (int)((now - t_state) / TALK_STEP_MS);
            if (step >= TALK_N) {
                tone(0);
                st = S_COOL; t_state = now;
                ESP_LOGI(TAG, "state: IDLE (cooldown)");
            } else if (step != last_step) {
                last_step = step;
                tone(talk[step]);
            }
            break;
        }

        case S_COOL:
            if (now - t_state > COOLDOWN_MS && lvl_smooth < LISTEN_OFF) {
                st = S_IDLE; above_since = 0;
            }
            break;
        }

        face_t f = FACE_IDLE;
        switch (st) {
        case S_IDLE:   f = FACE_IDLE;   break;
        case S_LISTEN: f = FACE_LISTEN; break;
        case S_THINK:  f = FACE_THINK;  break;
        case S_SPEAK:  f = FACE_SPEAK;  break;
        case S_COOL:   f = FACE_HAPPY;  break;
        }
        eyes_render(&disp, f, now, lvl_smooth);
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}
