#ifndef MIRA_LIVE_FONT_INTERNAL_H
#define MIRA_LIVE_FONT_INTERNAL_H

#include "live/live.h"

#include <stddef.h>
#include <stdint.h>

/* One hand-drawn 5x7 glyph. Each row uses the low 5 bits; bit 4 (0x10) is
 * the leftmost column. */
typedef struct {
    char ch;
    uint8_t rows[MIRA_GLYPH_H];
} MiraGlyphEntry;

extern const MiraGlyphEntry mira_glyph_entries[];
extern const size_t mira_glyph_entry_count;

#endif
