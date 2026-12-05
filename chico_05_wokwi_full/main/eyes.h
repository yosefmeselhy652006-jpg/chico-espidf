/*
 * Chico eyes: animated faces on the SSD1306.
 * Shared by stage 1 (OLED test) and stage 4 (full assistant).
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
    FACE_COUNT_DEMO = 6   /* stages demo cycles over the first 6 faces */
} face_t;

/* draws the face for time t (ms) and pushes the framebuffer to the panel.
   mic_level (0..100) is only used by FACE_LISTEN. */
void eyes_render(ssd1306_t *d, face_t st, uint32_t t, int mic_level);

extern const char *eyes_hint;
