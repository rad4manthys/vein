// HarfBuzz + FreeType + Fontconfig text for ui on Linux (pkg/ui/linux/text_linux.c): TextRuns
// shaped into 32-byte GlyphInst against one R8 2048x2048 atlas in 4 subpixel bins, the same
// instances, clip rects and layout rules metal_mac.m makes with CoreText (single lines centred on
// their rect with an ellipsis when they overflow it, and runs taller than 2.2 lines wrapped at
// 1.0 times the face's line height with no paragraph spacing).
#define _POSIX_C_SOURCE 200809L
#include "ui_linux.h"
#include "../ui_ime.h"
#include "../ui_clips.h"
#if UI_LINUX_HAS_TEXT
UI_LINUX_DEP_LIB("harfbuzz");
UI_LINUX_DEP_LIB("fontconfig");
UI_LINUX_DEP_LIB("freetype");
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fontconfig/fontconfig.h>
#include "fc_linux.h"
#include "fallback_linux.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include <hb.h>
#include <hb-ft.h>
#include "hb_linux.h"

#define FONT_CACHE   96u
// The glyph map is open-addressed; GLYPH_BITS sizes it, a power of two.
#define GLYPH_BITS   14u
#define GLYPH_CAP    (1u << GLYPH_BITS)
#define SHAPE_INIT_CAP 4096u
#define SHAPE_CACHE_SETS       128u
#define SHAPE_CACHE_WAYS       4u
#define SHAPE_CACHE_CAP        (SHAPE_CACHE_SETS * SHAPE_CACHE_WAYS)
#define SHAPE_CACHE_MAX_BYTES  512u
#define SHAPE_CACHE_MAX_GLYPHS 256u
_Static_assert((SHAPE_CACHE_SETS & (SHAPE_CACHE_SETS - 1u)) == 0u, "SHAPE_CACHE_SETS must be power of two");
_Static_assert(SHAPE_CACHE_MAX_GLYPHS <= SHAPE_INIT_CAP, "SHAPE_CACHE_MAX_GLYPHS must fit SHAPE_INIT_CAP");
#define PATH_CAP     1024u
// Largest glyph that fits an empty atlas with its 1 px border under `shelf + dim + 1 < UI_ATLAS_DIM`,
// so an oversized glyph is cached empty instead of triggering an atlas_full reset every frame.
#define GLYPH_MAX_PX        (UI_ATLAS_DIM - 3u)
// Above 128 px, keep one raster per glyph instead of four subpixel bins (matches metal_mac.m).
#define GLYPH_SINGLE_BIN_PX 128u
// Fallback faces take the slots after the last registrable one.
#define FALLBACK_SLOT UI_FACE_SLOTS

// Where a face slot's glyphs come from: a font file and the face inside it.
typedef struct {
    char path[PATH_CAP];
    int  index;
    bool set;
} FaceFile;

// One face at one pixel size. key is (slot << 16) | (pixel size in quarter pixels).
typedef struct {
    uint32_t   key;
    FT_Face    ft;
    hb_font_t *hb;
    float      ascent_px;
    float      descent_px;
    float      line_px;
    float      cap_px;
    // Non-zero for a colour bitmap face: what its strike's pixels and advances are scaled by.
    float      bitmap_scale;
    uint64_t   last_use;
    bool       used;
} SizedFont;

typedef struct {
    uint64_t key;
    uint16_t x, y, w, h;
    int16_t  bx, by;
    bool     color; // x, y name the colour atlas
    bool     used;
} GlyphEntry;

// One shaped glyph: its id in its face (fallback face fb - 1 when fb), its advance and offsets in pixels.
typedef struct {
    uint32_t gid;
    uint32_t cluster;
    float    adv, dx, dy;
    uint16_t fb;
    bool     blank;
} Shaped;

// One cached shaped run: keyed by (font_key, byte_len, bytes[0..byte_len]).
// `buf` holds a single allocation: `glyph_count` `Shaped` records followed by `byte_len` UTF-8 bytes.
typedef struct {
    uint64_t hash;
    uint64_t last_use;
    uint32_t font_key;
    uint32_t byte_len;
    uint32_t glyph_count;
    float    width_px;
    void    *buf;
    bool     used;
} ShapeEntry;

static inline const Shaped *shape_entry_glyphs(const ShapeEntry *e) {
    return (const Shaped *)e->buf;
}

static inline const uint8_t *shape_entry_bytes(const ShapeEntry *e) {
    return (const uint8_t *)e->buf + (size_t)e->glyph_count * sizeof(Shaped);
}

struct UiText {
    FT_Library   ft;
    float        scale;
    FaceFile     faces[UI_FACE_SLOTS];
    SizedFont    fonts[FONT_CACHE];
    uint64_t     clock;
    GlyphEntry   glyphs[GLYPH_CAP];
    uint8_t     *atlas;
    uint32_t     shelf_x, shelf_y, shelf_h;
    uint32_t     dirty_y0, dirty_y1;
    // Set when a glyph did not fit: ui_text_begin_frame starts the atlas over.
    bool         atlas_full;
    // Premultiplied sRGB-encoded RGBA for colour glyphs, made on the first one.
    uint8_t     *color_atlas;
    uint32_t     color_x, color_y, color_h;
    uint32_t     color_dirty_y0, color_dirty_y1;
    hb_buffer_t *buf;
    hb_buffer_t *fallback_buf;
    Shaped      *shaped;
    uint32_t     shaped_cap;
    ShapeEntry   shapes[SHAPE_CACHE_CAP];
};

static float srgb_to_lin(uint8_t c) {
    float s = (float)c / 255.0f;
    return s <= 0.04045f ? s / 12.92f : powf((s + 0.055f) / 1.055f, 2.4f);
}

// The Fontconfig weight of system weight w (0 regular, 1 medium, 2 semibold, 3 bold).
static int fc_weight(uint32_t w) {
    return w == 0 ? FC_WEIGHT_REGULAR : (w == 1 ? FC_WEIGHT_MEDIUM : (w == 2 ? FC_WEIGHT_SEMIBOLD : FC_WEIGHT_BOLD));
}

static bool fc_find_family(const char *name, int weight, bool exact, FaceFile *out) {
    if (!ui_fc_find_family(name, weight, exact,
                           out->path, sizeof(out->path), &out->index, NULL)) {
        return false;
    }
    out->set = true;
    return true;
}

static void forget_glyphs(UiText *t) {
    memset(t->glyphs, 0, sizeof(t->glyphs));
    memset(t->atlas, 0, (size_t)UI_ATLAS_DIM * UI_ATLAS_DIM);
    t->shelf_x = 1; t->shelf_y = 1; t->shelf_h = 0;
    t->dirty_y0 = 0; t->dirty_y1 = UI_ATLAS_DIM;
    if (t->color_atlas) {
        memset(t->color_atlas, 0, (size_t)UI_COLOR_ATLAS_DIM * UI_COLOR_ATLAS_DIM * 4u);
        t->color_dirty_y0 = 0;
        t->color_dirty_y1 = UI_COLOR_ATLAS_DIM;
    } else {
        t->color_dirty_y0 = UI_COLOR_ATLAS_DIM;
        t->color_dirty_y1 = 0;
    }
    t->color_x = 1; t->color_y = 1; t->color_h = 0;
    t->atlas_full = false;
}

static void forget_shapes(UiText *t) {
    for (uint32_t i = 0; i < SHAPE_CACHE_CAP; i++) {
        free(t->shapes[i].buf);
    }
    memset(t->shapes, 0, sizeof(t->shapes));
}

static void drop_font(SizedFont *f) {
    if (f->hb) hb_font_destroy(f->hb);
    if (f->ft) FT_Done_Face(f->ft);
    memset(f, 0, sizeof(*f));
}

UiText *ui_text_create(float scale) {
    UiText *t = calloc(1, sizeof(UiText));
    if (!t) return NULL;
    t->atlas = calloc((size_t)UI_ATLAS_DIM * UI_ATLAS_DIM, 1);
    t->buf = hb_buffer_create();
    t->fallback_buf = hb_buffer_create();
    if (!t->atlas || !hb_buffer_allocation_successful(t->buf) || !hb_buffer_allocation_successful(t->fallback_buf) || FT_Init_FreeType(&t->ft) != 0 || !FcInit()) {
        ui_text_destroy(t);
        return NULL;
    }
    t->scale = (isfinite(scale) && scale >= 0.25f) ? scale : 1.0f;
    for (uint32_t w = 0; w < 4; w++) fc_find_family("sans-serif", fc_weight(w), false, &t->faces[w]);
    fc_find_family("monospace", FC_WEIGHT_REGULAR, false, &t->faces[UI_FACE_MONO]);
    fc_find_family("sans-serif", FC_WEIGHT_LIGHT, false, &t->faces[UI_FACE_LIGHT]);
    fc_find_family("monospace", FC_WEIGHT_REGULAR, false, &t->faces[UI_FACE_TABULAR_MONO]);
    if (!t->faces[0].set) {
        fprintf(stderr, "ui text: Fontconfig found no sans-serif face\n");
        ui_text_destroy(t);
        return NULL;
    }
    forget_glyphs(t);
    return t;
}

void ui_text_destroy(UiText *t) {
    if (!t) return;
    for (uint32_t i = 0; i < FONT_CACHE; i++) {
        if (t->fonts[i].used) drop_font(&t->fonts[i]);
    }
    if (t->buf) hb_buffer_destroy(t->buf);
    if (t->fallback_buf) hb_buffer_destroy(t->fallback_buf);
    if (t->ft) FT_Done_FreeType(t->ft);
    free(t->shaped);
    free(t->atlas);
    free(t->color_atlas);
    forget_shapes(t);
    free(t);
}

void ui_text_set_scale(UiText *t, float scale) {
    if (!t || !isfinite(scale) || scale < 0.25f || scale == t->scale) return;
    // Faces are sized in pixels, and glyphs rasterized at the old scale would draw at the wrong size.
    t->scale = scale;
    for (uint32_t i = 0; i < FONT_CACHE; i++) {
        if (t->fonts[i].used) drop_font(&t->fonts[i]);
    }
    t->atlas_full = true;
    forget_shapes(t);
}

bool ui_text_begin_frame(UiText *t) {
    if (!t || !t->atlas_full) return false;
    forget_glyphs(t);
    return true;
}

bool ui_text_register_face(UiText *t, uint32_t face, const uint8_t *spec, uint64_t spec_len, uint32_t weight) {
    if (!t || face < UI_FACE_USER || face >= UI_FACE_SLOTS || !spec || spec_len == 0 || spec_len >= PATH_CAP) return false;
    if (memchr(spec, 0, (size_t)spec_len) != NULL) return false;
    char name[PATH_CAP];
    memcpy(name, spec, (size_t)spec_len);
    name[spec_len] = 0;
    FaceFile found = { .set = false };
    if (memchr(name, '/', (size_t)spec_len)) {
        // A spec with a slash is a font file; it counts only when FreeType opens a face in it.
        FT_Face probe = NULL;
        if (FT_New_Face(t->ft, name, 0, &probe) == 0) {
            FT_Done_Face(probe);
            snprintf(found.path, sizeof(found.path), "%s", name);
            found.set = true;
        }
    } else {
        int w = fc_weight(weight > 3 ? 3 : weight);
        if (ui_fc_resolve_name(name, w, found.path, sizeof(found.path), &found.index, NULL)) {
            found.set = true;
        }
    }
    // Whatever the slot held before, no glyph or sized face made from it is used again.
    for (uint32_t i = 0; i < FONT_CACHE; i++) {
        if (t->fonts[i].used && (t->fonts[i].key >> 16) == face) drop_font(&t->fonts[i]);
    }
    t->atlas_full = true;
    forget_shapes(t);
    t->faces[face] = found;
    return found.set;
}

// Slot 'slot' at 'size_milli', made on first use and kept in a small LRU; a slot nobody filled
// is the regular sans.
static SizedFont *get_font(UiText *t, uint32_t slot, uint16_t size_milli) {
    // A zero size is the invalid/non-positive sentinel: draw nothing, never clamp up to 6 pt.
    if (!t || size_milli == 0u) return NULL;
    const char *path;
    int index;
    if (slot >= FALLBACK_SLOT) {
        if (slot - FALLBACK_SLOT >= ui_fb_shared()->face_count) return NULL;
        path = ui_fb_shared()->faces[slot - FALLBACK_SLOT].path;
        index = ui_fb_shared()->faces[slot - FALLBACK_SLOT].index;
    } else {
        if (!t->faces[slot].set) slot = 0;
        path = t->faces[slot].path;
        index = t->faces[slot].index;
    }
    float pt = (float)size_milli / 64.0f;
    if (pt < 6.0f) pt = 6.0f;
    float q4 = roundf(pt * t->scale * 4.0f);
    uint32_t px_q4 = q4 < 24.0f ? 24u : (q4 > 65535.0f ? 65535u : (uint32_t)q4);
    uint32_t key = (slot << 16) | px_q4;
    uint32_t free_ix = FONT_CACHE, cold = FONT_CACHE;
    for (uint32_t i = 0; i < FONT_CACHE; i++) {
        SizedFont *f = &t->fonts[i];
        if (f->used && f->key == key) {
            f->last_use = ++t->clock;
            return f;
        }
        if (!f->used) {
            if (free_ix == FONT_CACHE) free_ix = i;
        } else if (cold == FONT_CACHE || f->last_use < t->fonts[cold].last_use) {
            cold = i;
        }
    }
    // Evicting a sized face leaves the atlas alone: a raster stays keyed by slot, size and glyph,
    // and the face made again for that key is the same face.
    SizedFont *f = &t->fonts[free_ix < FONT_CACHE ? free_ix : cold];
    if (f->used) drop_font(f);
    FT_Face face = NULL;
    if (FT_New_Face(t->ft, path, index, &face) != 0) return NULL;
    float bitmap_scale = 0.0f;
    if (ui_fb_is_color_bitmap(face)) {
        bitmap_scale = ui_fb_select_strike(face, (float)px_q4 * 0.25f);
        if (!(bitmap_scale > 0.0f)) {
            FT_Done_Face(face);
            return NULL;
        }
    } else if (FT_Set_Char_Size(face, 0, (FT_F26Dot6)(px_q4 * 16u), 72, 72) != 0) {
        FT_Done_Face(face);
        return NULL;
    }
    hb_font_t *hb = hb_ft_font_create_referenced(face);
    if (!hb) {
        FT_Done_Face(face);
        return NULL;
    }
    f->key = key;
    f->ft = face;
    f->hb = hb;
    f->bitmap_scale = bitmap_scale;
    f->ascent_px = (float)face->size->metrics.ascender / 64.0f;
    f->descent_px = -(float)face->size->metrics.descender / 64.0f;
    f->line_px = fmaxf((float)face->size->metrics.height / 64.0f, f->ascent_px + f->descent_px);
    float cap_px = 0.0f;
    const TT_OS2 *os2 = (const TT_OS2 *)FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
    if (os2 && os2->version >= 2u && os2->version != 0xFFFFu && os2->sCapHeight > 0 && face->units_per_EM > 0u) {
        cap_px = (float)FT_MulFix(os2->sCapHeight, face->size->metrics.y_scale) / 64.0f;
    }
    if (!(cap_px > 0.0f)) {
        FT_UInt h_gid = FT_Get_Char_Index(face, 'H');
        if (h_gid != 0u && FT_Load_Glyph(face, h_gid, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) == 0) {
            if (face->glyph->metrics.horiBearingY > 0) {
                cap_px = (float)face->glyph->metrics.horiBearingY / 64.0f;
            } else if (face->glyph->metrics.height > 0) {
                cap_px = (float)face->glyph->metrics.height / 64.0f;
            }
        }
    }
    f->cap_px = cap_px > 0.0f ? cap_px : 0.0f;
    f->last_use = ++t->clock;
    f->used = true;
    return f;
}

// A colour strike glyph, box-filtered down to the text size into the colour atlas. The strike is
// premultiplied sRGB; the atlas holds what an sRGB texture decodes to premultiplied linear.
static const GlyphEntry *raster_color(UiText *t, SizedFont *f, uint32_t gid, uint64_t key, GlyphEntry *e) {
    FT_Error err = FT_Load_Glyph(f->ft, gid, FT_LOAD_COLOR);
    if (!err && f->ft->glyph->format != FT_GLYPH_FORMAT_BITMAP) err = FT_Render_Glyph(f->ft->glyph, FT_RENDER_MODE_NORMAL);
    const FT_Bitmap *bm = &f->ft->glyph->bitmap;
    float sc = f->bitmap_scale;
    uint32_t gw = err ? 0u : (uint32_t)lrintf((float)bm->width * sc);
    uint32_t gh = err ? 0u : (uint32_t)lrintf((float)bm->rows * sc);
    if (!t->color_atlas) t->color_atlas = calloc((size_t)UI_COLOR_ATLAS_DIM * UI_COLOR_ATLAS_DIM, 4u);
    if (gw == 0 || gh == 0 || gw > UI_COLOR_ATLAS_DIM - 3u || gh > UI_COLOR_ATLAS_DIM - 3u || !t->color_atlas ||
        !bm->buffer || bm->pixel_mode != FT_PIXEL_MODE_BGRA || bm->pitch < 0) {
        *e = (GlyphEntry){ .key = key, .used = true };
        return e;
    }
    uint32_t ax = t->color_x, ay = t->color_y, sh = t->color_h;
    if (ax + gw + 1u >= UI_COLOR_ATLAS_DIM) {
        ax = 1u;
        ay += sh + 1u;
        sh = 0u;
    }
    if (ay + gh + 1u >= UI_COLOR_ATLAS_DIM) {
        t->atlas_full = true;
        return NULL;
    }
    float to_lin[256];
    for (uint32_t v = 0; v < 256u; v++) to_lin[v] = srgb_to_lin((uint8_t)v);
    for (uint32_t y = 0; y < gh; y++) {
        uint32_t y0 = y * bm->rows / gh, y1 = (y + 1u) * bm->rows / gh;
        if (y1 <= y0) y1 = y0 + 1u;
        uint8_t *out = t->color_atlas + ((size_t)(ay + y) * UI_COLOR_ATLAS_DIM + ax) * 4u;
        for (uint32_t x = 0; x < gw; x++) {
            uint32_t x0 = x * bm->width / gw, x1 = (x + 1u) * bm->width / gw;
            if (x1 <= x0) x1 = x0 + 1u;
            float sum[3] = { 0.0f, 0.0f, 0.0f }, alpha = 0.0f;
            for (uint32_t j = y0; j < y1; j++) {
                const uint8_t *p = bm->buffer + (size_t)j * (size_t)bm->pitch + (size_t)x0 * 4u;
                for (uint32_t i = x0; i < x1; i++, p += 4) {
                    if (p[3] == 0u) continue;
                    float a = (float)p[3] / 255.0f;
                    for (uint32_t c = 0; c < 3u; c++) {
                        // BGRA premultiplied: straight sRGB, then linear, weighted by alpha.
                        uint32_t straight = ((uint32_t)p[2u - c] * 255u + p[3] / 2u) / p[3];
                        sum[c] += to_lin[straight > 255u ? 255u : straight] * a;
                    }
                    alpha += a;
                }
            }
            float area = (float)((y1 - y0) * (x1 - x0));
            for (uint32_t c = 0; c < 3u; c++) {
                float l = sum[c] / area;
                float enc = l <= 0.0031308f ? l * 12.92f : 1.055f * powf(l, 1.0f / 2.4f) - 0.055f;
                out[x * 4u + c] = (uint8_t)lrintf(fminf(fmaxf(enc, 0.0f), 1.0f) * 255.0f);
            }
            out[x * 4u + 3u] = (uint8_t)lrintf(fminf(alpha / area, 1.0f) * 255.0f);
        }
    }
    t->color_x = ax + gw + 1u;
    t->color_y = ay;
    t->color_h = gh > sh ? gh : sh;
    if (ay < t->color_dirty_y0) t->color_dirty_y0 = ay;
    if (ay + gh > t->color_dirty_y1) t->color_dirty_y1 = ay + gh;
    *e = (GlyphEntry){
        .key = key,
        .x = (uint16_t)ax, .y = (uint16_t)ay, .w = (uint16_t)gw, .h = (uint16_t)gh,
        .bx = (int16_t)lrintf((float)f->ft->glyph->bitmap_left * sc),
        .by = (int16_t)lrintf((float)f->ft->glyph->bitmap_top * sc),
        .color = true,
        .used = true,
    };
    return e;
}

static const GlyphEntry *raster(UiText *t, SizedFont *f, uint32_t gid, uint32_t subbin) {
    // slot and size 25 bits | glyph 24 | subpixel bin 2.
    uint64_t key = ((uint64_t)f->key << 26) | ((uint64_t)(gid & 0xFFFFFFu) << 2) | (uint64_t)(subbin & 3u);
    uint32_t home = (uint32_t)((key * 0x9E3779B97F4A7C15uLL) >> (64u - GLYPH_BITS));
    uint32_t ix = GLYPH_CAP;
    for (uint32_t probe = 0; probe < 64u; probe++) {
        uint32_t i = (home + probe) & (GLYPH_CAP - 1u);
        if (!t->glyphs[i].used) { ix = i; break; }
        if (t->glyphs[i].key == key) return &t->glyphs[i];
    }
    // 64 occupied probes is a saturated map, not a missing glyph: start over.
    if (ix == GLYPH_CAP) { t->atlas_full = true; return NULL; }
    GlyphEntry *e = &t->glyphs[ix];
    if (f->bitmap_scale > 0.0f) return raster_color(t, f, gid, key, e);

    FT_Vector delta = { (FT_Pos)(subbin * 16u), 0 };
    FT_Set_Transform(f->ft, NULL, &delta);
    FT_Error err = FT_Load_Glyph(f->ft, gid, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT);
    if (!err) err = FT_Render_Glyph(f->ft->glyph, FT_RENDER_MODE_NORMAL);
    FT_Set_Transform(f->ft, NULL, NULL);
    const FT_Bitmap *bm = &f->ft->glyph->bitmap;
    uint32_t gw = err ? 0u : bm->width;
    uint32_t gh = err ? 0u : bm->rows;
    size_t stride = bm->pitch >= 0 ? (size_t)bm->pitch : (size_t)(-(ptrdiff_t)bm->pitch);
    FT_Int bl = err ? 0 : f->ft->glyph->bitmap_left;
    FT_Int bt = err ? 0 : f->ft->glyph->bitmap_top;
    if (gw == 0 || gh == 0 || gw > GLYPH_MAX_PX || gh > GLYPH_MAX_PX ||
        bl < INT16_MIN || bl > INT16_MAX || bt < INT16_MIN || bt > INT16_MAX ||
        !bm->buffer || stride < gw || bm->pixel_mode != FT_PIXEL_MODE_GRAY) {
        // Nothing to draw (a space, a colour bitmap, or larger than the atlas): remember that, so it is not loaded again.
        *e = (GlyphEntry){ .key = key, .used = true };
        return e;
    }
    uint32_t ax = t->shelf_x, ay = t->shelf_y, sh = t->shelf_h;
    if (ax + gw + 1u >= UI_ATLAS_DIM) {
        ax = 1u;
        ay += sh + 1u;
        sh = 0u;
    }
    if (ay + gh + 1u >= UI_ATLAS_DIM) {
        // Never wipe here: glyphs this frame already placed name these texels.
        t->atlas_full = true;
        return NULL;
    }
    for (uint32_t r = 0; r < gh; r++) {
        // A negative pitch is FreeType's bottom-up flow: the buffer holds the last row first, so
        // top row r sits (gh - 1 - r) rows of |pitch| bytes past the buffer, never before it.
        size_t row = (size_t)(bm->pitch >= 0 ? r : gh - 1u - r) * stride;
        memcpy(t->atlas + (size_t)(ay + r) * UI_ATLAS_DIM + ax, bm->buffer + row, gw);
    }
    t->shelf_x = ax + gw + 1u;
    t->shelf_y = ay;
    t->shelf_h = gh > sh ? gh : sh;
    if (ay < t->dirty_y0) t->dirty_y0 = ay;
    if (ay + gh > t->dirty_y1) t->dirty_y1 = ay + gh;
    *e = (GlyphEntry){
        .key = key,
        .x = (uint16_t)ax, .y = (uint16_t)ay, .w = (uint16_t)gw, .h = (uint16_t)gh,
        .bx = (int16_t)bl, .by = (int16_t)bt,
        .used = true,
    };
    return e;
}

static uint64_t hash_shape_key(uint32_t font_key, const uint8_t *s, uint32_t len) {
    uint64_t h = 0xcbf29ce484222325uLL;
    uint64_t hdr = (uint64_t)font_key;
    for (uint32_t b = 0; b < 8u; b++) {
        h = (h ^ ((hdr >> (b * 8u)) & 0xFFuLL)) * 0x00000100000001b3uLL;
    }
    for (uint32_t b = 0; b < 4u; b++) {
        h = (h ^ (((uint64_t)len >> (b * 8u)) & 0xFFuLL)) * 0x00000100000001b3uLL;
    }
    for (uint32_t i = 0; i < len; i++) {
        h = (h ^ (uint64_t)s[i]) * 0x00000100000001b3uLL;
    }
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9uLL;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebuLL;
    return h ^ (h >> 31);
}

// Grows the reusable shaped-glyph scratch buffer to hold at least 'need' glyphs.
// On allocation failure or overflow, keeps the existing buffer and returns its capacity.
static uint32_t ensure_shaped(UiText *t, uint32_t need) {
    if (need <= t->shaped_cap) return need;
    if ((size_t)need > SIZE_MAX / sizeof(Shaped)) return t->shaped_cap;
    uint32_t next = t->shaped_cap ? t->shaped_cap : SHAPE_INIT_CAP;
    while (next < need) {
        if (next > UINT32_MAX / 2u) { next = need; break; }
        next *= 2u;
    }
    if ((size_t)next > SIZE_MAX / sizeof(Shaped)) next = need;
    Shaped *grown = realloc(t->shaped, (size_t)next * sizeof(Shaped));
    if (!grown) return t->shaped_cap;
    t->shaped = grown;
    t->shaped_cap = next;
    return need;
}

// Whether cp only modifies or joins what is before it, so it stays with that face.
static bool fallback_joins(uint32_t cp, uint32_t prev) {
    return prev == 0x200Du || cp == 0x200Du || cp == 0xFE0Eu || cp == 0xFE0Fu || cp == 0x20E3u ||
           (cp >= 0x1F3FBu && cp <= 0x1F3FFu) || (cp >= 0xE0020u && cp <= 0xE007Fu);
}

static uint32_t scalar_end(const uint8_t *s, uint32_t len, uint32_t at) {
    uint32_t end = at + 1u;
    while (end < len && (s[end] & 0xC0u) == 0x80u) end++;
    return end;
}

// Where the stretch that starts at 'at' and draws with fallback face 'fi' ends, so that CJK runs,
// flags and ZWJ sequences are shaped whole.
static uint32_t fallback_stretch(UiText *t, SizedFont *f, const uint8_t *s, uint32_t len, uint32_t at, int fi) {
    (void)t;
    uint32_t end = scalar_end(s, len, at);
    uint32_t prev = ui_utf8_scalar_at(s, len, at);
    while (end < len) {
        uint32_t cp = ui_utf8_scalar_at(s, len, end);
        if (!fallback_joins(cp, prev) &&
            (FT_Get_Char_Index(f->ft, cp) != 0u || ui_fb_shared_face_for(cp) != fi)) break;
        prev = cp;
        end = scalar_end(s, len, end);
    }
    return end;
}

// Shapes 'len' bytes; what 'f' lacks is shaped with the Fontconfig face for it. Answers the glyph
// count and, through width_px, their whole advance, and returns the glyphs in *out_glyphs.
static uint32_t shape(UiText *t, SizedFont *f, uint16_t size_milli, const uint8_t *s, uint32_t len, float *width_px, const Shaped **out_glyphs) {
    if (!s || len == 0u) {
        *width_px = 0.0f;
        *out_glyphs = t->shaped;
        return 0u;
    }
    bool cacheable = len <= SHAPE_CACHE_MAX_BYTES;
    uint64_t key_hash = 0uLL;
    ShapeEntry *victim = NULL;
    if (cacheable) {
        key_hash = hash_shape_key(f->key, s, len);
        ShapeEntry *set = &t->shapes[(key_hash & (SHAPE_CACHE_SETS - 1u)) * SHAPE_CACHE_WAYS];
        for (uint32_t way = 0; way < SHAPE_CACHE_WAYS; way++) {
            if (set[way].used && set[way].hash == key_hash && set[way].font_key == f->key &&
                set[way].byte_len == len &&
                memcmp(shape_entry_bytes(&set[way]), s, (size_t)len) == 0) {
                set[way].last_use = ++t->clock;
                *width_px = set[way].width_px;
                *out_glyphs = set[way].glyph_count > 0u ? shape_entry_glyphs(&set[way]) : t->shaped;
                return set[way].glyph_count;
            }
            if (!set[way].used) {
                if (!victim || victim->used) victim = &set[way];
            } else if (!victim || (victim->used && set[way].last_use < victim->last_use)) {
                victim = &set[way];
            }
        }
    }
    ui_hb_shape_utf8(f->hb, f->ft, t->buf, s, len);
    unsigned int count = 0;
    const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(t->buf, &count);
    const hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(t->buf, &count);
    bool backward = HB_DIRECTION_IS_BACKWARD(hb_buffer_get_direction(t->buf));
    uint32_t n = 0u;
    bool complete = true;
    float w = 0.0f;
    for (uint32_t i = 0; i < count;) {
        Shaped g = {
            .gid = info[i].codepoint, .cluster = info[i].cluster,
            .adv = (float)pos[i].x_advance / 64.0f,
            .dx = (float)pos[i].x_offset / 64.0f, .dy = (float)pos[i].y_offset / 64.0f,
        };
        uint8_t ch = g.cluster < len ? s[g.cluster] : 0u;
        if (ch == '\t' || ch == '\r' || ch == '\n') {
            // Render tabs as a single blank space and suppress CR/LF so they never draw .notdef.
            float adv = 0.0f;
            if (ch == '\t') {
                hb_codepoint_t sg = 0;
                if (hb_font_get_nominal_glyph(f->hb, ' ', &sg)) adv = (float)hb_font_get_glyph_h_advance(f->hb, sg) / 64.0f;
            }
            g = (Shaped){ .cluster = g.cluster, .adv = adv, .blank = true };
        } else if (g.gid == 0 && g.cluster < len) {
            int fi = ui_fb_shared_face_for(ui_utf8_scalar_at(s, len, g.cluster));
            SizedFont *fb = fi >= 0 ? get_font(t, FALLBACK_SLOT + (uint32_t)fi, size_milli) : NULL;
            if (fb) {
                uint32_t from = g.cluster;
                uint32_t to = backward ? scalar_end(s, len, from) : fallback_stretch(t, f, s, len, from, fi);
                fb = get_font(t, FALLBACK_SLOT + (uint32_t)fi, size_milli);
                if (!fb) { complete = false; break; }
                ui_hb_shape_utf8(fb->hb, fb->ft, t->fallback_buf, s + from, to - from);
                unsigned int sub = 0;
                const hb_glyph_info_t *fi_info = hb_buffer_get_glyph_infos(t->fallback_buf, &sub);
                const hb_glyph_position_t *fi_pos = hb_buffer_get_glyph_positions(t->fallback_buf, &sub);
                float scale = fb->bitmap_scale > 0.0f ? fb->bitmap_scale : 1.0f;
                uint32_t room = ensure_shaped(t, n + sub);
                for (uint32_t k = 0; k < sub; k++) {
                    if (n >= room) { complete = false; break; }
                    Shaped a = {
                        .gid = fi_info[k].codepoint, .cluster = from + fi_info[k].cluster,
                        .adv = (float)fi_pos[k].x_advance / 64.0f * scale,
                        .dx = (float)fi_pos[k].x_offset / 64.0f * scale,
                        .dy = (float)fi_pos[k].y_offset / 64.0f * scale,
                        .fb = (uint16_t)(fi + 1),
                        .blank = fi_info[k].codepoint == 0u,
                    };
                    t->shaped[n++] = a;
                    w += a.adv;
                }
                while (i < count && info[i].cluster >= from && info[i].cluster < to) i++;
                continue;
            }
        }
        if (n >= ensure_shaped(t, n + 1u)) { complete = false; break; }
        t->shaped[n++] = g;
        w += g.adv;
        i++;
    }
    *width_px = w;
    if (cacheable && victim && complete && n <= SHAPE_CACHE_MAX_GLYPHS) {
        size_t glyph_bytes = (size_t)n * sizeof(Shaped);
        size_t total = glyph_bytes + (size_t)len;
        void *raw = malloc(total);
        if (raw) {
            if (n > 0u) memcpy(raw, t->shaped, glyph_bytes);
            memcpy((uint8_t *)raw + glyph_bytes, s, (size_t)len);
            free(victim->buf);
            *victim = (ShapeEntry){
                .hash = key_hash, .last_use = ++t->clock,
                .font_key = f->key,
                .byte_len = len, .glyph_count = n, .width_px = w,
                .buf = raw, .used = true,
            };
            *out_glyphs = n > 0u ? shape_entry_glyphs(victim) : t->shaped;
            return n;
        }
    }
    *out_glyphs = t->shaped;
    return n;
}

typedef struct {
    blood_f16x4 color;
    uint32_t    clip_ix;
    GlyphInst  *out;
    uint32_t    n;
    uint32_t    cap;
    // The run's TextRun.shift in pixels and its TextRun.loose: zero for a run at rest.
    float       shift_x, shift_y, loose, zoom, zoom_y;
} Emit;

static void emit_glyph(UiText *t, Emit *em, SizedFont *f, uint32_t gid, float gx, float base_px, float dy) {
    if (em->n >= em->cap || !isfinite(gx) || !isfinite(base_px) || !isfinite(dy)) return;
    bool single_bin = f->bitmap_scale > 0.0f || (f->key & 0xFFFFu) > GLYPH_SINGLE_BIN_PX * 4u;
    float fl = single_bin ? roundf(gx) : floorf(gx);
    uint32_t subbin = single_bin ? 0u : ((uint32_t)floorf((gx - fl) * 4.0f) & 3u);
    const GlyphEntry *e = raster(t, f, gid, subbin);
    if (!e || e->w == 0 || e->h == 0) return;
    float inv = 1.0f / (float)(e->color ? UI_COLOR_ATLAS_DIM : UI_ATLAS_DIM);
    GlyphInst *g = &em->out[em->n++];
    // At rest a glyph is the raster of its quarter-pixel bin on a whole pixel, and its baseline is
    // on a whole pixel. A run in motion is that same raster moved by its shift, between pixels
    // (glyph_fs), plus the share of the rest's rounding it has let go of.
    float snap_y = roundf(base_px - dy);
    g->pos = (blood_f32x2){ fl + (float)e->bx, snap_y - (float)e->by };
    if (em->shift_x != 0.0f || em->shift_y != 0.0f || em->loose != 0.0f) {
        g->pos = (blood_f32x2){
            g->pos[0] + em->shift_x + em->loose * (gx - fl - 0.25f * (float)subbin),
            g->pos[1] + em->shift_y + em->loose * (base_px - dy - snap_y),
        };
    }
    if (em->zoom != 1.0f || em->zoom_y != 1.0f) {
        g->pos = (blood_f32x2){ g->pos[0] * em->zoom, g->pos[1] * em->zoom_y };
    }
    g->color = em->color;
    g->size = (blood_f16x2){ (_Float16)(e->w * em->zoom), (_Float16)(e->h * em->zoom_y) };
    g->uv_pos = (blood_f16x2){ (_Float16)((float)e->x * inv), (_Float16)((float)e->y * inv) };
    g->uv_size = (blood_f16x2){ (_Float16)((float)e->w * inv), (_Float16)((float)e->h * inv) };
    g->clip_ix = em->clip_ix | (e->color ? UI_GLYPH_COLOR : 0u);
}

// Shaped glyphs [i0, i1) from pen x_px on the baseline base_px.
static void emit_range(UiText *t, Emit *em, SizedFont *f, uint16_t size_milli, const Shaped *shaped, uint32_t i0, uint32_t i1, float x_px, float base_px) {
    float pen = x_px;
    for (uint32_t i = i0; i < i1; i++) {
        const Shaped *g = &shaped[i];
        SizedFont *face = g->fb ? get_font(t, FALLBACK_SLOT + g->fb - 1u, size_milli) : f;
        if (!g->blank && face) emit_glyph(t, em, face, g->gid, pen + g->dx, base_px, g->dy);
        pen += g->adv;
    }
}

// Matches ui_text_font_metrics and FontMetrics.{line_h,base} (pkg/ui/text/metrics.blood).
static void norm_line_metrics(const SizedFont *f, float *nat_px, float *nat_base) {
    float desc = f->descent_px > 0.0f ? f->descent_px : 0.0f;
    float sum = f->ascent_px + desc;
    float line = f->line_px > sum ? f->line_px : sum;
    *nat_px = line;
    *nat_base = (line + f->ascent_px - desc) * 0.5f;
}

static void emit_line(UiText *t, Emit *em, SizedFont *f, const uint8_t *s, uint32_t len, const TextRun *tr) {
    float sc = t->scale;
    float box_x = tr->rect[0] * sc, box_w = tr->rect[2] * sc;
    float tw = 0.0f;
    const Shaped *shaped = NULL;
    uint32_t n = shape(t, f, tr->size_milli, s, len, &tw, &shaped);
    uint32_t keep = n;
    uint32_t ell = 0;
    if (tw > (tr->rect[2] + 1.0f) * sc && tr->rect[2] > 20.0f) {
        // Too wide: as many glyphs as fit beside an ellipsis, then the ellipsis.
        float ell_adv = 0.0f;
        ell = FT_Get_Char_Index(f->ft, 0x2026u);
        if (ell && FT_Load_Glyph(f->ft, ell, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) == 0) ell_adv = (float)f->ft->glyph->advance.x / 64.0f;
        float w = 0.0f;
        keep = 0;
        while (keep < n && w + shaped[keep].adv <= box_w - ell_adv) w += shaped[keep++].adv;
        tw = w + ell_adv;
    }
    float ox = box_x;
    uint8_t al = tr->align & 0x03u;
    if (al == 1 && tw < box_w) ox += (box_w - tw) * 0.5f;
    else if (al == 2 && tw < box_w) ox += box_w - tw;
    bool untrimmed = false;
    float pitch_pt = ui_run_line_pitch(tr, &untrimmed);
    float nat_px = 0.0f, nat_base = 0.0f;
    if (untrimmed) norm_line_metrics(f, &nat_px, &nat_base);
    float base;
    if ((tr->align & UI_RUN_TRIM_CAP) != 0u && f->cap_px > 0.0f) {
        base = tr->rect[1] * sc + (tr->rect[3] * sc + f->cap_px) * 0.5f;
    } else if (untrimmed && nat_px > 0.0f && isfinite(nat_px)) {
        float pitch_px = pitch_pt * sc;
        float line_y = tr->rect[1] * sc + (tr->rect[3] * sc - pitch_px) * 0.5f
            + ui_line_inset(pitch_px, nat_px, nat_base);
        base = line_y + nat_base;
    } else {
        base = tr->rect[1] * sc + (tr->rect[3] * sc + f->ascent_px - f->descent_px) * 0.5f;
    }
    emit_range(t, em, f, tr->size_milli, shaped, 0, keep, ox, base);
    if (keep < n && ell) {
        float pen = ox;
        for (uint32_t i = 0; i < keep; i++) pen += shaped[i].adv;
        emit_glyph(t, em, f, ell, pen, base, 0.0f);
    }
}

// A run taller than 2.2 lines: each paragraph wrapped greedily at its spaces.
// Returns the number of lines visited; when em is NULL, counts lines without rasterizing.
static uint32_t emit_wrapped(UiText *t, Emit *em, SizedFont *f, const uint8_t *s, uint32_t len, const TextRun *tr) {
    float sc = t->scale;
    float box_x = tr->rect[0] * sc, box_w = tr->rect[2] * sc;
    float top = tr->rect[1] * sc;
    float bottom = (tr->rect[1] + tr->rect[3]) * sc;
    double rel_bottom = (double)tr->rect[3] * (double)sc + 0.5;
    bool untrimmed = false;
    float pitch_pt = ui_run_line_pitch(tr, &untrimmed);
    bool explicit_pitch = pitch_pt > 0.0f;
    float pitch = explicit_pitch ? pitch_pt * sc : f->line_px;
    float nat_px = 0.0f, nat_base = 0.0f;
    norm_line_metrics(f, &nat_px, &nat_base);
    float inset = untrimmed ? ui_line_inset(pitch, nat_px, nat_base) : 0.0f;
    float base0 = explicit_pitch
        ? (top + inset + nat_base)
        : (tr->rect[1] * sc + pitch - f->descent_px);
    float base = base0;
    uint32_t line_idx = 0u;
    uint32_t p0 = 0;
    while (p0 <= len) {
        if (line_idx == UINT32_MAX || (em && em->n >= em->cap)) return line_idx;
        uint32_t p1 = p0;
        while (p1 < len && s[p1] != '\n' && s[p1] != '\r') p1++;
        float pw = 0.0f;
        const Shaped *shaped = NULL;
        uint32_t n = p1 > p0 ? shape(t, f, tr->size_milli, s + p0, p1 - p0, &pw, &shaped) : 0u;
        uint32_t start = 0;
        do {
            if (line_idx == UINT32_MAX || (em && em->n >= em->cap)) return line_idx;
            if (explicit_pitch) {
                double rel_end = untrimmed
                    ? ((double)line_idx + 1.0) * (double)pitch
                    : (double)line_idx * (double)pitch + (double)nat_px;
                if (!(rel_end <= rel_bottom)) return line_idx;
                base = base0 + (float)line_idx * pitch;
            } else if (base + f->descent_px > bottom + 0.5f) {
                return line_idx;
            }
            float w = 0.0f;
            uint32_t i = start, brk = UINT32_MAX;
            while (i < n) {
                float a = shaped[i].adv;
                bool space = s[p0 + shaped[i].cluster] == ' ';
                if (w + a > box_w && i > start) {
                    // HostText.wrap consumes the first space if none in this run fit.
                    if (space && brk != i - 1u) brk = i;
                    break;
                }
                if (space) brk = i;
                w += a;
                i++;
            }
            uint32_t end = i, next = i;
            if (i < n && brk != UINT32_MAX && brk > start) { end = brk; next = brk + 1; }
            if (em) emit_range(t, em, f, tr->size_milli, shaped, start, end, box_x, base);
            if (!explicit_pitch) base += pitch;
            line_idx++;
            start = next;
        } while (start < n);
        if (p1 >= len) break;
        p0 = p1 + ((s[p1] == '\r' && p1 + 1u < len && s[p1 + 1u] == '\n') ? 2u : 1u);
    }
    return line_idx;
}

uint32_t ui_text_shape(
    UiText *t,
    const TextRun *runs, uint32_t run_count,
    const uint8_t *text_bytes, uint64_t text_len,
    bool overlay,
    GlyphInst *out, uint32_t start, uint32_t cap,
    ClipRect *clips, uint32_t *clip_count, uint32_t clip_cap, uint32_t frame_clips
) {
    return ui_text_shape_band(t, runs, run_count, text_bytes, text_len, overlay,
        out, start, cap, clips, clip_count, clip_cap, frame_clips, -1);
}

static inline bool clip_rect_valid(ClipRect c) {
    return c.rect[2] > 0.0f && c.rect[3] > 0.0f && c.rect[2] < 1e9f && c.rect[3] < 1e9f;
}

uint32_t ui_text_shape_band(
    UiText *t,
    const TextRun *runs, uint32_t run_count,
    const uint8_t *text_bytes, uint64_t text_len,
    bool overlay,
    GlyphInst *out, uint32_t start, uint32_t cap,
    ClipRect *clips, uint32_t *clip_count, uint32_t clip_cap, uint32_t frame_clips,
    int32_t want_band
) {
    if (!t || !runs || !text_bytes || !out || want_band > (int32_t)UI_MAX_DRAW_BAND) return 0;
    Emit em = { .out = out, .n = start, .cap = cap };
    for (uint32_t i = 0; i < run_count; i++) {
        const TextRun *tr = &runs[i];
        if (((tr->align & UI_RUN_OVERLAY) != 0) != overlay) continue;
        if (want_band >= 0 && ui_run_band(tr) != (uint32_t)want_band) continue;
        // size_milli == 0 encodes a non-positive/NaN/Inf point size: draw zero pixels.
        if (tr->size_milli == 0u) continue;
        if (tr->byte_len == 0 || (uint64_t)tr->byte_off + (uint64_t)tr->byte_len > text_len) continue;
        if (!isfinite(tr->rect[0]) || !isfinite(tr->rect[1]) || !isfinite(tr->rect[2]) || !isfinite(tr->rect[3])) continue;
        if (!(tr->rect[2] > 1.0f) || !(tr->rect[3] > 1.0f) || tr->rgba[3] == 0) continue;

        // A run in motion is drawn TextRun.shift points from its rect.
        float shift_x = isfinite(tr->shift[0]) ? tr->shift[0] : 0.0f;
        float shift_y = isfinite(tr->shift[1]) ? tr->shift[1] : 0.0f;
        em.shift_x = shift_x * t->scale;
        em.shift_y = shift_y * t->scale;
        em.loose = isfinite(tr->loose) ? fminf(fmaxf(tr->loose, 0.0f), 1.0f) : 0.0f;

        bool clip_indexed = (tr->align & UI_RUN_CLIP_INDEX) != 0u;
        bool banded = (tr->align & (UI_RUN_BANDED | UI_RUN_CLIP_INDEX)) == (UI_RUN_BANDED | UI_RUN_CLIP_INDEX);
        ClipRect ref_clip = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
        bool has_ref = false;
        bool has_clip = false;
        float parent_y = 0.0f, parent_h = 0.0f;
        bool trim_cap = (tr->align & UI_RUN_TRIM_CAP) != 0u;
        bool untrimmed = false;
        float pitch_pt = ui_run_line_pitch(tr, &untrimmed);
        // Untrimmed pitched runs can shift outside tr->rect (including zero-cap_px fonts with
        // UI_RUN_TRIM_CAP), so defer vertical culling until font metrics are loaded.
        bool defer_vclip = untrimmed && pitch_pt > 0.0f;
        // Glyphs are clipped to the run's rect, where it is drawn, cut by its clip when it has one.
        float box_y = tr->rect[1] + shift_y, box_h = tr->rect[3];
        float cx = tr->rect[0] + shift_x, cy = box_y, cw = tr->rect[2], ch = box_h;
        if (clip_indexed) {
            uint32_t ref_ix = 0u;
            memcpy(&ref_ix, &tr->clip, sizeof(ref_ix));
            if (!(banded && ref_ix == UI_NO_CLIP)) {
                if (!clips || ref_ix >= frame_clips || ref_ix >= clip_cap) continue;
                ref_clip = clips[ref_ix];
                if (!isfinite(ref_clip.rect[0]) || !isfinite(ref_clip.rect[1]) ||
                    !isfinite(ref_clip.rect[2]) || !isfinite(ref_clip.rect[3])) continue;
                if (ref_clip.rect[0] != 0.0f || ref_clip.rect[1] != 0.0f || ref_clip.rect[2] != 0.0f || ref_clip.rect[3] != 0.0f) {
                    float x0 = fmaxf(cx, ref_clip.rect[0]), y0 = fmaxf(cy, ref_clip.rect[1]);
                    float x1 = fminf(cx + cw, ref_clip.rect[0] + ref_clip.rect[2]), y1 = fminf(cy + ch, ref_clip.rect[1] + ref_clip.rect[3]);
                    cx = x0; cy = y0; cw = fmaxf(0.0f, x1 - x0); ch = fmaxf(0.0f, y1 - y0);
                    has_ref = true;
                    has_clip = true;
                    parent_y = ref_clip.rect[1];
                    parent_h = ref_clip.rect[3];
                }
            }
        } else if (tr->clip[0] != 0.0f || tr->clip[1] != 0.0f || tr->clip[2] != 0.0f || tr->clip[3] != 0.0f) {
            if (!isfinite(tr->clip[0]) || !isfinite(tr->clip[1]) ||
                !isfinite(tr->clip[2]) || !isfinite(tr->clip[3])) continue;
            float x0 = fmaxf(cx, tr->clip[0]), y0 = fmaxf(cy, tr->clip[1]);
            float x1 = fminf(cx + cw, tr->clip[0] + tr->clip[2]), y1 = fminf(cy + ch, tr->clip[1] + tr->clip[3]);
            cx = x0; cy = y0; cw = fmaxf(0.0f, x1 - x0); ch = fmaxf(0.0f, y1 - y0);
            has_clip = true;
            parent_y = tr->clip[1];
            parent_h = tr->clip[3];
        }
        if (!isfinite(cx) || !isfinite(cy) || !isfinite(box_y) || !(cw > 0.5f) ||
            (!defer_vclip && !(ch > 0.5f)) || (has_clip && !(parent_h > 0.5f))) continue;
        // Every text run requires a clip slot; fail closed (drop) when the clip table is full.
        if (!clips || !clip_count || *clip_count >= clip_cap) continue;
        if (defer_vclip && em.n >= em.cap) continue;
        SizedFont *f = get_font(t, tr->face, tr->size_milli);
        if (!f) continue;
        const uint8_t *s = text_bytes + tr->byte_off;
        em.zoom = ui_run_scale(tr);
        em.zoom_y = ui_run_scale_y(tr, em.zoom);
        TextRun natural;
        if (em.zoom != 1.0f || em.zoom_y != 1.0f) {
            natural = ui_natural_run_xy(tr, em.zoom, em.zoom_y);
            tr = &natural;
            em.loose = 1.0f;
            em.shift_x /= em.zoom;
            em.shift_y /= em.zoom_y;
        }
        float size_pt = (float)tr->size_milli / 64.0f;
        bool wrapped = !trim_cap && tr->rect[3] > size_pt * 2.2f;
        bool has_fade_rect = clip_indexed
            ? (has_ref && ref_clip.rect[2] > 0.0f && ref_clip.rect[3] > 0.0f)
            : (tr->clip[2] > 0.0f && tr->clip[3] > 0.0f);
        bool has_fade_y = isfinite(tr->fade_y) && tr->fade_y > 0.0f && has_fade_rect;
        bool single_pass_wrap = false, have_span = false;
        float nat_px = 0.0f, pitch_px = 0.0f;
        double top_inset = 0.0, ly0 = 0.0;
        if (defer_vclip) {
            float sc = t->scale;
            if (!isfinite(sc) || !(sc > 0.0f)) continue;
            float nat_base = 0.0f;
            norm_line_metrics(f, &nat_px, &nat_base);
            pitch_px = pitch_pt * sc;
            have_span = nat_px > 0.0f && isfinite(nat_px);
            double ly1 = 0.0;
            if (wrapped) {
                if (!have_span && !(ch > 0.5f)) continue;
                top_inset = (double)(tr->rect[1] * sc) +
                    (double)ui_line_inset(pitch_px, nat_px, nat_base);
                ly0 = top_inset / (double)sc;
                // (double)float * (double)float is exact, so rel_bottom matches emit_wrapped.
                double rel_bottom = (double)tr->rect[3] * (double)sc + 0.5;
                if (isfinite(rel_bottom) && isfinite(pitch_px) && pitch_px > 0.0f) {
                    double ml = floor(rel_bottom / (double)pitch_px);
                    if ((ml + 1.0) * (double)pitch_px <= rel_bottom) ml += 1.0;
                    if (ml * (double)pitch_px > rel_bottom) ml -= 1.0;
                    if (!(ml >= 1.0)) continue;
                    double max_d = fmin(ml, (double)UINT32_MAX);
                    double ply1 = (top_inset + (max_d - 1.0) * (double)pitch_px +
                                   (double)nat_px) / (double)sc;
                    float uby = box_y, ubh = box_h, ucy = 0.0f, uch = 0.0f;
                    bool upper_ok = ui_apply_run_vspan(&uby, &ubh, ly0, ply1, have_span,
                        em.zoom_y, shift_y, has_clip, parent_y, parent_h, &ucy, &uch);
                    if (has_clip && have_span && !upper_ok) continue;
                    // Skip the NULL pre-pass when drawn=1 is already visible and the upper bound
                    // fits < 1e9; ly1 is monotone in drawn, so only bottom-overhang runs pre-count.
                    if (upper_ok && cw < 1e9f && (has_fade_y ? parent_h : uch) < 1e9f) {
                        double d1_ly1 = (top_inset + (double)nat_px) / (double)sc;
                        float dby = box_y, dbh = box_h, dcy = 0.0f, dch = 0.0f;
                        if (ui_apply_run_vspan(&dby, &dbh, ly0, d1_ly1, have_span, em.zoom_y,
                                               shift_y, has_clip, parent_y, parent_h, &dcy, &dch)) {
                            cy = dcy;
                            ch = dch;
                            single_pass_wrap = true;
                        }
                    }
                }
                if (!single_pass_wrap) {
                    uint32_t drawn = emit_wrapped(t, NULL, f, s, tr->byte_len, tr);
                    if (drawn == 0u) continue;
                    ly1 = (top_inset + (double)(drawn - 1u) * (double)pitch_px +
                           (double)nat_px) / (double)sc;
                }
            } else {
                have_span = have_span && !(trim_cap && f->cap_px > 0.0f);
                if (have_span) {
                    float line_y = tr->rect[1] * sc + (tr->rect[3] * sc - pitch_px) * 0.5f
                        + ui_line_inset(pitch_px, nat_px, nat_base);
                    ly0 = (double)line_y / (double)sc;
                    ly1 = ((double)line_y + (double)nat_px) / (double)sc;
                }
            }
            if (!single_pass_wrap &&
                !ui_apply_run_vspan(&box_y, &box_h, ly0, ly1, have_span, em.zoom_y, shift_y,
                                    has_clip, parent_y, parent_h, &cy, &ch)) continue;
        }
        uint32_t slot = *clip_count;
        uint32_t clip_ix = slot;
        if (has_fade_y) {
            uint32_t feather = (uint32_t)lrintf(fminf(255.0f, tr->fade_y) * 64.0f) & 0x3FFFu;
            clip_ix |= feather << 16;
        }
        float clip_y = has_fade_y ? parent_y : cy;
        float clip_h = has_fade_y ? parent_h : ch;
        ClipRect want_clip = has_ref
            ? ui_clip_intersect_aabb(ref_clip, cx, clip_y, cw, clip_h)
            : (ClipRect){
                .rect = { cx, clip_y, cw, clip_h },
                .radii = { 0.0f, 0.0f, 0.0f, 0.0f },
            };
        if (defer_vclip && !clip_rect_valid(want_clip)) continue;
        uint32_t pol = (tr->align & UI_RUN_ON_LIGHT) ? 1u : ((tr->align & UI_RUN_ON_DARK) ? 2u : 0u);
        em.clip_ix = clip_ix | (pol << 30);
        float a = (float)tr->rgba[3] / 255.0f;
        em.color = (blood_f16x4){
            (_Float16)(srgb_to_lin(tr->rgba[0]) * a), (_Float16)(srgb_to_lin(tr->rgba[1]) * a),
            (_Float16)(srgb_to_lin(tr->rgba[2]) * a), (_Float16)a,
        };
        uint32_t g_start = em.n;
        uint32_t drawn = 0u;
        if (wrapped) drawn = emit_wrapped(t, &em, f, s, tr->byte_len, tr);
        else emit_line(t, &em, f, s, tr->byte_len, tr);
        if (defer_vclip && em.n == g_start) continue;
        if (single_pass_wrap && drawn != 1u) {
            double ly1 = drawn > 0u
                ? (top_inset + (double)(drawn - 1u) * (double)pitch_px +
                   (double)nat_px) / (double)t->scale
                : 0.0;
            if (drawn == 0u ||
                !ui_apply_run_vspan(&box_y, &box_h, ly0, ly1, have_span, em.zoom_y, shift_y,
                                    has_clip, parent_y, parent_h, &cy, &ch)) {
                em.n = g_start;
                continue;
            }
            if (!has_fade_y) {
                want_clip = has_ref
                    ? ui_clip_intersect_aabb(ref_clip, cx, cy, cw, ch)
                    : (ClipRect){
                        .rect = { cx, cy, cw, ch },
                        .radii = { 0.0f, 0.0f, 0.0f, 0.0f },
                    };
                if (!clip_rect_valid(want_clip)) { em.n = g_start; continue; }
            }
        }
        clips[slot] = want_clip;
        (*clip_count)++;
    }
    return em.n - start;
}

bool ui_text_take_dirty(UiText *t, uint32_t *y0, uint32_t *y1) {
    if (!t || t->dirty_y1 <= t->dirty_y0) return false;
    *y0 = t->dirty_y0;
    *y1 = t->dirty_y1 > UI_ATLAS_DIM ? UI_ATLAS_DIM : t->dirty_y1;
    t->dirty_y0 = UI_ATLAS_DIM;
    t->dirty_y1 = 0;
    return true;
}

const uint8_t *ui_text_atlas(const UiText *t) {
    return t ? t->atlas : NULL;
}

bool ui_text_take_color_dirty(UiText *t, uint32_t *y0, uint32_t *y1) {
    if (!t || !t->color_atlas || t->color_dirty_y1 <= t->color_dirty_y0) return false;
    *y0 = t->color_dirty_y0;
    *y1 = t->color_dirty_y1 > UI_COLOR_ATLAS_DIM ? UI_COLOR_ATLAS_DIM : t->color_dirty_y1;
    t->color_dirty_y0 = UI_COLOR_ATLAS_DIM;
    t->color_dirty_y1 = 0;
    return true;
}

const uint8_t *ui_text_color_atlas(const UiText *t) {
    return t ? t->color_atlas : NULL;
}

// Matches ui.engine.size_pt_to_milli in pkg/ui/gpu/abi.blood for finite sizes; invalid/non-finite sizes return 0.
static uint16_t ft_size_milli(float size_pt) {
    if (!(size_pt > 0.0f) || !isfinite(size_pt)) return 0u;
    if (size_pt >= 1023.984375f) return 65535u;
    long long sm = llround((double)size_pt * 64.0);
    if (sm < 1) sm = 1;
    return (uint16_t)sm;
}

bool ui_text_font_metrics(UiText *t, float size_pt, uint32_t face, float out[4]) {
    if (!t || !out) return false;
    uint16_t sm = ft_size_milli(size_pt);
    if (sm == 0u) return false;
    // Clamp out-of-range face slots to 0 so face == UI_FACE_SLOTS never selects FALLBACK_SLOT.
    uint32_t slot = face < UI_FACE_SLOTS ? face : 0u;
    SizedFont *f = get_font(t, slot, sm);
    if (!f) return false;
    float sc = (isfinite(t->scale) && t->scale > 0.0f) ? t->scale : 1.0f;
    float asc = f->ascent_px / sc;
    float desc = fmaxf(f->descent_px / sc, 0.0f);
    float line = fmaxf(f->line_px / sc, asc + desc);
    float lead = fmaxf(line - asc - desc, 0.0f);
    float cap = fmaxf(f->cap_px / sc, 0.0f);
    if (!isfinite(asc) || !(asc > 0.0f) || !isfinite(desc) || !isfinite(lead) || !isfinite(cap)) {
        return false;
    }
    out[0] = asc;
    out[1] = desc;
    out[2] = lead;
    out[3] = cap;
    return true;
}

// A face a terminal can use: spaced dual, mono or charcell, with all of printable ASCII (icon
// fonts stop at letters and digits; emoji and sign-writing fonts lack even those). A face with no
// spacing is proportional.
static bool fc_is_terminal_face(FcPattern *p) {
    int spacing = FC_PROPORTIONAL;
    FcCharSet *cs = NULL;
    if (FcPatternGetInteger(p, FC_SPACING, 0, &spacing) != FcResultMatch || spacing < FC_DUAL) return false;
    if (FcPatternGetCharSet(p, FC_CHARSET, 0, &cs) != FcResultMatch || !cs) return false;
    for (FcChar32 c = 0x20; c <= 0x7e; c++) {
        if (!FcCharSetHasChar(cs, c)) return false;
    }
    return true;
}

static bool has_line(const uint8_t *out, size_t used, const char *name, size_t len) {
    for (size_t at = 0; at < used;) {
        size_t end = at;
        while (out[end] != '\n') end++;
        if (end - at == len && memcmp(out + at, name, len) == 0) return true;
        at = end + 1u;
    }
    return false;
}

// The installed monospace families for a font picker, one English family name per line, unsorted.
// Returns the bytes written; 0 when the lookup fails or nothing qualifies. Names that do not fit
// are left out.
uint64_t blood_linux_monospace_families(uint8_t *out, uint64_t cap) {
    if (!out || cap == 0u) return 0;
    // Sees fonts installed since this process started.
    if (!FcInitBringUptoDate()) return 0;
    FcPattern *pat = FcPatternBuild(NULL, FC_SCALABLE, FcTypeBool, FcTrue, (char *)NULL);
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, FC_FAMILYLANG, FC_SPACING, FC_CHARSET, (char *)NULL);
    FcFontSet *set = pat && os ? FcFontList(NULL, pat, os) : NULL;
    size_t used = 0;
    for (int i = 0; set && i < set->nfont; i++) {
        FcPattern *p = set->fonts[i];
        if (!fc_is_terminal_face(p)) continue;
        int english = 0;
        FcChar8 *lang = NULL;
        for (int j = 0; FcPatternGetString(p, FC_FAMILYLANG, j, &lang) == FcResultMatch; j++) {
            if (strcmp((const char *)lang, "en") == 0) { english = j; break; }
        }
        FcChar8 *family = NULL;
        if (FcPatternGetString(p, FC_FAMILY, english, &family) != FcResultMatch || !family) continue;
        const char *name = (const char *)family;
        size_t len = strlen(name);
        if (len == 0u || memchr(name, '\n', len) || len >= cap - used || has_line(out, used, name, len)) continue;
        memcpy(out + used, name, len);
        out[used + len] = '\n';
        used += len + 1u;
    }
    if (set) FcFontSetDestroy(set);
    if (os) FcObjectSetDestroy(os);
    if (pat) FcPatternDestroy(pat);
    return used;
}

typedef struct { uint64_t mask; } WeightMask;

// Bit i of the mask is the i-th of thin, extralight, light, semilight, regular, medium,
// semibold, bold, extrabold, black.
static void mark_weight(int weight, void *ctx) {
    static const int steps[10] = { 0, 40, 50, 55, 80, 100, 180, 200, 205, 210 };
    int best = 0;
    for (int i = 1; i < 10; i++) {
        if (abs(weight - steps[i]) < abs(weight - steps[best])) best = i;
    }
    ((WeightMask *)ctx)->mask |= (uint64_t)1 << best;
}

// The upright weights 'family' has installed; 0 when it names no family (a PostScript name).
uint64_t blood_linux_family_weights(const uint8_t *family, uint64_t len) {
    char name[256];
    if (!family || len == 0u || len >= sizeof(name) || !FcInit()) return 0;
    memcpy(name, family, (size_t)len);
    name[len] = 0;
    if (!ui_fc_real_family(name, sizeof(name))) return 0;
    WeightMask found = { 0 };
    ui_fc_each_weight(name, mark_weight, &found);
    return found.mask;
}

#else
#include <errno.h>

uint64_t blood_linux_family_weights(const uint8_t *family, uint64_t len) {
    (void)family; (void)len;
    return 0;
}

uint64_t blood_linux_monospace_families(uint8_t *out, uint64_t cap) {
    (void)out; (void)cap;
    return 0;
}

UiText *ui_text_create(float scale) {
    (void)scale;
    errno = ENOSYS;
    return NULL;
}

void ui_text_destroy(UiText *t) {
    (void)t;
}

void ui_text_set_scale(UiText *t, float scale) {
    (void)t; (void)scale;
}

bool ui_text_begin_frame(UiText *t) {
    (void)t;
    return false;
}

bool ui_text_register_face(UiText *t, uint32_t face, const uint8_t *spec, uint64_t spec_len, uint32_t weight) {
    (void)t; (void)face; (void)spec; (void)spec_len; (void)weight;
    errno = ENOSYS;
    return false;
}

uint32_t ui_text_shape(
    UiText *t,
    const TextRun *runs, uint32_t run_count,
    const uint8_t *text_bytes, uint64_t text_len,
    bool overlay,
    GlyphInst *out, uint32_t start, uint32_t cap,
    ClipRect *clips, uint32_t *clip_count, uint32_t clip_cap, uint32_t frame_clips
) {
    return ui_text_shape_band(t, runs, run_count, text_bytes, text_len, overlay,
        out, start, cap, clips, clip_count, clip_cap, frame_clips, -1);
}

uint32_t ui_text_shape_band(
    UiText *t,
    const TextRun *runs, uint32_t run_count,
    const uint8_t *text_bytes, uint64_t text_len,
    bool overlay,
    GlyphInst *out, uint32_t start, uint32_t cap,
    ClipRect *clips, uint32_t *clip_count, uint32_t clip_cap, uint32_t frame_clips,
    int32_t want_band
) {
    (void)t; (void)runs; (void)run_count; (void)text_bytes; (void)text_len;
    (void)overlay; (void)out; (void)start; (void)cap;
    (void)clips; (void)clip_count; (void)clip_cap; (void)frame_clips; (void)want_band;
    errno = ENOSYS;
    return 0;
}

bool ui_text_take_dirty(UiText *t, uint32_t *y0, uint32_t *y1) {
    (void)t; (void)y0; (void)y1;
    errno = ENOSYS;
    return false;
}

bool ui_text_take_color_dirty(UiText *t, uint32_t *y0, uint32_t *y1) {
    (void)t; (void)y0; (void)y1;
    errno = ENOSYS;
    return false;
}

const uint8_t *ui_text_color_atlas(const UiText *t) {
    (void)t;
    errno = ENOSYS;
    return NULL;
}

const uint8_t *ui_text_atlas(const UiText *t) {
    (void)t;
    errno = ENOSYS;
    return NULL;
}

bool ui_text_font_metrics(UiText *t, float size_pt, uint32_t face, float out[4]) {
    (void)t; (void)size_pt; (void)face; (void)out;
    errno = ENOSYS;
    return false;
}
#endif
