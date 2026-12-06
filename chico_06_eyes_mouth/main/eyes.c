#include "eyes.h"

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

/* mouth: level 0 = almost closed line, 100 = wide open.
   Drawn like a real mouth: white lips, dark inside, a teeth line and a tongue. */
static void draw_mouth(ssd1306_t *d, int cx, int cy, int level)
{
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    int mh = 3 + level * 15 / 100;          /* 3 .. 18 px tall */
    int mw = 22 + level * 10 / 100;         /* 22 .. 32 px wide */
    int x = cx - mw / 2;
    int y = cy - mh / 2;

    ssd1306_fill_round_rect(d, x, y, mw, mh, mh / 2, SSD1306_WHITE);
    if (mh >= 9) {                          /* open: hollow it out */
        ssd1306_fill_round_rect(d, x + 2, y + 2, mw - 4, mh - 4, (mh - 4) / 2, SSD1306_BLACK);
        ssd1306_fill_rect(d, x + 3, y + 2, mw - 6, 2, SSD1306_WHITE);                 /* teeth */
        ssd1306_fill_round_rect(d, cx - (mw - 12) / 2, y + mh - 6, mw - 12, 4, 2,
                                SSD1306_WHITE);                                        /* tongue */
    }
}

void eyes_render(ssd1306_t *d, face_t st, uint32_t t, int mic_level, int mouth)
{
    ssd1306_clear(d);

    int blink = ((t % 3200) > 3000) ? 100 : 0;   /* blink every ~3 s */
    const int ex1 = 38, ex2 = 90, ey = 24, ew = 36, eh = 28;

    if (mic_level < 0) mic_level = 0;
    if (mic_level > 100) mic_level = 100;
    if (mouth < 0) mouth = 0;
    if (mouth > 100) mouth = 100;

    switch (st) {
    case FACE_IDLE:
        draw_eye(d, ex1, ey, ew, eh, 0, 0, blink);
        draw_eye(d, ex2, ey, ew, eh, 0, 0, blink);
        draw_mouth(d, 64, 52, 0);
        break;

    case FACE_LISTEN: {
        int pulse = ((t / 250) % 2) ? 2 : 0;
        draw_eye(d, ex1, ey, ew, eh + pulse, 0, -3, blink);
        draw_eye(d, ex2, ey, ew, eh + pulse, 0, -3, blink);
        /* mic level bar */
        ssd1306_draw_rect(d, 4, 58, 120, 6, SSD1306_WHITE);
        if (mic_level > 0)
            ssd1306_fill_rect(d, 5, 59, mic_level * 118 / 100, 4, SSD1306_WHITE);
        break;
    }

    case FACE_THINK: {
        int look = ((int)(t / 400) % 3) - 1;
        draw_eye(d, ex1, ey, ew, eh * 3 / 4, look, 0, 0);
        draw_eye(d, ex2, ey, ew, eh * 3 / 4, look, 0, 0);
        ssd1306_set_cursor(d, 56, 50);
        ssd1306_print(d, "...");
        break;
    }

    case FACE_SPEAK: {
        /* eyes narrow a little while the mouth is wide open: looks alive */
        int squint = mouth / 12;
        int wob = ((int)(t / 180) % 3) - 1;
        draw_eye(d, ex1, ey, ew, eh - squint, wob, 0, blink);
        draw_eye(d, ex2, ey, ew, eh - squint, wob, 0, blink);
        draw_mouth(d, 64, 51, mouth);
        break;
    }

    case FACE_HAPPY:
        /* happy closed eyes (upper arcs) */
        ssd1306_draw_circle_helper(d, ex1, ey + 8, 13, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, ex1, ey + 8, 11, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, ex2, ey + 8, 13, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, ex2, ey + 8, 11, 0x3, SSD1306_WHITE);
        /* big smile */
        ssd1306_draw_circle_helper(d, 64, 42, 14, 0x0C, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, 64, 42, 12, 0x0C, SSD1306_WHITE);
        break;

    case FACE_SAD:
        draw_eye(d, ex1, ey + 4, ew, eh * 2 / 3, 0, 3, 0);
        draw_eye(d, ex2, ey + 4, ew, eh * 2 / 3, 0, 3, 0);
        /* tilted brows */
        ssd1306_draw_line(d, ex1 + 12, 12, ex1 - 14, 18, SSD1306_WHITE);
        ssd1306_draw_line(d, ex2 - 12, 12, ex2 + 14, 18, SSD1306_WHITE);
        /* frown */
        ssd1306_draw_circle_helper(d, 64, 58, 11, 0x3, SSD1306_WHITE);
        ssd1306_draw_circle_helper(d, 64, 58, 9, 0x3, SSD1306_WHITE);
        break;

    case FACE_OFFLINE:
        draw_eye(d, ex1, ey + 3, ew, eh * 2 / 3, 0, 2, 0);
        draw_eye(d, ex2, ey + 3, ew, eh * 2 / 3, 0, 2, 0);
        ssd1306_set_cursor(d, 40, 52);
        ssd1306_print(d, "no wifi");
        break;

    default:
        break;
    }
    ssd1306_display(d);
}
