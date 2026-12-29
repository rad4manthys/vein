// Per-codepoint Fontconfig fallback for Linux text, shared by text_linux.c (drawing) and
// wgpu_linux.c (measuring). Only a codepoint the run's own face lacks ever reaches this: a face
// already loaded that covers it (with the right colour preference) is reused, else Fontconfig is
// asked, and the answer (a face, or none) stays in a fixed-size set-associative cache.
// Which face a codepoint gets depends on what was asked before, so both copies must share one
// UiFallback (ui_fb_shared): that is what keeps measuring and drawing on the same face.
#ifndef BLOOD_UI_FALLBACK_LINUX_H
#define BLOOD_UI_FALLBACK_LINUX_H

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "fc_linux.h"

// Distinct fallback font files; a codepoint needing one past these stays unrendered.
#define UI_FB_FACES 32u
#define UI_FB_SETS  1024u // a power of two
#define UI_FB_WAYS  4u
#define UI_FB_PATH  1024u
// A colour bitmap glyph's size relative to the text's pixel size.
#define UI_FB_EMOJI_SCALE 0.92f

typedef struct {
    char       path[UI_FB_PATH];
    int        index;
    FcCharSet *cover; // owned: a private copy of the face's coverage, freed by ui_fb_clear
    bool       color;
} UiFbFace;

typedef struct {
    uint32_t cp;
    uint32_t last_use;
    int16_t  face; // -1: no installed font covers cp
    bool     used;
} UiFbEntry;

typedef struct {
    UiFbFace  faces[UI_FB_FACES];
    uint32_t  face_count;
    uint32_t  clock;
    uint32_t  queries; // Fontconfig lookups made
    UiFbEntry entries[UI_FB_SETS * UI_FB_WAYS];
} UiFallback;

// Codepoints drawn as emoji by default (the pictograph planes and the BMP Emoji_Presentation set).
static inline bool ui_fb_prefers_color(uint32_t cp) {
    static const uint32_t r[][2] = {
        { 0x231Au, 0x231Bu }, { 0x23E9u, 0x23ECu }, { 0x23F0u, 0x23F0u }, { 0x23F3u, 0x23F3u },
        { 0x25FDu, 0x25FEu }, { 0x2614u, 0x2615u }, { 0x2648u, 0x2653u }, { 0x267Fu, 0x267Fu },
        { 0x2693u, 0x2693u }, { 0x26A1u, 0x26A1u }, { 0x26AAu, 0x26ABu }, { 0x26BDu, 0x26BEu },
        { 0x26C4u, 0x26C5u }, { 0x26CEu, 0x26CEu }, { 0x26D4u, 0x26D4u }, { 0x26EAu, 0x26EAu },
        { 0x26F2u, 0x26F3u }, { 0x26F5u, 0x26F5u }, { 0x26FAu, 0x26FAu }, { 0x26FDu, 0x26FDu },
        { 0x2705u, 0x2705u }, { 0x270Au, 0x270Bu }, { 0x2728u, 0x2728u }, { 0x274Cu, 0x274Cu },
        { 0x274Eu, 0x274Eu }, { 0x2753u, 0x2755u }, { 0x2757u, 0x2757u }, { 0x2795u, 0x2797u },
        { 0x27B0u, 0x27B0u }, { 0x27BFu, 0x27BFu }, { 0x2B1Bu, 0x2B1Cu }, { 0x2B50u, 0x2B50u },
        { 0x2B55u, 0x2B55u }, { 0x1F000u, 0x1FAFFu },
    };
    for (size_t i = 0; i < sizeof(r) / sizeof(r[0]); i++) {
        if (cp >= r[i][0] && cp <= r[i][1]) return true;
    }
    return false;
}

// The path, index, coverage (caller's to destroy) and colourness of a font covering cp; color is
// FcTrue, FcFalse or -1 for either.
static inline bool ui_fb_match(uint32_t cp, int color, UiFbFace *out) {
    FcCharSet *cs = FcCharSetCreate();
    FcPattern *pat = FcPatternCreate();
    bool ok = false;
    if (cs && pat && FcCharSetAddChar(cs, cp) &&
        FcPatternAddCharSet(pat, FC_CHARSET, cs) &&
        FcPatternAddString(pat, FC_FAMILY, (const FcChar8 *)"sans-serif")) {
        if (color >= 0) FcPatternAddBool(pat, FC_COLOR, color);
        FcConfigSubstitute(NULL, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        FcResult res = FcResultNoMatch;
        FcPattern *m = FcFontMatch(NULL, pat, &res);
        if (m) {
            // FcFontMatch always answers something: only a face that really has cp counts.
            FcCharSet *got = NULL;
            ok = FcPatternGetCharSet(m, FC_CHARSET, 0, &got) == FcResultMatch &&
                 FcCharSetHasChar(got, cp) &&
                 ui_fc_copy_file(m, out->path, sizeof(out->path), &out->index, NULL);
            if (ok) {
                // A deep copy: the pattern's set may live in the pattern or in Fontconfig's cache.
                FcBool is_color = FcFalse;
                out->color = FcPatternGetBool(m, FC_COLOR, 0, &is_color) == FcResultMatch && is_color;
                out->cover = FcCharSetCreate();
                ok = out->cover && FcCharSetMerge(out->cover, got, NULL);
                if (!ok && out->cover) FcCharSetDestroy(out->cover);
            }
            FcPatternDestroy(m);
        }
    }
    if (pat) FcPatternDestroy(pat);
    if (cs) FcCharSetDestroy(cs);
    return ok;
}

__attribute__((unused)) static inline int16_t ui_fb_resolve(UiFallback *fb, uint32_t cp) {
    bool emoji = ui_fb_prefers_color(cp);
    // Asking Fontconfig costs ~0.5 ms, on the drawing path: a face already here answers first.
    // Colourness must agree, so text symbols stay out of the emoji face and emoji out of text faces.
    for (uint32_t i = 0; i < fb->face_count; i++) {
        if (fb->faces[i].color == emoji && FcCharSetHasChar(fb->faces[i].cover, cp)) return (int16_t)i;
    }
    UiFbFace found;
    fb->queries++;
    if (!ui_fb_match(cp, emoji ? FcTrue : FcFalse, &found) && !ui_fb_match(cp, -1, &found)) return -1;
    int16_t face = -1;
    for (uint32_t i = 0; i < fb->face_count && face < 0; i++) {
        if (fb->faces[i].index == found.index && strcmp(fb->faces[i].path, found.path) == 0) face = (int16_t)i;
    }
    if (face < 0 && fb->face_count < UI_FB_FACES) {
        fb->faces[fb->face_count] = found;
        return (int16_t)fb->face_count++;
    }
    FcCharSetDestroy(found.cover);
    return face;
}

// Releases what the faces own and empties fb.
__attribute__((unused)) static inline void ui_fb_clear(UiFallback *fb) {
    for (uint32_t i = 0; i < fb->face_count; i++) {
        if (fb->faces[i].cover) FcCharSetDestroy(fb->faces[i].cover);
    }
    memset(fb, 0, sizeof(*fb));
}

// linux/fallback_test.c swaps the lookup out to drive the cache past its size.
#ifndef UI_FB_RESOLVE
#define UI_FB_RESOLVE ui_fb_resolve
#endif

// The index in fb->faces of the face to draw cp with, or -1. Indices stay valid for fb's lifetime.
#ifdef UI_FB_TEST
static int16_t UI_FB_RESOLVE(UiFallback *fb, uint32_t cp);
#endif

static inline int ui_fb_face_for(UiFallback *fb, uint32_t cp) {
    if (cp < 0x20u || (cp >= 0x7Fu && cp < 0xA0u) || (cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0x10FFFFu) {
        return -1;
    }
    uint32_t set = (cp * 0x9E3779B1u) >> 22; // UI_FB_SETS is 2^10
    UiFbEntry *ways = &fb->entries[set * UI_FB_WAYS];
    UiFbEntry *victim = &ways[0];
    for (uint32_t w = 0; w < UI_FB_WAYS; w++) {
        if (ways[w].used && ways[w].cp == cp) {
            ways[w].last_use = ++fb->clock;
            return ways[w].face;
        }
        if (victim->used && (!ways[w].used || ways[w].last_use < victim->last_use)) victim = &ways[w];
    }
    int16_t face = UI_FB_RESOLVE(fb, cp);
    *victim = (UiFbEntry){ .cp = cp, .last_use = ++fb->clock, .face = face, .used = true };
    return face;
}

// The process's one fallback state, merged by the linker across the files that include this. It
// lives as long as the process. Every use of its cache goes through ui_fb_shared_face_for.
__attribute__((weak)) UiFallback      ui_fb_process;
__attribute__((weak)) pthread_mutex_t ui_fb_process_mu = PTHREAD_MUTEX_INITIALIZER;

__attribute__((unused)) static inline UiFallback *ui_fb_shared(void) {
    return &ui_fb_process;
}

__attribute__((unused)) static inline int ui_fb_shared_face_for(uint32_t cp) {
    pthread_mutex_lock(&ui_fb_process_mu);
    int face = ui_fb_face_for(&ui_fb_process, cp);
    pthread_mutex_unlock(&ui_fb_process_mu);
    return face;
}

// A face that only has colour bitmaps: it takes a strike, not a char size.
static inline bool ui_fb_is_color_bitmap(FT_Face face) {
    return !FT_IS_SCALABLE(face) && FT_HAS_COLOR(face) && face->num_fixed_sizes > 0 && face->available_sizes;
}

// Selects the smallest strike at least px tall (else the largest) and returns how much to scale
// its pixels and advances by, or 0 on failure.
static inline float ui_fb_select_strike(FT_Face face, float px) {
    int best = 0;
    for (int i = 1; i < face->num_fixed_sizes; i++) {
        float h = (float)face->available_sizes[i].y_ppem / 64.0f;
        float bh = (float)face->available_sizes[best].y_ppem / 64.0f;
        if ((bh < px && h > bh) || (h >= px && h < bh)) best = i;
    }
    if (FT_Select_Size(face, best) != 0 || face->size->metrics.y_ppem == 0) return 0.0f;
    return px * UI_FB_EMOJI_SCALE / (float)face->size->metrics.y_ppem;
}

#endif
