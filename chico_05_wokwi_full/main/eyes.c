#include <string.h>
#include "eyes.h"

const char *eyes_hint = 0;   /* optional small text line at the bottom */

#define EMIN(a, b) ((a) < (b) ? (a) : (b))
#define EMAX(a, b) ((a) > (b) ? (a) : (b))

/* one eye: cx,cy center | w,h size | pupil offset | lid: 0 open .. 100 closed */
static void draw_eye(ssd1306_t *d, int cx, int cy, int w, int h,
                     int pdx, int pdy, int lid)
{
    int openH = h * (100 - lid) / 100;
    if (openH <= 3) {                       /* blink */
        ssd1306_draw_fast_hline(d, cx - w / 2, cy, w, SSD1306_WHITE);
        return;
    }
    ssd1306_fill_round_rect(d, cx - w / 2, cy - openH / 2, w, openH,
                            EMIN(openH / 2, 9), SSD1306_WHITE);
    if (openH > 9) {
        int r = EMAX(2, openH / 4);
        ssd1306_fill_circle(d, cx + pdx, cy + pdy, r, SSD1306_BLACK);
        ssd1306_fill_circle(d, cx + pdx - r / 2, cy + pdy - r / 2,
                            EMAX(1, r / 3), SSD1306_WHITE);   /* sparkle */
    }
}

void eyes_render(ssd1306_t *d, face_t st, uint32_t t, int mic_level)
{
    ssd1306_clear(d);

    int blink = ((t % 3200) > 3000) ? 100 : 0;   /* blink every ~3 s */
    const int ex1 = 38, ex2 = 90, ey = 26, ew = 36, eh = 28;

    switch (st) {
    case FACE_IDLE:
        draw_eye(d, ex1, ey, ew, eh, 0, 0, blink);
        draw_eye(d, ex2, ey, ew, eh, 0, 0, blink);
        break;

    case FACE_LISTEN: {
        int pulse = ((t / 250) % 2) ? 2 : 0;
        draw_eye(d, ex1, ey, ew, eh + pulse, 0, -3, blink);
        draw_eye(d, ex2, ey, ew, eh + pulse, 0, -3, blink);
        /* mic level bar */
        if (mic_level < 0) mic_level = 0;
        if (mic_level > 100) mic_level = 100;
        ssd1306_draw_rect(d, 4, 54, 120, 8, SSD1306_WHITE);
        if (mic_level > 0)
            ssd1306_fill_rect(d, 5, 55, mic_level * 118 / 100, 6, SSD1306_WHITE);
        break;
    }

    case FACE_THINK: {
        int look = ((int)(t / 400) % 3) - 1;
        draw_eye(d, ex1, ey, ew, eh * 3 / 4, look, 0, 0);
        draw_eye(d, ex2, ey, ew, eh * 3 / 4, look, 0, 0);
        ssd1306_set_cursor(d, 52, 52);
        ssd1306_print(d, "...");
        break;
    }

    case FACE_SPEAK: {
        int wob = ((int)(t / 180) % 3) - 1;
        draw_eye(d, ex1, ey, ew, eh, wob, 0, blink);
        draw_eye(d, ex2, ey, ew, eh, wob, 0, blink);
        int mh = 4 + ((int)(t / 120) % 3) * 3;
        ssd1306_fill_round_rect(d, 52, 50 - mh / 2, 24, mh, mh / 2, SSD1306_WHITE);
        break;
    }

    case FACE_HAPPY:
        /* happy closed eyes (upper arcs) */
        ssd1306_draw_circle_helper(d, ex1, ey + 8, 13, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, ex1, ey + 8, 11, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, ex2, ey + 8, 13, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, ex2, ey + 8, 11, 0x3, SSD1306_WHITE);
        /* smile (lower half circle) */
        ssd1306_draw_circle_helper(d, 64, 46, 12, 0x0C, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, 64, 46, 10, 0x0C, SSD1306_WHITE);
        break;

    case FACE_SAD:
        draw_eye(d, ex1, ey + 4, ew, eh * 2 / 3, 0, 3, 0);
        draw_eye(d, ex2, ey + 4, ew, eh * 2 / 3, 0, 3, 0);
        /* tilted brows */
        ssd1306_draw_line(d, ex1 + 12, 16, ex1 - 14, 22, SSD1306_WHITE);
        ssd1306_draw_line(d, ex2 - 12, 16, ex2 + 14, 22, SSD1306_WHITE);
        /* frown */
        ssd1306_draw_circle_helper(d, 64, 58, 11, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, 64, 58, 9, 0x3, SSD1306_WHITE);
        break;

    case FACE_OFFLINE:
        draw_eye(d, ex1, ey + 3, ew, eh * 2 / 3, 0, 2, 0);
        draw_eye(d, ex2, ey + 3, ew, eh * 2 / 3, 0, 2, 0);
        ssd1306_set_cursor(d, 34, 52);
        ssd1306_print(d, "no wifi");
        break;

    default:
        break;
    }
    if (eyes_hint && st != FACE_LISTEN && st != FACE_THINK && st != FACE_OFFLINE) {
        ssd1306_set_cursor(d, 64 - 3 * (int)strlen(eyes_hint), 56);
        ssd1306_print(d, eyes_hint);
    }
    ssd1306_display(d);
}
