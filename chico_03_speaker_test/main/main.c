/* ==========================================================================
   شيكو - الخطوة 3 من 4 : السماعة (PAM8403) - نتأكد إن فيه صوت   [ESP-IDF]
   --------------------------------------------------------------------------
   التوصيل (زي السيميوليشن):
       ESP32 GPIO25 -> مقاومة 10k -> عقدة -> 1k للأرضي -> مكثف 1uF -> PAM8403 L in
       PAM8403 5V+ -> 5V      PAM8403 5V- و G -> GND
       السماعة على L+ و L-  (مهم: L- مش أرضي!)
   المخرج هنا 8-bit DAC داخلي على GPIO25 بتردد 8 كيلوهرتز.
   ========================================================================== */

#include <stdio.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "driver/dac_continuous.h"
#include "esp_log.h"

#include "ssd1306.h"

#define SCREEN_W 128
#define SCREEN_H 64
#define OLED_ADDR 0x3C
#define PIN_SDA 21
#define PIN_SCL 22

#define PIN_DAC_OUT 25
#define SPK_RATE    8000       /* 8 كيلوهرتز */
#define BLOCK       256

static const char *TAG = "chico3";

static i2c_master_bus_handle_t bus;
static ssd1306_t disp;
static dac_continuous_handle_t dacHandle;
static uint8_t buf[BLOCK];

static void oled_init(void)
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
    ssd1306_init(&disp, bus, OLED_ADDR, SCREEN_W, SCREEN_H);
}

static void dac_init_spk(void)
{
    dac_continuous_config_t cfg = {
        .chan_mask = DAC_CHANNEL_MASK_CH0,      /* CH0 = GPIO25 */
        .desc_num  = 6,
        .buf_size  = 512,
        .freq_hz   = SPK_RATE,
        .offset    = 0,
        .clk_src   = DAC_DIGI_CLK_SRC_APLL,
        .chan_mode = DAC_CHANNEL_MODE_SIMUL,
    };
    ESP_ERROR_CHECK(dac_continuous_new_channels(&cfg, &dacHandle));
    ESP_ERROR_CHECK(dac_continuous_enable(dacHandle));
}

/* نغمة بسيطة: freq هرتز لمدة ms */
static void play_tone(float freq, int ms, float vol)
{
    int total = SPK_RATE * ms / 1000;
    int done = 0;
    float phase = 0, step = 2.0f * (float)M_PI * freq / SPK_RATE;

    while (done < total) {
        for (int i = 0; i < BLOCK; i++) {
            /* مظروف بسيط عشان مفيش طقطقة في الأول والآخر */
            float env = 1.0f;
            int pos = done + i;
            if (pos < 80) env = pos / 80.0f;
            if (total - pos < 80) env = (total - pos) / 80.0f;

            float s = sinf(phase) * vol * env;
            phase += step;
            if (phase > 2.0f * (float)M_PI) phase -= 2.0f * (float)M_PI;

            buf[i] = (uint8_t)(128 + (int)(s * 120));   /* 0..255 والنص 128 */
        }
        size_t written = 0;
        dac_continuous_write(dacHandle, buf, BLOCK, &written, 1000);
        done += BLOCK;
    }
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "=== Chico step 3: speaker ===");

    oled_init();
    ssd1306_clear(&disp);
    ssd1306_set_cursor(&disp, 10, 28);
    ssd1306_print(&disp, "Speaker test");
    ssd1306_display(&disp);

    dac_init_spk();
    ESP_LOGI(TAG, "DAC ok");

    /* 1) نغمة 440 هرتز */
    play_tone(440, 700, 0.6f);
    vTaskDelay(pdMS_TO_TICKS(150));

    /* 2) مسح ترددات 200 -> 1500 */
    for (float f = 200; f <= 1500; f += 50) play_tone(f, 60, 0.5f);

    /* 3) سلم موسيقي صغير (دو ري مي) */
    play_tone(523, 250, 0.6f); vTaskDelay(pdMS_TO_TICKS(60));
    play_tone(587, 250, 0.6f); vTaskDelay(pdMS_TO_TICKS(60));
    play_tone(659, 350, 0.6f); vTaskDelay(pdMS_TO_TICKS(120));

    ESP_LOGI(TAG, "لو سمعت الأصوات دي يبقى السماعة تمام");

    uint32_t last = 0;
    while (true) {
        /* نعيد النغمة كل 5 ثواني عشان تقدر تجرب ترفع الصوت */
        uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        if (now - last > 5000) {
            last = now;
            play_tone(440, 400, 0.6f);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
