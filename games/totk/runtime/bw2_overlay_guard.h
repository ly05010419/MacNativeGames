/* Breath of the Wild NS2 (GAME_BOTW2) player-overlay protection shared by romfs.c (content:/conorig:) and
   aoc_romfs.c (aocup:). Never allow player mods from TOTK_ROMFS_MODS to override Switch 2 runtime modules,
   NRR/NRO files in any directory, NVN2 shader archives, Pack/Bootup_Graphics.pack, or version markers. */
#pragma once
#include <stddef.h>
#include <string.h>

static inline unsigned char bw2_ascii_lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

static inline int bw2_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (bw2_ascii_lower((unsigned char)*a) != bw2_ascii_lower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static inline int bw2_suffix_ci(const char *s, const char *suf) {
    size_t sl = strlen(s), tl = strlen(suf);
    if (sl < tl) return 0;
    for (size_t i = 0; i < tl; i++)
        if (bw2_ascii_lower((unsigned char)s[sl - tl + i]) != bw2_ascii_lower((unsigned char)suf[i])) return 0;
    return 1;
}

static inline int bw2_contains_ci(const char *s, const char *needle) {
    size_t nl = strlen(needle);
    if (!nl) return 1;
    for (const char *p = s; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && bw2_ascii_lower((unsigned char)p[i]) == bw2_ascii_lower((unsigned char)needle[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}

static inline int bw2_has_segment_ci(const char *path, const char *seg) {
    size_t sl = strlen(seg);
    for (const char *p = path; *p;) {
        const char *slash = strchr(p, '/');
        size_t len = slash ? (size_t)(slash - p) : strlen(p);
        if (len == sl) {
            size_t i = 0;
            while (i < sl && bw2_ascii_lower((unsigned char)p[i]) == bw2_ascii_lower((unsigned char)seg[i])) i++;
            if (i == sl) return 1;
        }
        if (!slash) break;
        p = slash + 1;
    }
    return 0;
}

static inline int bw2_overlay_protected(const char *name) {
    if (!name || !*name) return 1;
    if (bw2_has_segment_ci(name, ".nrr") || bw2_has_segment_ci(name, ".nro")) return 1;
    if (bw2_suffix_ci(name, ".nro") || bw2_suffix_ci(name, ".snro") ||
        bw2_suffix_ci(name, ".nrr") || bw2_suffix_ci(name, ".snrr")) return 1;
    if (bw2_contains_ci(name, "Nin_Ounce_NVN2")) return 1;
    if (bw2_eq_ci(name, "Pack/Bootup_Graphics.pack") ||
        bw2_eq_ci(name, "System/AoCUpgradeVersion.txt") ||
        bw2_eq_ci(name, "System/Version.txt")) return 1;
    return bw2_suffix_ci(name, ".sharcb") || bw2_suffix_ci(name, ".sbfsha") ||
           bw2_suffix_ci(name, ".bfsha") || bw2_suffix_ci(name, ".bnsh") || bw2_suffix_ci(name, ".sharc");
}
