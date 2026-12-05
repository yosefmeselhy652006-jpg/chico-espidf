#include "ssd1306.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "font5x7.h"

static const char *TAG = "ssd1306";

/* init sequence for SSD1306 128x64 / 128x32, charge pump on, horizontal mode */
static esp_err_t ssd_cmds(ssd1306_t *d, const uint8_t *cmds, size_t n)
{
    uint8_t buf[32];
    if (n + 1 > sizeof(buf)) return ESP_ERR_INVALID_SIZE;
    buf[0] = 0x00;                 /* control: command stream */
    memcpy(buf + 1, cmds, n);
    return i2c_master_transmit(d->dev, buf, n + 1, 100);
}

static esp_err_t ssd_cmd1(ssd1306_t *d, uint8_t c)
{
    return ssd_cmds(d, &c, 1);
}

esp_err_t ssd1306_init(ssd1306_t *d, i2c_master_bus_handle_t bus,
                       uint8_t addr, int16_t w, int16_t h)
{
    memset(d, 0, sizeof(*d));
    d->w = w;
    d->h = h;
    d->text_size = 1;

    d->tx = malloc(1 + (size_t)w * h / 8);
    if (!d->tx) return ESP_ERR_NO_MEM;
    d->tx[0] = 0x40;               /* control: data stream */
    d->fb = d->tx + 1;
    memset(d->fb, 0, (size_t)w * h / 8);

    i2c_device_config_t devcfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 400000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &devcfg, &d->dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "add device failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t seq[] = {
        0xAE,                    /* display off */
        0xD5, 0x80,              /* clock div */
        0xA8, (uint8_t)(h - 1),  /* multiplex */
        0xD3, 0x00,              /* display offset */
        0x40,                    /* start line 0 */
        0x8D, 0x14,              /* charge pump on */
        0x20, 0x00,              /* memory mode: horizontal */
        0xA1,                    /* segment remap (flip X) */
        0xC8,                    /* COM scan dec (flip Y) */
        0xDA, (uint8_t)(h == 64 ? 0x12 : 0x02), /* COM pins */
        0x81, 0xCF,              /* contrast */
        0xD9, 0xF1,              /* pre-charge */
        0xDB, 0x40,              /* VCOMH */
        0xA4,                    /* display from RAM */
        0xA6,                    /* normal (not inverted) */
        0x2E,                    /* scroll off */
        0xAF,                    /* display on */
    };
    err = ssd_cmds(d, seq, sizeof(seq));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init failed (%s) - check SDA/SCL and address 0x%02X",
                 esp_err_to_name(err), addr);
        return err;
    }
    return ssd1306_display(d);
}

void ssd1306_clear(ssd1306_t *d)
{
    memset(d->fb, 0, (size_t)d->w * d->h / 8);
}

esp_err_t ssd1306_display(ssd1306_t *d)
{
    ssd_cmd1(d, 0x21);           /* column address */
    ssd_cmd1(d, 0);
    ssd_cmd1(d, (uint8_t)(d->w - 1));
    ssd_cmd1(d, 0x22);           /* page address */
    ssd_cmd1(d, 0);
    ssd_cmd1(d, (uint8_t)(d->h / 8 - 1));
    return i2c_master_transmit(d->dev, d->tx, 1 + (size_t)d->w * d->h / 8, 1000);
}

void ssd1306_pixel(ssd1306_t *d, int16_t x, int16_t y, uint8_t color)
{
    if (x < 0 || x >= d->w || y < 0 || y >= d->h) return;
    uint8_t *p = &d->fb[(y / 8) * d->w + x];
    if (color) *p |=  (uint8_t)(1 << (y & 7));
    else       *p &= (uint8_t)~(1 << (y & 7));
}

void ssd1306_draw_fast_hline(ssd1306_t *d, int16_t x, int16_t y, int16_t w, uint8_t color)
{
    for (int16_t i = 0; i < w; i++) ssd1306_pixel(d, x + i, y, color);
}

static void vline(ssd1306_t *d, int16_t x, int16_t y, int16_t h, uint8_t color)
{
    for (int16_t i = 0; i < h; i++) ssd1306_pixel(d, x, y + i, color);
}

void ssd1306_draw_line(ssd1306_t *d, int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color)
{
    int16_t dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int16_t dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int16_t err = dx + dy;
    for (;;) {
        ssd1306_pixel(d, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int16_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void ssd1306_fill_rect(ssd1306_t *d, int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color)
{
    for (int16_t j = 0; j < h; j++)
        for (int16_t i = 0; i < w; i++)
            ssd1306_pixel(d, x + i, y + j, color);
}

void ssd1306_draw_rect(ssd1306_t *d, int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color)
{
    ssd1306_draw_fast_hline(d, x, y, w, color);
    ssd1306_draw_fast_hline(d, x, y + h - 1, w, color);
    vline(d, x, y, h, color);
    vline(d, x + w - 1, y, h, color);
}

/* filled quarter arcs used by fill_circle / fill_round_rect */
static void fill_circle_helper(ssd1306_t *d, int16_t x0, int16_t y0, int16_t r,
                               uint8_t corner, int16_t delta, uint8_t color)
{
    int16_t f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
    while (x < y) {
        if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
        x++; ddF_x += 2; f += ddF_x;
        if (corner & 0x1) {
            vline(d, x0 + x, y0 - y, 2 * y + 1 + delta, color);
            vline(d, x0 + y, y0 - x, 2 * x + 1 + delta, color);
        }
        if (corner & 0x2) {
            vline(d, x0 - x, y0 - y, 2 * y + 1 + delta, color);
            vline(d, x0 - y, y0 - x, 2 * x + 1 + delta, color);
        }
    }
}

void ssd1306_fill_circle(ssd1306_t *d, int16_t x0, int16_t y0, int16_t r, uint8_t color)
{
    vline(d, x0, y0 - r, 2 * r + 1, color);
    fill_circle_helper(d, x0, y0, r, 3, 0, color);
}

void ssd1306_draw_circle_helper(ssd1306_t *d, int16_t x0, int16_t y0, int16_t r,
                                uint8_t corner, uint8_t color)
{
    int16_t f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
    while (x < y) {
        if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
        x++; ddF_x += 2; f += ddF_x;
        if (corner & 0x4) {
            ssd1306_pixel(d, x0 + x, y0 + y, color);
            ssd1306_pixel(d, x0 + y, y0 + x, color);
        }
        if (corner & 0x2) {
            ssd1306_pixel(d, x0 + x, y0 - y, color);
            ssd1306_pixel(d, x0 + y, y0 - x, color);
        }
        if (corner & 0x8) {
            ssd1306_pixel(d, x0 - y, y0 + x, color);
            ssd1306_pixel(d, x0 - x, y0 + y, color);
        }
        if (corner & 0x1) {
            ssd1306_pixel(d, x0 - y, y0 - x, color);
            ssd1306_pixel(d, x0 - x, y0 - y, color);
        }
    }
}

void ssd1306_fill_round_rect(ssd1306_t *d, int16_t x, int16_t y, int16_t w, int16_t h,
                             int16_t r, uint8_t color)
{
    if (2 * r > w) r = w / 2;
    if (2 * r > h) r = h / 2;
    if (r <= 0) { ssd1306_fill_rect(d, x, y, w, h, color); return; }
    ssd1306_fill_rect(d, x + r, y, w - 2 * r, h, color);
    fill_circle_helper(d, x + w - r - 1, y + r, r, 1, h - 2 * r - 1, color);
    fill_circle_helper(d, x + r,         y + r, r, 2, h - 2 * r - 1, color);
}

/* ---------------- text ---------------- */

void ssd1306_set_cursor(ssd1306_t *d, int16_t x, int16_t y)
{
    d->cursor_x = x;
    d->cursor_y = y;
}

void ssd1306_set_text_size(ssd1306_t *d, uint8_t size)
{
    d->text_size = size ? size : 1;
}

static void draw_char(ssd1306_t *d, int16_t x, int16_t y, uint8_t c, uint8_t size)
{
    const uint8_t *g = &font5x7[(uint16_t)c * 5];
    for (int8_t col = 0; col < 6; col++) {
        uint8_t line = (col < 5) ? g[col] : 0;
        for (int8_t row = 0; row < 8; row++, line >>= 1) {
            if (line & 1) {
                if (size == 1) ssd1306_pixel(d, x + col, y + row, SSD1306_WHITE);
                else ssd1306_fill_rect(d, x + col * size, y + row * size, size, size, SSD1306_WHITE);
            }
        }
    }
}

void ssd1306_print(ssd1306_t *d, const char *s)
{
    uint8_t size = d->text_size;
    while (*s) {
        uint8_t c = (uint8_t)*s++;
        if (c > 127) continue;              /* ASCII only */
        if (c == '\n') {
            d->cursor_x = 0;
            d->cursor_y += 8 * size;
            continue;
        }
        if (d->cursor_x + 6 * size > d->w) {
            d->cursor_x = 0;
            d->cursor_y += 8 * size;
        }
        if (d->cursor_y + 8 * size > d->h) break;
        draw_char(d, d->cursor_x, d->cursor_y, c, size);
        d->cursor_x += 6 * size;
    }
}

void ssd1306_print_int(ssd1306_t *d, int v)
{
    char buf[12];
    int n = 0;
    if (v < 0) { ssd1306_print(d, "-"); v = -v; }
    char tmp[12];
    int m = 0;
    if (v == 0) tmp[m++] = '0';
    while (v > 0) { tmp[m++] = (char)('0' + v % 10); v /= 10; }
    while (m > 0) buf[n++] = tmp[--m];
    buf[n] = 0;
    ssd1306_print(d, buf);
}
