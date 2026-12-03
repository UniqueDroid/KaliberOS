/* SPDX-License-Identifier: GPL-2.0-only */
/* openWatchOS platform layer (sys/ow_sys.h) on KaliberOS: clocks from
 * werk/port, hardware through the lu_platform_* hooks, files below
 * lu_platform_root(). Same code on the device and in the simulator. */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../sys/ow_sys.h"
#include "luenette.h"
#include "werk/port.h"

#define EPOCH_2000 946684800LL   /* ow_sys counts seconds since 2000-01-01 */

uint32_t ow_sys_ms(void) { return (uint32_t)werk_port_now_ms(); }

uint32_t ow_sys_seconds(void) {
    int64_t s = werk_port_now() - EPOCH_2000;
    return s > 0 ? (uint32_t)s : 0u;
}

/* The clock is set by atelier push / the phone bridge (launcher side);
 * the UI never sets it. */
void ow_sys_set_seconds(uint32_t s) { (void)s; }

void ow_sys_vibrate(unsigned ms) { lu_platform_vibrate(ms); }
void ow_sys_brightness(unsigned percent) { lu_platform_brightness(percent > 100 ? 100 : percent); }
unsigned ow_sys_battery(void) { return lu_platform_battery(); }

static int path_of(char *out, size_t cap, const char *rel) {
    if (!rel || strstr(rel, "..")) return -1;   /* stay inside the root */
    return snprintf(out, cap, "%s/%s", lu_platform_root(), rel) < (int)cap ? 0 : -1;
}

int ow_sys_read(const char *rel, void *buf, unsigned cap) {
    char p[160];
    if (path_of(p, sizeof p, rel)) return -1;
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return (int)n;
}

int ow_sys_size(const char *rel) {
    char p[160];
    struct stat st;
    if (path_of(p, sizeof p, rel) || stat(p, &st) != 0) return -1;
    return (int)st.st_size;
}

static void mkdirs(char *p) {   /* parent folders of p */
    for (char *s = strchr(p + 1, '/'); s; s = strchr(s + 1, '/')) {
        *s = 0;
        mkdir(p, 0755);
        *s = '/';
    }
}

int ow_sys_write(const char *rel, const void *buf, unsigned len) {
    char p[160];
    if (path_of(p, sizeof p, rel)) return -1;
    mkdirs(p);
    FILE *f = fopen(p, "wb");
    if (!f) return -1;
    size_t n = fwrite(buf, 1, len, f);
    fclose(f);
    return n == len ? 0 : -1;
}

int ow_sys_remove(const char *rel) {
    char p[160];
    if (path_of(p, sizeof p, rel)) return -1;
    if (unlink(p) == 0) return 0;
    DIR *d = opendir(p);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char sub[160];
        if (snprintf(sub, sizeof sub, "%s/%s", rel, e->d_name) < (int)sizeof sub) ow_sys_remove(sub);
    }
    closedir(d);
    return rmdir(p);
}

int ow_sys_list(const char *rel, void (*fn)(const char *, int, void *), void *user) {
    char p[160];
    if (path_of(p, sizeof p, rel)) return 0;
    DIR *d = opendir(p);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char sub[420];   /* root (<=160) + d_name (<=255) */
        struct stat st;
        snprintf(sub, sizeof sub, "%s/%s", p, e->d_name);
        int is_dir = stat(sub, &st) == 0 && S_ISDIR(st.st_mode);
        if (fn) fn(e->d_name, is_dir, user);
        n++;
    }
    closedir(d);
    return n;
}

/* No phone bridge yet (unification.md §6): every app already handles
 * "not connected" (weather shows its last data, music its hint). */
int ow_sys_send(const char *channel, const char *text, unsigned len) { return lu_platform_send(channel, text, len); }
int ow_sys_connected(void) { return lu_platform_link() == LU_LINK_SECURE; }
