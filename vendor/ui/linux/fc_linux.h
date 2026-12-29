// Shared Fontconfig face lookup for text_linux.c and wgpu_linux.c (header-only so wgpu_linux.c
// need not link text_linux.c).
#ifndef BLOOD_UI_FC_LINUX_H
#define BLOOD_UI_FC_LINUX_H

#include <fontconfig/fontconfig.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static inline bool ui_fc_name_matches(FcPattern *m, const char *object, const char *want) {
    FcChar8 *got = NULL;
    for (int i = 0; FcPatternGetString(m, object, i, &got) == FcResultMatch; i++) {
        if (got && strcasecmp((const char *)got, want) == 0) return true;
    }
    return false;
}

static inline bool ui_fc_is_variable(FcPattern *m) {
#ifdef FC_VARIABLE
    FcBool is_var = FcFalse;
    if (FcPatternGetBool(m, FC_VARIABLE, 0, &is_var) == FcResultMatch && is_var == FcTrue)
        return true;
#else
    (void)m;
#endif
    return false;
}

// Rejects negative FC_INDEX (such as variable-master instance id 0x8000) because FT_New_Face
// treats negative indices as format probes rather than loadable faces.
static inline bool ui_fc_copy_file(
    FcPattern *m, char *path, size_t cap, int *index_out, size_t *len_out
) {
    FcChar8 *file = NULL;
    int face_ix = 0;
    if (FcPatternGetString(m, FC_FILE, 0, &file) != FcResultMatch || !file) return false;
    if (FcPatternGetInteger(m, FC_INDEX, 0, &face_ix) != FcResultMatch) face_ix = 0;
    if (face_ix < 0) return false;
    int nw = snprintf(path, cap, "%s", (const char *)file);
    if (nw <= 0 || (size_t)nw >= cap) return false;
    if (index_out) *index_out = face_ix;
    if (len_out) *len_out = (size_t)nw;
    return true;
}

// Matches a family at 'weight'; 'exact' requires FC_FAMILY to equal 'name'.
static inline bool ui_fc_find_family(
    const char *name, int weight, bool exact,
    char *path, size_t cap, int *index_out, size_t *len_out
) {
    FcPattern *pat = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, (const FcChar8 *)name,
                                    FC_WEIGHT, FcTypeInteger, weight, (char *)NULL);
    if (!pat) return false;
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    bool ok = res == FcResultMatch && m != NULL &&
              (!exact || ui_fc_name_matches(m, FC_FAMILY, name)) &&
              ui_fc_copy_file(m, path, cap, index_out, len_out);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(pat);
    return ok;
}

// Omits FcConfigSubstitute(..., FcMatchPattern) so pattern rules cannot inject a default FC_FAMILY
// that outranks FC_POSTSCRIPT_NAME, while keeping FcDefaultSubstitute + FcFontMatch ranking
// (FC_FONTVERSION, FC_VARIABLE=false, FC_ORDER). Rejects FC_VARIABLE=true masters even
// when no static face shares the name.
static inline bool ui_fc_find_postscript(
    const char *name, char *path, size_t cap, int *index_out, size_t *len_out
) {
    FcPattern *pat = FcPatternBuild(NULL, FC_POSTSCRIPT_NAME, FcTypeString, (const FcChar8 *)name,
                                    (char *)NULL);
    if (!pat) return false;
#ifdef FC_VARIABLE
    if (!FcPatternAddBool(pat, FC_VARIABLE, FcFalse)) {
        FcPatternDestroy(pat);
        return false;
    }
#endif
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    bool ok = res == FcResultMatch && m != NULL &&
              ui_fc_name_matches(m, FC_POSTSCRIPT_NAME, name) &&
              !ui_fc_is_variable(m) &&
              ui_fc_copy_file(m, path, cap, index_out, len_out);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(pat);
    return ok;
}

// The italic or oblique face of 'family' nearest 'want'. Fontconfig always answers something,
// so only a static face of that very family, slanted and at least 'floor' heavy, is accepted.
static inline bool ui_fc_find_italic(
    const char *family, int want, int floor, char *path, size_t cap, int *index_out, size_t *len_out
) {
    FcPattern *pat = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, (const FcChar8 *)family,
                                    FC_SLANT, FcTypeInteger, FC_SLANT_ITALIC,
                                    FC_WEIGHT, FcTypeInteger, want,
                                    (char *)NULL);
    if (!pat) return false;
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    int slant = FC_SLANT_ROMAN, weight = FC_WEIGHT_REGULAR;
    bool ok = res == FcResultMatch && m != NULL && ui_fc_name_matches(m, FC_FAMILY, family) &&
              FcPatternGetInteger(m, FC_SLANT, 0, &slant) == FcResultMatch && slant > FC_SLANT_ROMAN &&
              (floor <= 0 || (FcPatternGetInteger(m, FC_WEIGHT, 0, &weight) == FcResultMatch &&
                              weight >= floor)) &&
              !ui_fc_is_variable(m) && ui_fc_copy_file(m, path, cap, index_out, len_out);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(pat);
    return ok;
}

// Replaces a "monospace" alias in 'family' with the family it resolves to.
static inline bool ui_fc_real_family(char *family, size_t cap) {
    if (strcasecmp(family, "monospace") != 0) return true;
    FcPattern *pat = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, (const FcChar8 *)family, (char *)NULL);
    if (!pat) return false;
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    FcChar8 *real = NULL;
    bool found = m && FcPatternGetString(m, FC_FAMILY, 0, &real) == FcResultMatch && real;
    if (found) snprintf(family, cap, "%s", (const char *)real);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(pat);
    return found;
}

// The upright static face of exactly 'family' nearest 'want'; a variable family answers with its
// named instances. 'got' receives the weight of the face taken.
static inline bool ui_fc_find_upright(
    const char *family, int want, int *got, char *path, size_t cap, int *index_out, size_t *len_out
) {
    FcPattern *pat = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, (const FcChar8 *)family,
                                    FC_SLANT, FcTypeInteger, FC_SLANT_ROMAN,
                                    FC_WEIGHT, FcTypeInteger, want, (char *)NULL);
    if (!pat) return false;
#ifdef FC_VARIABLE
    FcPatternAddBool(pat, FC_VARIABLE, FcFalse);
#endif
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    bool ok = res == FcResultMatch && m != NULL && ui_fc_name_matches(m, FC_FAMILY, family) &&
              !ui_fc_is_variable(m) && ui_fc_copy_file(m, path, cap, index_out, len_out);
    if (ok && got && FcPatternGetInteger(m, FC_WEIGHT, 0, got) != FcResultMatch) *got = want;
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(pat);
    return ok;
}

// The static upright weights of 'family', one call of 'each' per face (repeats possible).
static inline void ui_fc_each_weight(const char *family, void (*each)(int weight, void *ctx), void *ctx) {
    FcPattern *pat = FcPatternBuild(NULL, FC_FAMILY, FcTypeString, (const FcChar8 *)family, (char *)NULL);
    FcObjectSet *os = FcObjectSetBuild(FC_WEIGHT, FC_SLANT, FC_STYLE, FC_FILE, FC_INDEX, (char *)NULL);
    FcFontSet *set = pat && os ? FcFontList(NULL, pat, os) : NULL;
    for (int i = 0; set && i < set->nfont; i++) {
        int slant = FC_SLANT_ROMAN;
        double weight = 0;
        // A variable master has a weight range, not a number: its instances are listed too.
        if (FcPatternGetInteger(set->fonts[i], FC_SLANT, 0, &slant) == FcResultMatch &&
            slant > FC_SLANT_ROMAN) continue;
        if (FcPatternGetDouble(set->fonts[i], FC_WEIGHT, 0, &weight) != FcResultMatch) continue;
        each((int)(weight + 0.5), ctx);
    }
    if (set) FcFontSetDestroy(set);
    if (os) FcObjectSetDestroy(os);
    if (pat) FcPatternDestroy(pat);
}

typedef struct { int over; int next; } UiFcNextWeight;

static inline void ui_fc_next_weight(int weight, void *ctx) {
    UiFcNextWeight *n = (UiFcNextWeight *)ctx;
    if (weight > n->over && (n->next == 0 || weight < n->next)) n->next = weight;
}

// "family:weight=N", "family:italic:weight=N", "family:bold:weight=N" and
// "family:bold-italic:weight=N", N the Fontconfig weight of normal text. The bold faces are
// Bold, or the next heavier weight the family has when N is semibold or heavier.
static inline bool ui_fc_resolve_weighted(
    const char *name, const char *suffix, char *path, size_t cap, int *index_out, size_t *len_out
) {
    int weight = 0;
    for (const char *d = suffix + 8; *d; d++) {
        if (*d < '0' || *d > '9' || weight > 1000) return false;
        weight = weight * 10 + (*d - '0');
    }
    char family[256];
    size_t n = (size_t)(suffix - name);
    if (n == 0u || n >= sizeof(family)) return false;
    memcpy(family, name, n);
    family[n] = 0;
    bool bold = false, italic = false;
    char *style = strrchr(family, ':');
    if (style) {
        bold = strcmp(style, ":bold") == 0 || strcmp(style, ":bold-italic") == 0;
        italic = strcmp(style, ":italic") == 0 || strcmp(style, ":bold-italic") == 0;
        if (!bold && !italic) return false;
        *style = 0;
    }
    if (!ui_fc_real_family(family, sizeof(family))) return false;
    int target = weight;
    if (bold) {
        int base = weight;
        if (!ui_fc_find_upright(family, weight, &base, path, cap, index_out, len_out)) return false;
        if (weight < FC_WEIGHT_DEMIBOLD) {
            target = FC_WEIGHT_BOLD;
        } else {
            UiFcNextWeight heavier = { .over = base, .next = 0 };
            ui_fc_each_weight(family, ui_fc_next_weight, &heavier);
            target = heavier.next ? heavier.next : base;
        }
    }
    if (!italic) return ui_fc_find_upright(family, target, NULL, path, cap, index_out, len_out);
    int floor = !bold ? 0 : (target < FC_WEIGHT_DEMIBOLD ? target : FC_WEIGHT_DEMIBOLD);
    return ui_fc_find_italic(family, target, floor, path, cap, index_out, len_out);
}

// "family:italic" and "family:bold-italic"; a generic alias stands for the family it resolves to.
static inline bool ui_fc_resolve_italic(
    const char *name, const char *style, char *path, size_t cap, int *index_out, size_t *len_out
) {
    bool bold = strcmp(style, ":bold-italic") == 0;
    if (!bold && strcmp(style, ":italic") != 0) return false;
    char family[256];
    size_t n = (size_t)(style - name);
    if (n == 0u || n >= sizeof(family)) return false;
    memcpy(family, name, n);
    family[n] = 0;
    if (!ui_fc_real_family(family, sizeof(family))) return false;
    return ui_fc_find_italic(family, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR,
                             bold ? FC_WEIGHT_DEMIBOLD : 0, path, cap, index_out, len_out);
}

// Resolves a non-path face spec: "family:italic" styles first, then a bare generic alias ("monospace", "sans-serif", "serif",
// "system-ui") first so a literal PostScript name such as "Monospace" cannot shadow it and ignore
// 'weight' (and to skip two extra queries), then exact family, then exact PostScript name.
static inline bool ui_fc_resolve_name(
    const char *name, int weight, char *path, size_t cap, int *index_out, size_t *len_out
) {
    static const char *const generics[] = { "monospace", "sans-serif", "serif", "system-ui" };
    const char *style = strrchr(name, ':');
    if (style && strncmp(style, ":weight=", 8) == 0)
        return ui_fc_resolve_weighted(name, style, path, cap, index_out, len_out);
    if (style) return ui_fc_resolve_italic(name, style, path, cap, index_out, len_out);
    for (size_t i = 0; i < 4u; i++) {
        if (strcasecmp(name, generics[i]) == 0)
            return ui_fc_find_family(generics[i], weight, false, path, cap, index_out, len_out);
    }
    return ui_fc_find_family(name, weight, true, path, cap, index_out, len_out) ||
           ui_fc_find_postscript(name, path, cap, index_out, len_out);
}

#endif
