// Fallback selection and cache bound, built and run by linux_fallback_tests.blood.
// Exit status: 0, or the number of the case that failed.
#include <stdio.h>
#include <stdlib.h>
#define UI_FB_TEST 1
#define UI_FB_RESOLVE test_resolve
#include "fallback_linux.h"

static bool stubbed;

static int16_t test_resolve(UiFallback *fb, uint32_t cp) {
    if (!stubbed) return ui_fb_resolve(fb, cp);
    fb->queries++;
    return (int16_t)(cp % UI_FB_FACES);
}

static const struct {
    uint32_t cp;
    bool found, color;
} k_cases[] = {
    { 0x4F60u, true, false },    // CJK
    { 0xAC00u, true, false },    // Hangul
    { 0x23FBu, true, false },    // power symbol
    { 0x2318u, true, false },    // command key
    { 0x2699u, true, false },    // gear: text presentation stays monochrome
    { 0xF07Bu, true, false },    // Nerd Font folder
    { 0x1F600u, true, true },    // emoji
    { 0x2705u, true, true },     // BMP emoji presentation
    { 0x10FFFDu, false, false }, // no font has it
    { 0x0009u, false, false },   // controls are never looked up
};

static const struct {
    uint32_t cp;
    bool color;
    int same_as; // the row whose face must be reused without a lookup, or -1
} k_reuse[] = {
    { 0x4F60u, false, -1 },  // CJK loads a text face
    { 0x597Du, false, 0 },   // more CJK: same face, no lookup
    { 0x1F600u, true, -1 },  // emoji never comes from the text face
    { 0x1F680u, true, 2 },   // more emoji: the emoji face, no lookup
    { 0x2699u, false, -1 },  // a text symbol the emoji face also has stays monochrome
    { 0x4E16u, false, 0 },
};

int main(void) {
    UiFallback *fb = calloc(1, sizeof(*fb));
    FT_Library ft;
    if (!fb || !FcInit() || FT_Init_FreeType(&ft) != 0) return 100;
    int n = (int)(sizeof(k_cases) / sizeof(k_cases[0]));
    for (int i = 0; i < n; i++) {
        int got = ui_fb_face_for(fb, k_cases[i].cp);
        if ((got >= 0) != k_cases[i].found) return i + 1;
        uint32_t asked = fb->queries;
        if (ui_fb_face_for(fb, k_cases[i].cp) != got || fb->queries != asked) return i + 1; // cached
        if (got < 0) continue;
        FT_Face face;
        if (FT_New_Face(ft, fb->faces[got].path, fb->faces[got].index, &face) != 0) return i + 1;
        bool ok = FT_Get_Char_Index(face, k_cases[i].cp) != 0u && (FT_HAS_COLOR(face) != 0) == k_cases[i].color;
        FT_Done_Face(face);
        if (!ok) {
            fprintf(stderr, "U+%04X drew from %s\n", (unsigned)k_cases[i].cp, fb->faces[got].path);
            return i + 1;
        }
    }

    // "family:italic" answers with a slanted face of that family, or not at all.
    char path[UI_FB_PATH];
    for (int i = 0; i < 2; i++) {
        int index = 0;
        FT_Face face;
        if (!ui_fc_resolve_name(i ? "monospace:bold-italic" : "monospace:italic", FC_WEIGHT_REGULAR,
                                path, sizeof(path), &index, NULL) ||
            FT_New_Face(ft, path, index, &face) != 0) return 120 + i;
        bool ok = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0 &&
                  ((face->style_flags & FT_STYLE_FLAG_BOLD) != 0) == (i == 1);
        FT_Done_Face(face);
        if (!ok) return 120 + i;
    }
    if (ui_fc_resolve_name("No Such Family:italic", FC_WEIGHT_REGULAR, path, sizeof(path), NULL, NULL)) return 122;

    // A loaded face answers for what it covers without asking Fontconfig, and colourness decides:
    // the rows run in order on one fresh state, so each depends on the faces the rows above loaded.
    ui_fb_clear(fb);
    int faces[sizeof(k_reuse) / sizeof(k_reuse[0])];
    for (int i = 0; i < (int)(sizeof(k_reuse) / sizeof(k_reuse[0])); i++) {
        uint32_t before = fb->queries;
        faces[i] = ui_fb_face_for(fb, k_reuse[i].cp);
        if (faces[i] < 0 || fb->faces[faces[i]].color != k_reuse[i].color) return 110 + i;
        int same = k_reuse[i].same_as;
        if (same >= 0 && (faces[i] != faces[same] || fb->queries != before)) return 110 + i;
    }

    // Far more codepoints than the cache holds: it stays at its size and keeps the recent ones.
    stubbed = true;
    uint32_t last = 0x20000u + UI_FB_SETS * UI_FB_WAYS * 4u;
    for (uint32_t cp = 0x20000u; cp <= last; cp++) {
        if (ui_fb_face_for(fb, cp) != (int)(cp % UI_FB_FACES)) return 101;
    }
    uint32_t used = 0;
    for (uint32_t i = 0; i < UI_FB_SETS * UI_FB_WAYS; i++) used += fb->entries[i].used;
    if (used > UI_FB_SETS * UI_FB_WAYS || sizeof(fb->entries) / sizeof(fb->entries[0]) != 4096u) return 102;
    uint32_t asked = fb->queries;
    (void)ui_fb_face_for(fb, last);
    if (fb->queries != asked) return 103;
    (void)ui_fb_face_for(fb, 0x20000u); // evicted long ago
    if (fb->queries != asked + 1u) return 104;
    if (fb->face_count > UI_FB_FACES) return 105;
    ui_fb_clear(fb);
    free(fb);
    FT_Done_FreeType(ft);
    return 0;
}
