#include <stdlib.h>
#include <string.h>
#include "bruecke/kjson.h"

static size_t ws(const char *s, size_t n, size_t i) {
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
    return i;
}

/* End (exclusive) of the value starting at i, or 0 on error. */
static size_t skip_value(const char *s, size_t n, size_t i) {
    if (i >= n) return 0;
    if (s[i] == '"') {
        for (i++; i < n; i++) {
            if (s[i] == '\\') { i++; continue; }
            if (s[i] == '"') return i + 1;
        }
        return 0;
    }
    if (s[i] == '{' || s[i] == '[') {
        int depth = 0;
        for (; i < n; i++) {
            char c = s[i];
            if (c == '"') { size_t e = skip_value(s, n, i); if (!e) return 0; i = e - 1; continue; }
            if (c == '{' || c == '[') depth++;
            else if (c == '}' || c == ']') { if (--depth == 0) return i + 1; }
        }
        return 0;
    }
    size_t st = i;
    while (i < n && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != ' ' && s[i] != '\n' && s[i] != '\r' && s[i] != '\t') i++;
    return i > st ? i : 0;
}

bool kj_raw(const char *s, size_t n, const char *key, const char **val, size_t *vlen) {
    size_t i = ws(s, n, 0), klen = strlen(key);
    if (i >= n || s[i] != '{') return false;
    i++;
    for (;;) {
        i = ws(s, n, i);
        if (i >= n || s[i] == '}') return false;
        if (s[i] != '"') return false;
        size_t ke = skip_value(s, n, i);
        if (!ke) return false;
        bool match = ke - i - 2 == klen && memcmp(s + i + 1, key, klen) == 0;
        i = ws(s, n, ke);
        if (i >= n || s[i] != ':') return false;
        i = ws(s, n, i + 1);
        size_t ve = skip_value(s, n, i);
        if (!ve) return false;
        if (match) { *val = s + i; *vlen = ve - i; return true; }
        i = ws(s, n, ve);
        if (i < n && s[i] == ',') i++;
    }
}

bool kj_num(const char *s, size_t n, const char *key, double *out) {
    const char *v; size_t l;
    if (!kj_raw(s, n, key, &v, &l) || l == 0 || l > 31) return false;
    char b[32]; memcpy(b, v, l); b[l] = 0;
    char *end;
    double d = strtod(b, &end);
    if (end == b || *end) return false;
    *out = d;
    return true;
}

bool kj_bool(const char *s, size_t n, const char *key, bool *out) {
    const char *v; size_t l;
    if (!kj_raw(s, n, key, &v, &l)) return false;
    if (l == 4 && !memcmp(v, "true", 4)) { *out = true; return true; }
    if (l == 5 && !memcmp(v, "false", 5)) { *out = false; return true; }
    return false;
}

static void put_utf8(char *out, size_t cap, size_t *o, unsigned cp) {
    unsigned char b[4]; size_t k;
    if (cp < 0x80) { b[0] = (unsigned char)cp; k = 1; }
    else if (cp < 0x800) { b[0] = (unsigned char)(0xC0 | cp >> 6); b[1] = (unsigned char)(0x80 | (cp & 0x3F)); k = 2; }
    else { b[0] = (unsigned char)(0xE0 | cp >> 12); b[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F)); b[2] = (unsigned char)(0x80 | (cp & 0x3F)); k = 3; }
    if (*o + k >= cap) { *o = cap; return; }   /* no room: stop (whole sequences only) */
    memcpy(out + *o, b, k);
    *o += k;
}

bool kj_str(const char *s, size_t n, const char *key, char *out, size_t cap) {
    const char *v; size_t l;
    if (!cap || !kj_raw(s, n, key, &v, &l) || l < 2 || v[0] != '"') return false;
    size_t o = 0;
    for (size_t i = 1; i + 1 < l && o < cap; i++) {
        unsigned c = (unsigned char)v[i];
        if (c == '\\' && i + 2 < l) {
            char e = v[++i];
            if (e == 'n') c = '\n'; else if (e == 't') c = '\t'; else if (e == 'r') c = '\r';
            else if (e == 'u' && i + 4 < l) {
                char h[5] = { v[i + 1], v[i + 2], v[i + 3], v[i + 4], 0 };
                c = (unsigned)strtoul(h, NULL, 16);
                i += 4;
                put_utf8(out, cap, &o, c);
                continue;
            } else c = (unsigned char)e;
        } else if (c >= 0x80) {
            /* raw UTF-8: copy the whole sequence or nothing */
            size_t k = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
            if (o + k >= cap || i + k > l - 1) break;
            memcpy(out + o, v + i, k); o += k; i += k - 1;
            continue;
        }
        if (o + 1 >= cap) break;
        out[o++] = (char)c;
    }
    if (o >= cap) o = cap - 1;
    out[o] = 0;
    return true;
}

bool kj_array_next(const char *a, size_t n, size_t *pos, const char **el, size_t *elen) {
    size_t i = *pos;
    if (i == 0) { i = ws(a, n, 0); if (i >= n || a[i] != '[') return false; i++; }
    i = ws(a, n, i);
    if (i < n && a[i] == ',') i = ws(a, n, i + 1);
    if (i >= n || a[i] == ']') return false;
    size_t e = skip_value(a, n, i);
    if (!e) return false;
    *el = a + i; *elen = e - i; *pos = e;
    return true;
}
