/**
 * werk/i18n — system strings and language packs.
 *
 * English is compiled in (the fallback every other language falls back
 * to, key by key), German too because it's the project's own language.
 * Every other language is a package of type "language" carrying a
 * strings.tsv ("key<TAB>value" per line, UTF-8) - the openWatchOS
 * language-pack idea (hellowatch3, development/js/APP-FORMAT.md §7) with
 * named keys instead of 585 positional ids, so a pack written for one
 * firmware version can't silently shift every string by one.
 *
 * App strings are not here: they live in the app's own package and are
 * resolved in JS (jw.i18n.t), only the current language comes from Werk.
 */
#pragma once

#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WERK_I18N_PACK_MAX   6144   /* bytes of loaded pack text            */
#define WERK_I18N_ENTRIES    192

void werk_i18n_reset(void);

/* Load a pack for `lang`; the text is copied. false if malformed or too
 * big - the previous pack stays active in that case. */
bool werk_i18n_load_pack(const char *lang, const char *tsv, size_t len);
void werk_i18n_unload_pack(void);
const char *werk_i18n_pack_lang(void);   /* "" if none loaded              */

/* Current language comes from werk/settings ("language"). */
const char *werk_i18n_lang(void);

/* Lookup order: loaded pack (if its language is current) → built-in
 * table of the current language → English → the key itself. Never NULL. */
const char *werk_i18n(const char *key);

/* Languages with built-in strings ("en", "de"). */
int         werk_i18n_builtin_count(void);
const char *werk_i18n_builtin_lang(int i);

#ifdef __cplusplus
}
#endif
