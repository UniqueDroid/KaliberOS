#include <string.h>
#include "werk/i18n.h"
#include "werk/settings.h"

typedef struct { const char *k, *v; } kv_t;

/* Built-in system strings. The bitmap fonts cover ASCII only until the
 * Phase 4 font pipeline lands, so the German table transliterates
 * umlauts (ae/oe/ue/ss) instead of shipping glyphs no font can draw. */
static const kv_t EN[] = {
    { "app.stopwatch", "Stopwatch" }, { "app.timer", "Timer" }, { "app.alarms", "Alarms" },
    { "app.notifications", "Notifications" }, { "app.activity", "Activity" },
    { "app.weather", "Weather" }, { "app.settings", "Settings" },
    { "day.0", "Mon" }, { "day.1", "Tue" }, { "day.2", "Wed" }, { "day.3", "Thu" },
    { "day.4", "Fri" }, { "day.5", "Sat" }, { "day.6", "Sun" },
    { "on", "On" }, { "off", "Off" }, { "start", "Start" }, { "stop", "Stop" },
    { "reset", "Reset" }, { "lap", "Lap" }, { "pause", "Pause" }, { "resume", "Resume" },
    { "cancel", "Cancel" }, { "snooze", "Snooze" }, { "dismiss", "Dismiss" },
    { "add", "Add" }, { "save", "Save" }, { "delete", "Delete" }, { "back", "Back" }, { "none", "None" },
    { "set.brightness", "Brightness" }, { "set.screen_timeout", "Screen timeout" },
    { "set.aod", "Always on" }, { "set.wake_on_raise", "Raise to wake" },
    { "set.hour24", "24-hour clock" }, { "set.dnd", "Do not disturb" },
    { "set.vibration", "Vibration" }, { "set.step_goal", "Step goal" },
    { "set.language", "Language" }, { "set.notify_wake", "Wake on message" },
    { "act.steps", "Steps" }, { "act.goal", "Goal" }, { "act.distance", "Distance" },
    { "act.kcal", "kcal" }, { "act.history", "Last 7 days" }, { "act.estimate", "estimated" },
    { "wx.none", "No weather data" }, { "wx.stale", "Outdated" },
    { "wx.sun", "Clear" }, { "wx.cloud", "Cloudy" }, { "wx.fog", "Fog" },
    { "wx.drizzle", "Drizzle" }, { "wx.rain", "Rain" }, { "wx.snow", "Snow" },
    { "wx.storm", "Storm" },
    { "notify.empty", "No notifications" }, { "notify.clear_all", "Clear all" },
    { "alarm.none", "No alarms" }, { "alarm.ringing", "Alarm" }, { "alarm.once", "Once" },
    { "alarm.daily", "Daily" }, { "timer.done", "Time is up" },
    { "unavailable", "Not available" },
};

static const kv_t DE[] = {
    { "app.stopwatch", "Stoppuhr" }, { "app.timer", "Timer" }, { "app.alarms", "Wecker" },
    { "app.notifications", "Mitteilungen" }, { "app.activity", "Aktivitaet" },
    { "app.weather", "Wetter" }, { "app.settings", "Einstellungen" },
    { "day.0", "Mo" }, { "day.1", "Di" }, { "day.2", "Mi" }, { "day.3", "Do" },
    { "day.4", "Fr" }, { "day.5", "Sa" }, { "day.6", "So" },
    { "on", "An" }, { "off", "Aus" }, { "start", "Start" }, { "stop", "Stopp" },
    { "reset", "Zurueck" }, { "lap", "Runde" }, { "pause", "Pause" }, { "resume", "Weiter" },
    { "cancel", "Abbrechen" }, { "snooze", "Schlummern" }, { "dismiss", "Aus" },
    { "add", "Neu" }, { "save", "Speichern" }, { "delete", "Loeschen" }, { "back", "Zurueck" }, { "none", "Keine" },
    { "set.brightness", "Helligkeit" }, { "set.screen_timeout", "Display aus nach" },
    { "set.aod", "Always On" }, { "set.wake_on_raise", "Anheben zum Wecken" },
    { "set.hour24", "24-Stunden" }, { "set.dnd", "Nicht stoeren" },
    { "set.vibration", "Vibration" }, { "set.step_goal", "Schrittziel" },
    { "set.language", "Sprache" }, { "set.notify_wake", "Bei Nachricht an" },
    { "act.steps", "Schritte" }, { "act.goal", "Ziel" }, { "act.distance", "Strecke" },
    { "act.kcal", "kcal" }, { "act.history", "Letzte 7 Tage" }, { "act.estimate", "geschaetzt" },
    { "wx.none", "Keine Wetterdaten" }, { "wx.stale", "Veraltet" },
    { "wx.sun", "Klar" }, { "wx.cloud", "Bewoelkt" }, { "wx.fog", "Nebel" },
    { "wx.drizzle", "Niesel" }, { "wx.rain", "Regen" }, { "wx.snow", "Schnee" },
    { "wx.storm", "Gewitter" },
    { "notify.empty", "Keine Mitteilungen" }, { "notify.clear_all", "Alle loeschen" },
    { "alarm.none", "Keine Wecker" }, { "alarm.ringing", "Wecker" }, { "alarm.once", "Einmal" },
    { "alarm.daily", "Taeglich" }, { "timer.done", "Zeit abgelaufen" },
    { "unavailable", "Nicht verfuegbar" },
};

typedef struct { const char *lang; const kv_t *t; int n; } table_t;
static const table_t BUILTIN[] = {
    { "en", EN, (int)(sizeof EN / sizeof EN[0]) },
    { "de", DE, (int)(sizeof DE / sizeof DE[0]) },
};
#define N_BUILTIN ((int)(sizeof BUILTIN / sizeof BUILTIN[0]))

/* Loaded pack: text copied into P.text, entries point into it. */
static struct {
    char lang[WERK_LANG_MAX];
    char text[WERK_I18N_PACK_MAX + 1];
    kv_t e[WERK_I18N_ENTRIES];
    int  n;
} P;

void werk_i18n_reset(void) { memset(&P, 0, sizeof P); }

static const char *lookup(const kv_t *t, int n, const char *key) {
    for (int i = 0; i < n; i++) if (strcmp(t[i].k, key) == 0) return t[i].v;
    return NULL;
}

static const table_t *builtin_for(const char *lang) {
    for (int i = 0; i < N_BUILTIN; i++) if (strcmp(BUILTIN[i].lang, lang) == 0) return &BUILTIN[i];
    return NULL;
}

bool werk_i18n_load_pack(const char *lang, const char *tsv, size_t len) {
    if (!lang || !*lang || strlen(lang) >= WERK_LANG_MAX || !tsv || len > WERK_I18N_PACK_MAX)
        return false;
    /* Parse into a scratch copy first: a malformed pack must not leave a
     * half-replaced table behind. Static, not on the stack (6 KB+). */
    static char text[WERK_I18N_PACK_MAX + 1];
    static kv_t e[WERK_I18N_ENTRIES];
    memcpy(text, tsv, len);
    text[len] = '\0';
    int n = 0;
    char *p = text;
    while (*p) {
        char *eol = strchr(p, '\n');
        char *next = eol ? eol + 1 : p + strlen(p);
        if (eol) *eol = '\0';
        size_t l = strlen(p);
        if (l && p[l - 1] == '\r') p[--l] = '\0';
        if (l && p[0] != '#') {
            char *tab = strchr(p, '\t');
            if (!tab || tab == p || n >= WERK_I18N_ENTRIES) return false;
            *tab = '\0';
            e[n].k = p;
            e[n].v = tab + 1;
            n++;
        }
        p = next;
    }
    memcpy(P.text, text, len + 1);
    for (int i = 0; i < n; i++) {   /* rebase pointers into P.text */
        P.e[i].k = P.text + (e[i].k - text);
        P.e[i].v = P.text + (e[i].v - text);
    }
    P.n = n;
    werk_strlcpy(P.lang, lang, sizeof P.lang);
    return true;
}

void werk_i18n_unload_pack(void) { werk_i18n_reset(); }
const char *werk_i18n_pack_lang(void) { return P.lang; }

const char *werk_i18n_lang(void) {
    const char *l = werk_settings()->language;
    return (l && *l) ? l : "en";
}

const char *werk_i18n(const char *key) {
    if (!key) return "";
    const char *lang = werk_i18n_lang();
    const char *v = NULL;
    if (P.n && strcmp(P.lang, lang) == 0) v = lookup(P.e, P.n, key);
    if (!v) { const table_t *t = builtin_for(lang); if (t) v = lookup(t->t, t->n, key); }
    if (!v) v = lookup(EN, BUILTIN[0].n, key);
    return v ? v : key;
}

int werk_i18n_builtin_count(void) { return N_BUILTIN; }
const char *werk_i18n_builtin_lang(int i) { return (i >= 0 && i < N_BUILTIN) ? BUILTIN[i].lang : NULL; }
