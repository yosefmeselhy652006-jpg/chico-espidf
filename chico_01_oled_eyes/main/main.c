/* ==========================================================================
   شيكو - الخطوة 1 من 4 : الشاشة (OLED) والعيون   [ESP-IDF]
   --------------------------------------------------------------------------
   الغرض: نتأكد إن الشاشة موصولة صح، ونشوف شكل العيون الستة.
   التوصيل (زي السيميوليشن):
       OLED VCC -> 3V3      OLED GND -> GND
       OLED SDA -> GPIO21   OLED SCK -> GPIO22   (SCK = SCL)
   العنوان الافتراضي 0x3C (لو مفيش شاشة جرب 0x3D).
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
#define SCREEN_H 64          /* لو شاشتك 128x32 خليها 32 */
#define OLED_ADDR 0x3C

#define PIN_SDA 21           /* زي الصورة */
#define PIN_SCL 22           /* زي الصورة */

static const char *TAG = "chico1";

static uint32_t millis(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

/* i2c bus + display init shared by all stages */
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

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "=== Chico step 1: OLED eyes ===");

    if (oled_init() != ESP_OK) {
        ESP_LOGE(TAG, "الشاشة مش موجودة: اتأكد SDA=21 و SCL=22 والعنوان 0x3C");
        while (true) vTaskDelay(pdMS_TO_TICKS(1000));
    }

    ssd1306_clear(&disp);
    ssd1306_set_cursor(&disp, 20, 28);
    ssd1306_print(&disp, "Chico ready");
    ssd1306_display(&disp);
    vTaskDelay(pdMS_TO_TICKS(1200));

    face_t face = FACE_IDLE;
    uint32_t lastSwitch = millis();

    while (true) {
        if (millis() - lastSwitch > 3000) {        /* نلف على الحالات للاختبار */
            lastSwitch = millis();
            face = (face_t)((face + 1) % FACE_COUNT_DEMO);
            ESP_LOGI(TAG, "state -> %d", (int)face);
        }
        eyes_render(&disp, face, millis(), 0);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
