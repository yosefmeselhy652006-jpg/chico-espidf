/* ==========================================================================
   شيكو - الخطوة 2 من 4 : المايك (INMP441) - نتأكد إنه بيسمع   [ESP-IDF]
   --------------------------------------------------------------------------
   التوصيل (زي السيميوليشن):
       INMP441 SCK -> GPIO18      INMP441 WS  -> GPIO19
       INMP441 SD  -> GPIO23      VDD -> 3V3    GND -> GND    L/R -> GND
   الشاشة زي الخطوة 1: SDA=21  SCL=22
   لو المايك ساكت أو الصوت ضعيف: كبّر MIC_SHIFT (14 بدل 16) أو العكس.
   ========================================================================== */

#include <stdio.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "ssd1306.h"

#define SCREEN_W 128
#define SCREEN_H 64
#define OLED_ADDR 0x3C
#define PIN_SDA 21
#define PIN_SCL 22

#define PIN_I2S_SCK 18
#define PIN_I2S_WS  19
#define PIN_I2S_SD  23

#define MIC_RATE     16000     /* 16 كيلو هرتز كفاية للكلام */
#define MIC_SHIFT    16        /* 16-bit من 32-bit. جرب 14 لو الصوت واطي */
#define BLOCK_SAMPLES 512      /* 512 عينة = 32 مللي ثانية */

static const char *TAG = "chico2";

static i2c_master_bus_handle_t bus;
static ssd1306_t disp;
static i2s_chan_handle_t rxHandle;

static int32_t rawBuf[BLOCK_SAMPLES];
static int16_t pcmBuf[BLOCK_SAMPLES];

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

static void i2s_init_mic(void)
{
    i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chanCfg.auto_clear = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chanCfg, NULL, &rxHandle));

    i2s_std_config_t stdCfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(MIC_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = (gpio_num_t)PIN_I2S_SCK,
            .ws   = (gpio_num_t)PIN_I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din  = (gpio_num_t)PIN_I2S_SD,
            .invert_flags = { false, false, false },
        },
    };
    stdCfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;   /* L/R على الأرضي = قناة شمال */
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rxHandle, &stdCfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rxHandle));
}

/* بيرجع مستوى الصوت 0..100 أو -1 عند خطأ */
static int read_level(void)
{
    size_t bytesRead = 0;
    if (i2s_channel_read(rxHandle, rawBuf, sizeof(rawBuf), &bytesRead,
                         pdMS_TO_TICKS(1000)) != ESP_OK)
        return -1;

    int n = (int)bytesRead / 4;
    if (n == 0) return 0;

    int64_t sum = 0;
    for (int i = 0; i < n; i++) {
        pcmBuf[i] = (int16_t)(rawBuf[i] >> MIC_SHIFT);
        sum += (int32_t)pcmBuf[i] * pcmBuf[i];
    }

    float rms = sqrtf((float)(sum / n));
    int lvl = (int)(rms / 60.0f);          /* 6000 RMS ≈ 100 */
    if (lvl > 100) lvl = 100;
    return lvl;
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "=== Chico step 2: mic ===");

    oled_init();
    i2s_init_mic();
    ESP_LOGI(TAG, "I2S ok - اتكلم قدام المايك");

    while (true) {
        int lvl = read_level();
        if (lvl < 0) {
            ESP_LOGE(TAG, "خطأ في قراءة I2S");
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        printf("level: %d  bar: ", lvl);
        for (int i = 0; i < lvl / 5; i++) putchar('#');
        putchar('\n');

        /* رسم على الشاشة */
        ssd1306_clear(&disp);
        ssd1306_set_cursor(&disp, 0, 0);
        ssd1306_print(&disp, "MIC level");
        ssd1306_set_cursor(&disp, 90, 0);
        ssd1306_print_int(&disp, lvl);

        ssd1306_draw_rect(&disp, 4, 20, 120, 18, SSD1306_WHITE);
        int w = lvl * 116 / 100;
        if (w > 0) ssd1306_fill_rect(&disp, 6, 22, w, 14, SSD1306_WHITE);

        ssd1306_set_cursor(&disp, 0, 46);
        ssd1306_print(&disp, lvl > 30 ? "SOUND OK" : "quiet...");
        ssd1306_display(&disp);

        vTaskDelay(pdMS_TO_TICKS(30));
    }
}
