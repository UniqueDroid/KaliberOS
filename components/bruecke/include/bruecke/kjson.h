/**
 * kjson - a tiny, allocation-free reader for the flat JSON the Brücke
 * protocol carries (docs/concept/bruecke-protocol.md §5). Reads one key
 * of a top-level object at a time; nested values are skipped correctly
 * but only returned raw. Not a general JSON library - enough for
 * {"utc":1764756000,"offset":60} and friends, and strict about bounds.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Raw value of `key` in the object json[0..len): start/length of the
 * value text (a string includes its quotes). false if missing/malformed. */
bool kj_raw(const char *json, size_t len, const char *key, const char **val, size_t *vlen);
bool kj_num(const char *json, size_t len, const char *key, double *out);
bool kj_bool(const char *json, size_t len, const char *key, bool *out);
/* Unescaped string into out (cap incl. NUL, truncated UTF-8-safe). */
bool kj_str(const char *json, size_t len, const char *key, char *out, size_t cap);
/* Iterate the elements of a JSON array value: *pos starts at 0. */
bool kj_array_next(const char *arr, size_t len, size_t *pos, const char **el, size_t *elen);
