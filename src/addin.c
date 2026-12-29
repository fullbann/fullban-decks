/* fullban_decks.so - the part of Fullban Decks that runs inside the MPC app MPC XL, MPC OS 3.11.
 * Gets in on its own at every MPC start: the device script next to it loads it into the running app (late.inc), no restart. LD_PRELOAD works too.
 * Does nothing at all until the Decks app is open. While it is open:
 *  - screen: every picture the MPC commits is swapped for the Decks picture (its own plane, its own two buffers), and put back on close.
 *    The way of finding and swapping the plane follows openmpc-pm-shim (dispswap.c), open-mpc/plugin-manager, MIT, (c) 2026 poloq and contributors.
 *  - pads, knobs, buttons and their lights go to Decks; the MPC's own lights are remembered and put back on close.
 *  - sound: Decks is added to the MPC's outputs 1/2, or put on its inputs USB 21/22 for a track. FX send = inputs USB 23/24.
 *  - stems: the MPC's own splitter, started by the MPC's own functions (found and checked by their shape: not found = no split, the rest works).
 * Made by Fullban - built with Claude */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include "shm.h"
#define EXPORT __attribute__((visibility("default")))
static fd_shm *S; static int g_dead = 1; static volatile int g_on; static FILE *g_log;
static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static void lg(const char *f, ...) { static int n; if (!g_log || n > 2000) return; n++; time_t t = time(0); struct tm m; localtime_r(&t, &m); char b[400]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    fprintf(g_log, "%02d:%02d:%02d %s\n", m.tm_hour, m.tm_min, m.tm_sec, b); fflush(g_log); }
static int app_open(void) { return S && S->open && now_ms() - S->beat < 1500; }
#define NEXT(v, n) do { if (!v) v = dlsym(RTLD_NEXT, n); } while (0)
/* =============================================================== screen */
static int (*r_ioctl)(int, unsigned long, ...); static pthread_mutex_t dm = PTHREAD_MUTEX_INITIALIZER;
static struct { int ready, fd, w, h, shown, front, fails; uint32_t plane, fbp, clip, mpcfb, fb[2], pitch; uint8_t *map[2]; } D;
static uint64_t *at_find(const struct drm_mode_atomic *a, uint32_t obj, uint32_t prop) {
    const uint32_t *o = (void *)(uintptr_t)a->objs_ptr, *c = (void *)(uintptr_t)a->count_props_ptr, *p = (void *)(uintptr_t)a->props_ptr; uint64_t *v = (void *)(uintptr_t)a->prop_values_ptr; if (!o || !c || !p || !v) return NULL;
    size_t at = 0; for (uint32_t i = 0; i < a->count_objs; i++) { if (o[i] == obj) for (uint32_t k = 0; k < c[i]; k++) if (p[at + k] == prop) return &v[at + k]; at += c[i]; } return NULL; }
static int find_plane(int fd) {
    struct drm_mode_get_plane_res r; memset(&r, 0, sizeof r); uint32_t id[64]; if (r_ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &r) || !r.count_planes || r.count_planes > 64) return -1;
    r.plane_id_ptr = (uintptr_t)id; if (r_ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &r)) return -1;
    for (uint32_t i = 0; i < r.count_planes && i < 64; i++) { uint32_t pi[64]; uint64_t pv[64]; struct drm_mode_obj_get_properties q; memset(&q, 0, sizeof q); q.obj_id = id[i]; q.obj_type = DRM_MODE_OBJECT_PLANE;
        if (r_ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &q) || !q.count_props || q.count_props > 64) continue; q.props_ptr = (uintptr_t)pi; q.prop_values_ptr = (uintptr_t)pv; if (r_ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &q)) continue;
        uint32_t f = 0, c = 0; int pr = 0; for (uint32_t k = 0; k < q.count_props; k++) { struct drm_mode_get_property g; memset(&g, 0, sizeof g); g.prop_id = pi[k]; if (r_ioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &g)) continue;
            if (!strcmp(g.name, "FB_ID")) f = pi[k]; else if (!strcmp(g.name, "FB_DAMAGE_CLIPS")) c = pi[k]; else if (!strcmp(g.name, "type")) pr = pv[k] == 1; }
        if (f && pr) { D.plane = id[i]; D.fbp = f; D.clip = c; return 0; } }
    return -1; }
static int scr_setup(int fd, const struct drm_mode_atomic *a) {   /* 0 ready, 1 not this commit, -1 off for good */
    if (find_plane(fd)) return -1; uint64_t *cur = at_find(a, D.plane, D.fbp); if (!cur || !*cur) return 1;
    struct drm_mode_fb_cmd g; memset(&g, 0, sizeof g); g.fb_id = (uint32_t)*cur; if (r_ioctl(fd, DRM_IOCTL_MODE_GETFB, &g) || g.width != 800 || g.height != 1280) { lg("screen: %ux%u is not the XL's", g.width, g.height); return -1; }
    if (g.handle) { struct drm_gem_close c = { .handle = g.handle }; (void)c; }   /* the handle is the MPC's own object: left alone */
    for (int b = 0; b < 2; b++) { struct drm_mode_create_dumb c; memset(&c, 0, sizeof c); c.width = 800; c.height = 1280; c.bpp = 32; if (r_ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &c)) return -1;
        struct drm_mode_fb_cmd2 f; memset(&f, 0, sizeof f); f.width = 800; f.height = 1280; f.pixel_format = 0x34325258u; f.handles[0] = c.handle; f.pitches[0] = c.pitch; if (r_ioctl(fd, DRM_IOCTL_MODE_ADDFB2, &f)) return -1;
        struct drm_mode_map_dumb m; memset(&m, 0, sizeof m); m.handle = c.handle; if (r_ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &m)) return -1; void *p = mmap(0, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset); if (p == MAP_FAILED) return -1;
        memset(p, 0, c.size); D.fb[b] = f.fb_id; D.map[b] = p; D.pitch = c.pitch; }
    D.fd = fd; D.mpcfb = (uint32_t)*cur; return 0; }
static int scr_put(uint32_t fb) {   /* our own commit: only this plane's picture. Waits for the panel. dm held */
    uint32_t o = D.plane, n = 1, p = D.fbp; uint64_t v = fb; struct drm_mode_atomic a; memset(&a, 0, sizeof a); a.count_objs = 1; a.objs_ptr = (uintptr_t)&o; a.count_props_ptr = (uintptr_t)&n; a.props_ptr = (uintptr_t)&p; a.prop_values_ptr = (uintptr_t)&v; return r_ioctl(D.fd, DRM_IOCTL_MODE_ATOMIC, &a); }
static void turn(const uint32_t *s, uint8_t *map, int pitch) {   /* landscape -> the upright panel: x = 799 - y, y = x */
    static uint32_t t[1280 * 800]; for (int ty = 0; ty < 800; ty += 16) for (int tx = 0; tx < 1280; tx += 16) for (int y = ty; y < ty + 16; y++) { const uint32_t *q = s + y * 1280 + tx; uint32_t *o = t + tx * 800 + 799 - y; for (int x = 0; x < 16; x++, o += 800) *o = q[x]; }
    for (int y = 0; y < 1280; y++) memcpy(map + (size_t)y * pitch, t + y * 800, 3200); }
static void *scr_thread(void *x) { (void)x; uint32_t seen = 0; int have = 0;
    for (;;) {
        if (!D.ready) { usleep(50000); continue; }
        if (!app_open()) { have = 0; if (D.shown) { pthread_mutex_lock(&dm); if (D.mpcfb && D.fails < 100) { if (scr_put(D.mpcfb)) D.fails++; else { D.shown = 0; D.fails = 0; lg("screen: the MPC's again"); } } pthread_mutex_unlock(&dm); } usleep(20000); continue; }
        uint32_t p = S->pic; if (have && p == seen) { usleep(2000); continue; } if (!p) { usleep(5000); continue; }
        int b = !D.front; turn(S->px, D.map[b], D.pitch); seen = p;
        pthread_mutex_lock(&dm); int was = D.shown; int r = scr_put(D.fb[b]); if (!r) { D.front = b; D.shown = 1; D.fails = 0; have = 1; } else if (D.fails++ == 20) lg("screen: cannot show (%d)", errno); pthread_mutex_unlock(&dm);
        if (!r && !was) lg("screen: Decks"); if (r) usleep(5000); }
    return NULL; }
static int on_atomic(int fd, struct drm_mode_atomic *a) {
    if (!D.ready) { int s = 0; pthread_mutex_lock(&dm); if (!D.ready) { s = scr_setup(fd, a); if (!s) { D.ready = 1; S->have_screen = 1; lg("screen: ready, plane %u", D.plane); pthread_t t; if (!pthread_create(&t, 0, scr_thread, 0)) pthread_detach(t); } else if (s < 0) { D.ready = -1; lg("screen: not usable - Decks cannot open"); } } pthread_mutex_unlock(&dm); return r_ioctl(fd, DRM_IOCTL_MODE_ATOMIC, a); }
    if (D.ready < 0 || fd != D.fd) return r_ioctl(fd, DRM_IOCTL_MODE_ATOMIC, a);
    pthread_mutex_lock(&dm); uint64_t *p = at_find(a, D.plane, D.fbp), *c = NULL, f0 = 0, c0 = 0; int sw = p && *p && D.shown && app_open() && !(a->flags & DRM_MODE_ATOMIC_ALLOW_MODESET);
    if (p) f0 = *p; if (sw) { *p = D.fb[D.front]; if (D.clip && (c = at_find(a, D.plane, D.clip))) { c0 = *c; *c = 0; } }
    int r = r_ioctl(fd, DRM_IOCTL_MODE_ATOMIC, a), e = errno; if (sw) { *p = f0; if (c) *c = c0; }
    if (!r && p && !(a->flags & DRM_MODE_ATOMIC_TEST_ONLY)) { D.mpcfb = (uint32_t)f0; if (!sw) D.shown = 0; }
    pthread_mutex_unlock(&dm); errno = e; return r; }
EXPORT int ioctl(int fd, unsigned long q, ...) { va_list v; va_start(v, q); void *a = va_arg(v, void *); va_end(v); NEXT(r_ioctl, "ioctl"); if (!g_dead && q == DRM_IOCTL_MODE_ATOMIC && a) return on_atomic(fd, a); return r_ioctl(fd, q, a); }
/* =============================================================== pads, knobs, buttons, lights */
static long (*r_rd)(void *, void *, size_t), (*r_wr)(void *, const void *, size_t);
static void *volatile h_in, *volatile h_sx, *volatile h_bt; static pthread_mutex_t lm = PTHREAD_MUTEX_INITIALIZER;
static uint8_t k_col[80][3], k_colk[80], k_bt[2][128], k_btk[2][128], k_ol[17][512]; static uint32_t k_olk; static int own;
static int mlen(const uint8_t *b, long n) { int s = b[0]; if (s < 0x80 || s >= 0xF8) return 1; if (s == 0xF0) { long k = 1; while (k < n && b[k] != 0xF7) k++; return k < n ? (int)k + 1 : 0; } int l = (s & 0xE0) == 0xC0 ? 2 : s >= 0xF0 ? 1 : 3; return l > n ? 0 : l; }
static uint8_t held[128];
EXPORT long snd_rawmidi_read(void *h, void *buf, size_t size) {
    NEXT(r_rd, "snd_rawmidi_read"); long n = r_rd(h, buf, size); if (n <= 0 || g_dead) return n; uint8_t *b = buf;
    if (!h_in && n >= 4) for (long k = 0; k + 3 < n; k++) if (b[k] == 0xF0 && b[k + 1] == 0x47 && b[k + 2] == 0x7F && b[k + 3] == 0x5A) { h_in = h; S->have_surface = 1; lg("surface: found"); break; }
    if (h != h_in) return n; int on = g_on;
    for (long k = 0; k < n;) { int l = mlen(b + k, n - k); if (!l) break; int s = b[k]; if (l != 3 || s < 0x80 || s >= 0xF0) { k += l; continue; }
        int kd = s & 0xF0, ch = s & 15, a = b[k + 1] & 127, v = b[k + 2] & 127, dn = kd == 0x90 && v, up = kd == 0x80 || (kd == 0x90 && !v);
        if (!on) { if (ch == 0) { if (dn) held[a] = 1; else if (up) held[a] = 0; } k += 3; continue; }
        if (ch == 0 && up && held[a]) { held[a] = 0; k += 3; continue; }   /* pressed before Decks opened: the MPC gets its let-go */
        uint32_t w = S->mw; if (w - S->mr < FD_MIDI) { uint8_t *m = S->midi[w % FD_MIDI]; m[0] = s; m[1] = a; m[2] = v; __atomic_store_n(&S->mw, w + 1, __ATOMIC_RELEASE); }
        b[k] = b[k + 1] = b[k + 2] = 0xFE; k += 3; }
    return n; }
static void col_msg(uint8_t *m, int i, const uint8_t *c) { static const uint8_t H[7] = { 0xF0, 0x47, 0x7F, 0x5A, 0x65, 0, 4 }; memcpy(m, H, 7); m[7] = i; m[8] = c[0] & 127; m[9] = c[1] & 127; m[10] = c[2] & 127; m[11] = 0xF7; }
static void ol_send(int d, const uint8_t *f) { uint8_t m[620] = { 0xF0, 0x47, 0x7F, 0x5A, 0x0B, 0, 0, (uint8_t)d, 0, 3, 0, 127 }; size_t o = 12; unsigned a = 0; int nb = 0; for (int k = 0; k < 512; k++) for (int t = 7; t >= 0; t--) { a = a << 1 | (f[k] >> t & 1); if (++nb == 7) { m[o++] = a & 127; a = 0; nb = 0; } }
    if (nb) m[o++] = a << (7 - nb) & 127; size_t l = o - 7; m[5] = l >> 7 & 127; m[6] = l & 127; m[o++] = 0xF7; r_wr(h_sx, m, o); }
static size_t keep(const uint8_t *b, size_t n) {   /* a light or knob-screen message at b: remember it, give its length */
    if (n >= 12 && b[0] == 0xF0 && b[1] == 0x47 && b[3] == 0x5A && b[4] == 0x65 && b[6] == 4 && b[7] < 80 && b[11] == 0xF7) { memcpy(k_col[b[7]], b + 8, 3); k_colk[b[7]] = 1; return 12; }
    if (n >= 13 && b[0] == 0xF0 && b[1] == 0x47 && b[3] == 0x5A && b[4] == 0x0A) { size_t l = (size_t)b[5] << 7 | b[6], t = l + 8; if (l < 5 || t > n || b[t - 1] != 0xF7) return 0; int d = b[7], p0 = b[8], p1 = b[9], c0 = b[10], c1 = b[11]; uint8_t v = l >= 7 ? (b[12] & 15) << 4 | (b[13] & 15) : 0;   /* fill */
        if (d < 17 && p0 <= p1 && p1 < 4 && c0 <= c1 && c1 < 128) { for (int p = p0; p <= p1; p++) memset(k_ol[d] + p * 128 + c0, v, c1 - c0 + 1); k_olk |= 1u << d; } return t; }
    if (n >= 13 && b[0] == 0xF0 && b[1] == 0x47 && b[3] == 0x5A && b[4] == 0x0B) { size_t l = (size_t)b[5] << 7 | b[6], t = l + 8; if (l < 5 || t > n || b[t - 1] != 0xF7) return 0; int d = b[7], p0 = b[8], p1 = b[9], c0 = b[10], c1 = b[11]; const uint8_t *q = b + 12; size_t nq = t - 13, bit = 0;
        if (d < 17 && p0 <= p1 && p1 < 4 && c0 <= c1 && c1 < 128) { for (int p = p0; p <= p1; p++) for (int c = c0; c <= c1; c++) { unsigned v = 0; for (int k = 0; k < 8; k++, bit++) v = v << 1 | (bit / 7 < nq ? q[bit / 7] >> (6 - bit % 7) & 1 : 0); k_ol[d][p * 128 + c] = v; } k_olk |= 1u << d; } return t; }
    return 0; }
EXPORT long snd_rawmidi_write(void *h, const void *buf, size_t n) {
    NEXT(r_wr, "snd_rawmidi_write"); const uint8_t *b = buf; if (g_dead || !n) return r_wr(h, buf, n);
    if (!h_sx && n >= 4 && b[0] == 0xF0 && b[1] == 0x47 && b[3] == 0x5A) h_sx = h;
    int all = n >= 3 && n % 3 == 0; for (size_t k = 0; all && k < n; k += 3) if ((b[k] & 0xFE) != 0xB0 || b[k + 1] > 127 || b[k + 2] > 127) all = 0;
    if (all && !h_bt && h != h_sx) h_bt = h;
    if (h != h_sx && h != h_bt) return r_wr(h, buf, n);
    pthread_mutex_lock(&lm); long r;
    if (all && h == h_bt) { for (size_t k = 0; k < n; k += 3) { k_bt[b[k] & 1][b[k + 1]] = b[k + 2]; k_btk[b[k] & 1][b[k + 1]] = 1; } r = own ? (long)n : r_wr(h, buf, n); }
    else { uint8_t o[8192]; size_t w = 0; int hit = 0; for (size_t k = 0; k < n;) { size_t t = keep(b + k, n - k); if (t) { hit = 1; k += t; continue; } if (w < sizeof o) o[w++] = b[k]; k++; }
        if (hit && own && w < sizeof o) { r = w ? r_wr(h, o, w) : 0; if (r >= 0) r = (long)n; } else r = r_wr(h, buf, n); }
    pthread_mutex_unlock(&lm); return r; }
static int vnew;
static long (*r_raw)(void *, const void *, size_t);   /* Decks' own pad colours go straight to the system: another add-in in between may recolour them (Fullban's own does) */
_Static_assert(offsetof(fd_shm, padt) + 48 <= offsetof(fd_shm, px), "padt does not fit before px");
static void lights(void) {   /* from the main thread below: Decks' lights out, only what changed */
    static uint8_t p[48], pt[48], s[48], bt[128], ol[16][512]; static uint32_t seq; if (!h_sx || !h_bt) return;
    if (!r_raw) { void *l = dlopen("libasound.so.2", RTLD_NOW | RTLD_NOLOAD); r_raw = l ? dlsym(l, "snd_rawmidi_write") : NULL; if (!r_raw) r_raw = r_wr; else lg("lights: straight to the system"); }
    if (g_on && !own) { pthread_mutex_lock(&lm); own = 1; uint8_t m[384]; size_t o = 0; for (int c = 0; c < 128; c++) { m[o++] = 0xB0; m[o++] = c; m[o++] = 0; } for (size_t k = 0; k < o; k += 48) r_wr(h_bt, m + k, 48); o = 0; for (int c = 0; c < 128; c++) if (k_btk[1][c] && k_bt[1][c]) { m[o++] = 0xB1; m[o++] = c; m[o++] = 0; } if (o) r_wr(h_bt, m, o);
        memset(p, 255, 48); memset(pt, 255, 48); memset(s, 255, 48); memset(bt, 0, 128); memset(ol, 0x55, sizeof ol); vnew = 1; pthread_mutex_unlock(&lm); seq = S->lseq - 1; }
    if (!g_on && own) { pthread_mutex_lock(&lm); uint8_t m[768]; size_t o = 0; for (int i = 0; i < 80; i++) { static const uint8_t z[3]; col_msg(m + o, i, k_colk[i] ? k_col[i] : z); o += 12; if (o == 48) { r_wr(h_sx, m, o); o = 0; } }
        for (int i = 0; i < 16; i++) if (k_olk >> i & 1) ol_send(i, k_ol[i]); o = 0; for (int c = 0; c < 128; c++) { m[o++] = 0xB0; m[o++] = c; m[o++] = k_bt[0][c]; } for (int c = 0; c < 128; c++) if (k_btk[1][c]) { m[o++] = 0xB1; m[o++] = c; m[o++] = k_bt[1][c]; } for (size_t k = 0; k < o; k += 48) r_wr(h_bt, m + k, o - k < 48 ? o - k : 48);
        own = 0; pthread_mutex_unlock(&lm); lg("lights: the MPC's again"); return; }
    /* what changed goes at once; everything goes again in a 3 s round, a piece at a time: the surface loses some of a big lump, and what it lost would stay wrong */
    if (own) { static uint8_t vl[20]; static long long vt, va; long long t = now_ms(); if (t - vt >= 35) { vt = t; if (vnew) { vnew = 0; memset(vl, 0, 20); } int all = t - va >= 2000; if (all) va = t; uint8_t m[60]; size_t o = 0; for (int i = 0; i < 20; i++) { uint8_t v = (i < 16 ? S->vu[i] : S->vum[i - 16]) & 15; if (v != vl[i] || (all && (i < 4 || i > 11))) { vl[i] = v; m[o++] = 0xB1; m[o++] = 0x53 + i; m[o++] = v; } } if (o) { pthread_mutex_lock(&lm); for (size_t k = 0; k < o; k += 48) r_wr(h_bt, m + k, o - k < 48 ? o - k : 48); pthread_mutex_unlock(&lm); } } }   /* the XL's level meters */
    if (!own) return; static long long rt; static int ri; long long now = now_ms(); int again = -1; if (now - rt >= 60) { rt = now; again = ri = (ri + 1) % 48; }
    if (seq == S->lseq && again < 0) return; seq = S->lseq; uint8_t P[48], U[48], T[48], B[128]; memcpy(P, S->pad, 48); memcpy(U, (void *)S->padt, 48); memcpy(T, S->strip, 48); memcpy(B, S->btn, 128); int more = 0;
    pthread_mutex_lock(&lm);
    for (int i = 0; i < 16; i++) { uint8_t m[48]; if (again == i * 3 || memcmp(P + i * 3, p + i * 3, 3) || memcmp(U + i * 3, pt + i * 3, 3)) { for (int q = 0; q < 4; q++) col_msg(m + q * 12, i * 4 + q, (q < 2 ? P : U) + i * 3); r_raw(h_sx, m, 48); } if (again == i * 3 || memcmp(T + i * 3, s + i * 3, 3)) { col_msg(m, 0x40 + i, T + i * 3); r_raw(h_sx, m, 12); } } memcpy(p, P, 48); memcpy(pt, U, 48); memcpy(s, T, 48);
    { uint8_t m[384]; size_t o = 0; for (int c = 0; c < 128; c++) if (B[c] != bt[c] || (again >= 0 && again % 3 == 2 && c / 8 == again / 3)) { m[o++] = 0xB0; m[o++] = c; m[o++] = bt[c] = B[c]; } for (size_t k = 0; k < o; k += 48) r_wr(h_bt, m + k, o - k < 48 ? o - k : 48); }
    { static int from; for (int k = 0; k < 16; k++) { int d = (from + k) % 16; if (memcmp(ol[d], S->oled[d], 512)) { memcpy(ol[d], S->oled[d], 512); ol_send(d, ol[d]); from = d + 1; more = 1; break; } } }   /* one knob screen a turn (4 ms) */
    if (!more && again >= 0 && again % 3 == 1) ol_send(again / 3, ol[again / 3]);
    pthread_mutex_unlock(&lm); if (more) seq--; }
/* =============================================================== sound */
static long (*r_pw)(void *, const void *, unsigned long), (*r_pr)(void *, void *, unsigned long);
typedef struct { void *h; int fmt, ch, st; } pcm_t; static pcm_t po, pi;   /* st 1 = usable, -1 = not */
static void pcm_look(pcm_t *p, void *h) { p->h = h; p->st = -1; size_t (*sz)(void) = dlsym(RTLD_DEFAULT, "snd_pcm_hw_params_sizeof"); int (*cur)(void *, void *) = dlsym(RTLD_DEFAULT, "snd_pcm_hw_params_current"), (*gf)(const void *, int *) = dlsym(RTLD_DEFAULT, "snd_pcm_hw_params_get_format"), (*gc)(const void *, unsigned *) = dlsym(RTLD_DEFAULT, "snd_pcm_hw_params_get_channels"), (*gr)(const void *, unsigned *, int *) = dlsym(RTLD_DEFAULT, "snd_pcm_hw_params_get_rate");
    static __thread unsigned char m[4096]; if (!sz || !cur || !gf || !gc || !gr || sz() > sizeof m) return; memset(m, 0, sizeof m); int f = -1, d = 0; unsigned c = 0, r = 0; if (cur(h, m) < 0 || gf(m, &f) < 0 || gc(m, &c) < 0 || gr(m, &r, &d) < 0) return; p->fmt = f; p->ch = c; if (f == 10 && r == 44100 && c >= 8 && c <= 64) p->st = 1; }
static int take(volatile uint32_t *rp, unsigned long n, uint32_t *at, int *primed) {   /* where to read from, or 0 = nothing yet */
    uint32_t w = __atomic_load_n(&S->aw, __ATOMIC_ACQUIRE), r = *rp; int have = (int)(w - r); if (have < 0 || have > 8192) { r = w - 512; have = 512; }
    if (!*primed) { if (have < 512) { *rp = r; return 0; } if (have > 1024) r = w - 640; *primed = 1; have = (int)(w - r); }
    if (have < (int)n) { *primed = 0; S->late++; *rp = r; return 0; } if (have > 2048) r = w - 640; *at = r; *rp = r + n; return 1; }
static inline int32_t add32(int32_t a, float v) { double y = a + (double)v * 2147483520.0; return y > 2147483520.0 ? 2147483520 : y < -2147483520.0 ? -2147483520 : (int32_t)y; }
EXPORT long snd_pcm_writei(void *h, const void *buf, unsigned long n) {
    long (*r)(void *, const void *, unsigned long); NEXT(r_pw, "snd_pcm_writei"); r = r_pw; if (g_dead) return r(h, buf, n);
    if (po.h != h && po.st != 1) { pcm_look(&po, h); if (po.st == 1) { S->have_out = 1; lg("sound: MPC outputs %d channels", po.ch); } }
    static int pr; uint32_t at; static int32_t mix[4096 * 32];
    if (!g_on || po.st != 1 || po.h != h || S->dst || n > 4096 || po.ch > 32) { if (!g_on || S->dst) { pr = 0; if (po.h == h) S->ar_out = S->aw; } return r(h, buf, n); }
    if (!take(&S->ar_out, n, &at, &pr)) return r(h, buf, n);
    memcpy(mix, buf, n * po.ch * 4); for (unsigned long i = 0; i < n; i++) { const float *s = S->snd + (size_t)((at + i) % FD_RING) * 4; int32_t *q = mix + i * po.ch; q[0] = add32(q[0], s[0]); q[1] = add32(q[1], s[1]); }
    return r(h, mix, n); }
EXPORT long snd_pcm_readi(void *h, void *buf, unsigned long n) {
    long (*r)(void *, void *, unsigned long); NEXT(r_pr, "snd_pcm_readi"); r = r_pr; long g = r(h, buf, n); if (g <= 0 || g_dead) return g;
    if (pi.h != h && pi.st != 1) { pcm_look(&pi, h); if (pi.st == 1 && pi.ch < 28) pi.st = -1; if (pi.st == 1) { S->have_in = 1; lg("sound: MPC inputs %d channels", pi.ch); } }
    static int pr; uint32_t at; if (!g_on || pi.st != 1 || pi.h != h || g > 4096) { if (!g_on) { pr = 0; if (pi.h == h) S->ar_in = S->aw; } return g; }
    if (!take(&S->ar_in, g, &at, &pr)) return g; int main_in = S->dst;
    for (long i = 0; i < g; i++) { const float *s = S->snd + (size_t)((at + i) % FD_RING) * 4; int32_t *q = (int32_t *)buf + i * pi.ch; if (main_in) { q[24] = add32(0, s[0]); q[25] = add32(0, s[1]); } if (s[2] != 0 || s[3] != 0) { q[26] = add32(0, s[2]); q[27] = add32(0, s[3]); } }
    return g; }
/* =============================================================== stems */
#include "split.inc"
/* =============================================================== getting in late */
#include "late.inc"
/* =============================================================== life */
#define FD_TRY "/data/fullban-decks/loading"   /* safety catch: if the MPC goes down three times in a row within 20 s of loading us, we stay out until the Decks tile is tapped */
static int try_n(void) { int n = 0; FILE *f = fopen(FD_TRY, "r"); if (f) { if (fscanf(f, "%d", &n) != 1) n = 0; fclose(f); } return n; }
static int try_mine = -1;   /* the count from before this start: goes back when we did not start, or when the MPC was simply closed. A real crash never gets that far */
static void try_set(int n) { if (n <= 0) { unlink(FD_TRY); return; } mkdir("/data/fullban-decks", 0755); FILE *f = fopen(FD_TRY ".new", "w"); if (!f) { lg("could not write the crash counter"); return; }
    int ok = fprintf(f, "%d\n", n) > 0 && !fflush(f) && !fsync(fileno(f)); if (fclose(f)) ok = 0; if (!ok || rename(FD_TRY ".new", FD_TRY)) { unlink(FD_TRY ".new"); lg("could not write the crash counter"); } }
__attribute__((destructor)) static void closed(void) { if (try_mine >= 0) { try_set(try_mine); try_mine = -1; } }
static void no_start(const char *why) { closed(); lg("Decks is NOT in the MPC (pid %d): %s", (int)getpid(), why); }
static void *main_thread(void *x) { (void)x; int was = 0; long long t0 = now_ms(); int safe = 0;
    for (;;) { if (!safe && now_ms() - t0 > 20000) { safe = 1; try_mine = -1; unlink(FD_TRY); int c = 0, b = 0; for (int i = 0; i < 80; i++) c += k_colk[i]; for (int i = 0; i < 128; i++) b += k_btk[0][i]; lg("20 s in, all well. Lights known: %d pads and strip, %d buttons, knob screens %x", c, b, k_olk); }
        int on = app_open(); if (on != was) { was = on; lg(on ? "Decks open" : "Decks closed"); } g_on = on; if (!g_dead) lights(); usleep(on ? 4000 : 25000); }
    return NULL; }
__attribute__((constructor)) static void start(void) {
    char e[300] = ""; ssize_t n = readlink("/proc/self/exe", e, sizeof e - 1); const char *b = n > 0 ? strrchr(e, '/') : 0; const char *want = getenv("FULLBAN_DECKS_EXE"); if (!b || strcmp(b + 1, want ? want : "MPC") || !access(FD_RUN "/off", F_OK)) return;
    mkdir(FD_RUN, 0755); g_log = fopen(FD_RUN "/addin.log", "a"); int fd = open(FD_SHM, O_RDWR | O_CREAT | O_CLOEXEC, 0600); if (fd < 0 || ftruncate(fd, sizeof(fd_shm))) { lg("no shared memory"); return; }
    S = mmap(0, sizeof(fd_shm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); close(fd); if (S == MAP_FAILED) { S = 0; return; }
    if (S->magic == FD_MAGIC && S->mpc_pid == (uint32_t)getpid()) { lg("in the MPC already, second copy does nothing"); munmap((void *)S, sizeof(fd_shm)); S = 0; return; }
    int tn = try_n(); if (tn >= 3) { lg("the MPC went down three times with Decks: staying out until the tile is tapped"); munmap((void *)S, sizeof(fd_shm)); S = 0; return; }
    int late = late_is(); if (late && !late_plan()) { no_start("this MPC version is not known"); munmap((void *)S, sizeof(fd_shm)); S = 0; return; } memset((void *)S, 0, offsetof(fd_shm, snd)); memset((void *)S->vu, 0, 20); memset((void *)S->padt, 0, 48); S->mpc_pid = getpid(); if (!late) { NEXT(r_ioctl, "ioctl"); NEXT(r_wr, "snd_rawmidi_write"); }
    try_mine = tn; try_set(tn + 1); S->mpc_pid = 0;   /* our calls only pass things on (g_dead) until every step has worked, and only then does the tile see us */
    if (late && !late_in()) { no_start("not every place in the MPC could be reached"); return; }
    pthread_t t; if (pthread_create(&t, 0, main_thread, 0)) { no_start("no thread"); return; } pthread_detach(t); split_start(); S->mpc_pid = getpid(); g_dead = 0; __atomic_store_n(&S->magic, FD_MAGIC, __ATOMIC_RELEASE); lg("Fullban Decks add-in 1.0.1 in the MPC (pid %d%s)", (int)getpid(), late ? ", no restart" : ""); }
EXPORT int fullban_decks_start(void *L) { (void)L; return 0; }   /* what the device script asks for: loading the file did the work */
