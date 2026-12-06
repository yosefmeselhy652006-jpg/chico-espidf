/*
 * Chico eyes + speaking mouth: animated faces on the SSD1306.
 * The mouth follows a 0..100 level so it can be driven by the real audio
 * amplitude (or by the demo envelope in main.c).
 */
#pragma once

#include <stdint.h>
#include "ssd1306.h"

typedef enum {
    FACE_IDLE = 0,
    FACE_LISTEN,
    FACE_THINK,
    FACE_SPEAK,
    FACE_HAPPY,
    FACE_SAD,
    FACE_OFFLINE,
    FACE_COUNT_DEMO = 6   /* the demo cycle uses the first 6 faces */
} face_t;

/* Draws the face for time t (ms) and pushes the framebuffer to the panel.
   mic_level (0..100) is used by FACE_LISTEN, mouth (0..100) by FACE_SPEAK. */
void eyes_render(ssd1306_t *d, face_t st, uint32_t t, int mic_level, int mouth);
