/*
 * SSD1306 OLED driver for ESP-IDF 5.x (new I2C master driver).
 * Framebuffer-based, 5x7 ASCII font, small set of GFX primitives
 * that the Chico eyes need.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

#define SSD1306_WHITE 1
#define SSD1306_BLACK 0

typedef struct {
    i2c_master_dev_handle_t dev;
    uint8_t *tx;      /* 1 + w*h/8 bytes: control byte + framebuffer */
    uint8_t *fb;      /* == tx + 1 */
    int16_t w, h;
    int16_t cursor_x, cursor_y;
    uint8_t text_size;
} ssd1306_t;

/* addr is 0x3C on most modules (try 0x3D if nothing shows). */
esp_err_t ssd1306_init(ssd1306_t *d, i2c_master_bus_handle_t bus,
                       uint8_t addr, int16_t w, int16_t h);

void      ssd1306_clear(ssd1306_t *d);
esp_err_t ssd1306_display(ssd1306_t *d);   /* push framebuffer to the panel */

void ssd1306_pixel(ssd1306_t *d, int16_t x, int16_t y, uint8_t color);
void ssd1306_draw_line(ssd1306_t *d, int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color);
void ssd1306_draw_fast_hline(ssd1306_t *d, int16_t x, int16_t y, int16_t w, uint8_t color);
void ssd1306_fill_rect(ssd1306_t *d, int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color);
void ssd1306_draw_rect(ssd1306_t *d, int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color);
void ssd1306_fill_round_rect(ssd1306_t *d, int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint8_t color);
void ssd1306_fill_circle(ssd1306_t *d, int16_t x0, int16_t y0, int16_t r, uint8_t color);
/* quarter arcs, corner bitmask like Adafruit_GFX (0x3 = top half, 0xC = bottom half) */
void ssd1306_draw_circle_helper(ssd1306_t *d, int16_t x0, int16_t y0, int16_t r, uint8_t corner, uint8_t color);

void   ssd1306_set_cursor(ssd1306_t *d, int16_t x, int16_t y);
void   ssd1306_set_text_size(ssd1306_t *d, uint8_t size);
void   ssd1306_print(ssd1306_t *d, const char *s);
void   ssd1306_print_int(ssd1306_t *d, int v);
