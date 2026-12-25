#ifndef PORT_EXTRAS_NPC_SPEAKER_H
#define PORT_EXTRAS_NPC_SPEAKER_H

/*
 * The speaker's line of a field's talk text, for the NPCs' names
 * (entity_names.cpp).
 */

#include <stdint.h>

/* The bytes of the text's first line when it names the speaker: at most 32,
 * and the next line opens with the font's quote (US 0x58, a straight quote;
 * JP 0x5C, U+300C: system/gametext_fonts.h). Else 0. A code from the font's
 * first lead (US 0xFE, JP 0xF8) takes two bytes, and the second may be any
 * value; a code below 0x10 but the new line is no glyph. Nothing at or past
 * text + size is read; a size of 0 or less gives 0. */
static inline int xgSpeakerBytes(const uint8_t* text, int size, int region) {
    const int lead = region == 'J' ? 0xF8 : 0xFE;
    const int quote = region == 'J' ? 0x5C : 0x58;
    int at = 0;
    while (at < size && at <= 32) {
        int c = text[at];
        if (c == 1) return at + 1 < size && text[at + 1] == quote ? at : 0;
        if (c < 0x10) return 0;
        at += c >= lead ? 2 : 1;
    }
    return 0;
}

#endif
