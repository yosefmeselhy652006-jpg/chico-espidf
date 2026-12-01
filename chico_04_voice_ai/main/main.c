/* ==========================================================================
   شيكو - الخطوة 4 : المساعد الصوتي الكامل   [ESP-IDF]
   --------------------------------------------------------------------------
   بتتكلم -> المايك -> واي فاي/WebSocket -> سيرفر (STT + AI + TTS) -> السماعة
   والعيون بتتغير: Idle / Listen / Think / Speak / Offline
   التوصيل زي الخطوات اللي فاتت:
     OLED  SDA=21 SCL=22 | INMP441 SCK=18 WS=19 SD=23 | السماعة GPIO25 -> PAM8403
   ========================================================================== */

#include <stdio.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "freertos/event_groups.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/dac_continuous.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "esp_websocket_client.h"

#include "ssd1306.h"
#include "eyes.h"
#include "config.h"

#define SCREEN_W 128
#define SCREEN_H 64
#define OLED_ADDR 0x3C
#define PIN_SDA 21
#define PIN_SCL 22
#define PIN_I2S_SCK 18
#define PIN_I2S_WS  19
#define PIN_I2S_SD  23

#define AUDIO_RATE   16000      /* المايك والسماعة والسيرفر كلهم 16 كيلو */
#define MIC_SHIFT    14         /* 16 أهدى، 14 أعلى صوتا. غيّره لو الصوت واطي/مشوّه */
#define BLOCK_SAMPLES 512       /* 32 مللي ثانية */
#define SPK_GAIN     0.8f       /* 0..1 اخفض لو فيه تشويه */

static const char *TAG = "chico4";

typedef enum { ST_BOOT, ST_OFFLINE, ST_LISTEN, ST_THINK, ST_SPEAK } app_state_t;

static volatile app_state_t g_state = ST_BOOT;
static volatile int g_level = 0;
static volatile bool g_ws_up = false;
static volatile bool g_pending_listen = false;

static ssd1306_t disp;
static i2c_master_bus_handle_t bus;
static i2s_chan_handle_t rxHandle;
static dac_continuous_handle_t dacHandle;
static esp_websocket_client_handle_t ws;
static StreamBufferHandle_t spkBuf;
static EventGroupHandle_t wifiEvents;
#define WIFI_OK BIT0

static uint32_t millis(void) { return (uint32_t)(esp_timer_get_time() / 1000ULL); }

/* ---------------- الواي فاي ---------------- */
static void wifi_evt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(wifiEvents, WIFI_OK);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(wifiEvents, WIFI_OK);
    }
}

static void wifi_start(void)
{
    wifiEvents = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_evt, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_evt, NULL));
    wifi_config_t wc = { 0 };
    strncpy((char *)wc.sta.ssid, WIFI_SSID, sizeof(wc.sta.ssid) - 1);
    strncpy((char *)wc.sta.password, WIFI_PASS, sizeof(wc.sta.password) - 1);
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);          /* أقل تأخير للصوت */
}

/* ---------------- WebSocket ---------------- */
static void ws_evt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_websocket_event_data_t *e = (esp_websocket_event_data_t *)data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "ws connected");
        g_ws_up = true;
        g_pending_listen = false;
        g_state = ST_LISTEN;
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_ERROR:
        if (g_ws_up) ESP_LOGW(TAG, "ws down");
        g_ws_up = false;
        g_state = ST_OFFLINE;
        break;
    case WEBSOCKET_EVENT_DATA:
        if (e->op_code == 0x02) {                      /* صوت جاي من السيرفر */
            if (e->data_len > 0)
                xStreamBufferSend(spkBuf, e->data_ptr, e->data_len, pdMS_TO_TICKS(2000));
        } else if (e->op_code == 0x01 && e->data_len > 0) {   /* رسالة حالة (نص) */
            char msg[96];
            int n = e->data_len < (int)sizeof(msg) - 1 ? e->data_len : (int)sizeof(msg) - 1;
            memcpy(msg, e->data_ptr, n);
            msg[n] = 0;
            if (strstr(msg, "\"thinking\""))       g_state = ST_THINK;
            else if (strstr(msg, "\"speaking\""))  g_state = ST_SPEAK;
            else if (strstr(msg, "\"listening\"")) g_pending_listen = true;
        }
        break;
    default:
        break;
    }
}

/* ---------------- الشاشة ---------------- */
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

static void eyes_task(void *arg)
{
    while (true) {
        face_t f = FACE_IDLE;
        switch (g_state) {
        case ST_BOOT:    f = FACE_IDLE;    break;
        case ST_OFFLINE: f = FACE_OFFLINE; break;
        case ST_LISTEN:  f = FACE_LISTEN;  break;
        case ST_THINK:   f = FACE_THINK;   break;
        case ST_SPEAK:   f = FACE_SPEAK;   break;
        }
        eyes_render(&disp, f, millis(), g_level);
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

/* ---------------- المايك ---------------- */
static void mic_init(void)
{
    i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chanCfg.auto_clear = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chanCfg, NULL, &rxHandle));
    i2s_std_config_t stdCfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = (gpio_num_t)PIN_I2S_SCK,
            .ws   = (gpio_num_t)PIN_I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din  = (gpio_num_t)PIN_I2S_SD,
            .invert_flags = { false, false, false },
        },
    };
    stdCfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rxHandle, &stdCfg));
    ESP_ERROR_CHECK(i2s_channel_enable(rxHandle));
}

static void mic_task(void *arg)
{
    static int32_t raw[BLOCK_SAMPLES];
    static int16_t pcm[BLOCK_SAMPLES];
    while (true) {
        size_t got = 0;
        if (i2s_channel_read(rxHandle, raw, sizeof(raw), &got, pdMS_TO_TICKS(1000)) != ESP_OK || got == 0)
            continue;
        int n = (int)got / 4;
        int64_t sum = 0;
        for (int i = 0; i < n; i++) {
            pcm[i] = (int16_t)(raw[i] >> MIC_SHIFT);
            sum += (int32_t)pcm[i] * pcm[i];
        }
        int lvl = (int)(sqrtf((float)(sum / (n ? n : 1))) / 60.0f);
        g_level = lvl > 100 ? 100 : lvl;

        /* بنبعت صوت بس وإحنا في وضع الاستماع (نصف دوبلكس: مفيش صدى من السماعة) */
        if (g_state == ST_LISTEN && g_ws_up && esp_websocket_client_is_connected(ws))
            esp_websocket_client_send_bin(ws, (const char *)pcm, n * 2, pdMS_TO_TICKS(500));
    }
}

/* ---------------- السماعة ---------------- */
static void spk_init(void)
{
    dac_continuous_config_t cfg = {
        .chan_mask = DAC_CHANNEL_MASK_CH0,      /* CH0 = GPIO25 */
        .desc_num  = 6,
        .buf_size  = 1024,
        .freq_hz   = AUDIO_RATE,
        .offset    = 0,
        .clk_src   = DAC_DIGI_CLK_SRC_APLL,
        .chan_mode = DAC_CHANNEL_MODE_SIMUL,
    };
    ESP_ERROR_CHECK(dac_continuous_new_channels(&cfg, &dacHandle));
    ESP_ERROR_CHECK(dac_continuous_enable(dacHandle));
}

static void spk_task(void *arg)
{
    static int16_t in[512];
    static uint8_t out[512];
    static uint8_t carry; static bool haveCarry = false;
    uint8_t *inb = (uint8_t *)in;
    uint32_t idleSince = millis();

    while (true) {
        size_t off = haveCarry ? 1 : 0;
        if (haveCarry) inb[0] = carry;
        size_t got = xStreamBufferReceive(spkBuf, inb + off, sizeof(in) - off, pdMS_TO_TICKS(50));
        if (got == 0) {
            /* السيرفر خلص كلام والبفر فاضي: نرجع نسمع بعد نص ثانية (عشان الصدى) */
            if (g_pending_listen && millis() - idleSince > 500) {
                g_pending_listen = false;
                g_state = ST_LISTEN;
            }
            continue;
        }
        idleSince = millis();
        got += off;
        haveCarry = false;
        if (got & 1) { carry = inb[got - 1]; haveCarry = true; got--; }
        int n = (int)got / 2;
        for (int i = 0; i < n; i++) {
            float s = (in[i] / 32768.0f) * SPK_GAIN;
            int v = 128 + (int)(s * 127.0f);
            out[i] = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
        }
        size_t written = 0;
        dac_continuous_write(dacHandle, out, n, &written, 2000);
    }
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "=== Chico step 4: voice assistant ===");

    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        r = nvs_flash_init();
    }
    ESP_ERROR_CHECK(r);

    oled_init();
    mic_init();
    spk_init();
    spkBuf = xStreamBufferCreate(48 * 1024, 1);
    xTaskCreate(eyes_task, "eyes", 4096, NULL, 3, NULL);

    ESP_LOGI(TAG, "wifi: %s", WIFI_SSID);
    g_state = ST_OFFLINE;
    wifi_start();
    xEventGroupWaitBits(wifiEvents, WIFI_OK, pdFALSE, pdTRUE, portMAX_DELAY);
    ESP_LOGI(TAG, "wifi connected, server: %s", SERVER_URI);

    esp_websocket_client_config_t wcfg = {
        .uri = SERVER_URI,
        .buffer_size = 4096,
        .reconnect_timeout_ms = 2000,
        .network_timeout_ms = 5000,
    };
    ws = esp_websocket_client_init(&wcfg);
    esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, ws_evt, NULL);
    esp_websocket_client_start(ws);

    xTaskCreate(spk_task, "spk", 4096, NULL, 5, NULL);
    xTaskCreate(mic_task, "mic", 6144, NULL, 6, NULL);
}
