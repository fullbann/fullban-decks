/* Fullban Decks for the MPC XL - the app part: opens over the MPC, together with fullban_decks.so. From Fullban Decks 1.47.
 * Made by Fullban - built with Claude */
#define _GNU_SOURCE


#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>
#include <unistd.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#include "assets.h"

#define W 1280
#define H 800
#define STRIDE (W * 4)
#define PIXOFF 0x1000
#define PIXSZ (STRIDE * H)
#define TOTAL (PIXOFF + PIXSZ)
#define SR 44100
static char TRACKDIR[600], STEMDIR[640];

static FILE *lg;
static const char *cfgp(const char *n) { static char b[8][700]; static int i; const char *d = getenv("DECKS_DIR"); char *o = b[i++ & 7]; snprintf(o, 700, "%s/%s", d ? d : ".", n); return o; }
static void L(const char *f, ...) { if (!lg) return; time_t t = time(0); struct tm tm; localtime_r(&t, &tm); fprintf(lg, "%02d:%02d:%02d ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_list ap; va_start(ap, f); vfprintf(lg, f, ap); va_end(ap); fputc('\n', lg); fflush(lg); }
static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static void put16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }
static long u_packet(const void *b, size_t n);
static volatile int g_quit; static volatile long long u_shift_t;
static void on_sig(int s) { (void)s; g_quit = 1; }

/* ================================================================ pictures */
typedef struct { int w, h; uint32_t *p; } img_t;   /* premultiplied 0xAARRGGBB */
static img_t im_bg, im_plat[2], im_sheen, im_arm, im_pcap, im_fcap, im_xcap;
static void img_load(img_t *im, const unsigned char *png, int n) {
    int w, h, c; unsigned char *d = stbi_load_from_memory(png, n, &w, &h, &c, 4); if (!d) { L("png decode failed"); exit(1); }
    im->w = w; im->h = h; im->p = malloc((size_t)w * h * 4);
    for (int i = 0; i < w * h; i++) { unsigned r = d[i*4], g = d[i*4+1], b = d[i*4+2], a = d[i*4+3];
        im->p[i] = a << 24 | (r * a / 255) << 16 | (g * a / 255) << 8 | (b * a / 255); }
    stbi_image_free(d);
}
static uint32_t *px;   /* the frame */
static inline uint32_t blend(uint32_t d, uint32_t s) {
    unsigned a = s >> 24; if (a == 255) return s; if (!a) return d; unsigned ia = 255 - a;
    unsigned r = (s >> 16 & 255) + ((d >> 16 & 255) * ia + 127) / 255, g = (s >> 8 & 255) + ((d >> 8 & 255) * ia + 127) / 255, b = (s & 255) + ((d & 255) * ia + 127) / 255;
    return 0xFF000000u | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
}
static void blit(const img_t *im, int x, int y) {
    for (int j = 0; j < im->h; j++) { int yy = y + j; if (yy < 0 || yy >= H) continue; uint32_t *d = px + yy * W; const uint32_t *s = im->p + j * im->w;
        for (int i = 0; i < im->w; i++) { int xx = x + i; if (xx >= 0 && xx < W) d[xx] = blend(d[xx], s[i]); } }
}
static void rect(int x, int y, int w, int h, uint32_t c) {   /* c straight ARGB */
    unsigned a = c >> 24; uint32_t pc = a << 24 | ((c >> 16 & 255) * a / 255) << 16 | ((c >> 8 & 255) * a / 255) << 8 | ((c & 255) * a / 255);
    for (int j = y; j < y + h; j++) { if (j < 0 || j >= H) continue; for (int i = x; i < x + w; i++) if (i >= 0 && i < W) px[j * W + i] = blend(px[j * W + i], pc); }
}
static void line(double x0, double y0, double x1, double y1, double wdt, uint32_t c) {   /* anti-aliased thick line */
    int minx = (int)fmin(x0, x1) - wdt - 2, maxx = (int)fmax(x0, x1) + wdt + 2, miny = (int)fmin(y0, y1) - wdt - 2, maxy = (int)fmax(y0, y1) + wdt + 2;
    double dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy; if (l2 < 1e-6) l2 = 1e-6;
    for (int y = miny; y <= maxy; y++) for (int x = minx; x <= maxx; x++) { if (x < 0 || y < 0 || x >= W || y >= H) continue;
        double t = ((x - x0) * dx + (y - y0) * dy) / l2; if (t < 0) t = 0; if (t > 1) t = 1;
        double ex = x0 + t * dx - x, ey = y0 + t * dy - y, d = sqrt(ex * ex + ey * ey), cov = wdt / 2 + 0.5 - d; if (cov <= 0) continue; if (cov > 1) cov = 1;
        unsigned a = (unsigned)((c >> 24) * cov);
        uint32_t pc = a << 24 | ((c >> 16 & 255) * a / 255) << 16 | ((c >> 8 & 255) * a / 255) << 8 | ((c & 255) * a / 255);
        px[y * W + x] = blend(px[y * W + x], pc); }
}

/* rotated platter with bilinear sampling (premultiplied), then the fixed blue strobe lamp on the silver dots */
static void platter_draw(const img_t *im, int ox, int oy, double ang) {
    double c = cos(ang), s = sin(ang), cx = im->w / 2.0, cy = im->h / 2.0, R = cx - 0.5;
    for (int j = 0; j < im->h; j++) { int yy = oy + j; if (yy < 0 || yy >= H) continue; double dy = j + 0.5 - cy;
        for (int i = 0; i < im->w; i++) { double dx = i + 0.5 - cx; if (dx * dx + dy * dy > R * R) continue;
            double sx = c * dx + s * dy + cx - 0.5, sy = -s * dx + c * dy + cy - 0.5; int x0 = (int)floor(sx), y0 = (int)floor(sy); double fx = sx - x0, fy = sy - y0;
            if (x0 < 0 || y0 < 0 || x0 + 1 >= im->w || y0 + 1 >= im->h) continue;
            const uint32_t *p = im->p + y0 * im->w + x0; uint32_t a = p[0], b = p[1], cc = p[im->w], d = p[im->w + 1]; uint32_t out = 0;
            for (int k = 0; k < 32; k += 8) { double v = ((a >> k & 255) * (1 - fx) + (b >> k & 255) * fx) * (1 - fy) + ((cc >> k & 255) * (1 - fx) + (d >> k & 255) * fx) * fy; out |= (uint32_t)(v + 0.5) << k; }
            int xx = ox + i; if (xx >= 0 && xx < W) px[yy * W + xx] = blend(px[yy * W + xx], out); } }
}
typedef struct { int off; float w; } litpx;
static litpx *lit[2]; static int nlit[2];
static void lamp_prepare(int d, int pcx, int pcy, int lx, int ly) {   /* pixels of the dot band that the lamp reaches */
    lit[d] = malloc(sizeof(litpx) * 60000); nlit[d] = 0;
    for (int y = pcy - 175; y <= pcy + 175; y++) for (int x = pcx - 175; x <= pcx + 175; x++) {
        double r = hypot(x - pcx, y - pcy); if (r < 138 || r > 169) continue; double dl = hypot(x - lx, y - ly); if (dl > 165) continue;
        double f = pow(1 - dl / 165, 1.7); if (f < 0.01 || nlit[d] >= 60000) continue; lit[d][nlit[d]++] = (litpx){ y * W + x, (float)f }; }
}
static void lamp_draw(int d) {
    for (int k = 0; k < nlit[d]; k++) { uint32_t p = px[lit[d][k].off]; double f = lit[d][k].w;
        int r = p >> 16 & 255, g = p >> 8 & 255, b = p & 255, lum = (r + g + b) / 3; if (lum < 70) continue; double m = f * (lum - 70) / 185.0;
        int nr = r * (1 - 0.55 * m) + 40 * m, ng = g * (1 - 0.15 * m) + 150 * m, nb = b + 255 * m; px[lit[d][k].off] = 0xFF000000u | (nr > 255 ? 255 : nr) << 16 | (ng > 255 ? 255 : ng) << 8 | (nb > 255 ? 255 : nb); }
}

/* ================================================================ text (Inter) */
static stbtt_fontinfo ft[2];
typedef struct { int ch, size, wt, w, h, xo, yo, adv; unsigned char *bm; } glyph;
static glyph gc[600]; static int ngc;
static glyph *gl(int ch, int size, int wt) {
    for (int i = 0; i < ngc; i++) if (gc[i].ch == ch && gc[i].size == size && gc[i].wt == wt) return &gc[i];
    if (ngc >= 600) ngc = 0;
    glyph *g = &gc[ngc++]; float sc = stbtt_ScaleForPixelHeight(&ft[wt], size); int adv, lsb; stbtt_GetCodepointHMetrics(&ft[wt], ch, &adv, &lsb);
    g->ch = ch; g->size = size; g->wt = wt; g->adv = (int)(adv * sc + 0.5);
    g->bm = stbtt_GetCodepointBitmap(&ft[wt], 0, sc, ch, &g->w, &g->h, &g->xo, &g->yo); return g;
}
static int text_w(const char *s, int size, int wt) { int w = 0; for (; *s; s++) w += gl((unsigned char)*s, size, wt)->adv; return w; }
static void text(int x, int y, const char *s, int size, int wt, uint32_t c, int align, int maxw) {   /* y = baseline; align 0 left 1 centre 2 right */
    char b[256]; snprintf(b, sizeof b, "%s", s);
    if (maxw > 0 && text_w(b, size, wt) > maxw) { int n = strlen(b); while (n > 2 && text_w(b, size, wt) > maxw) { b[--n] = 0; if (n > 2) { b[n-1] = '.'; b[n-2] = '.'; } } }
    int w = text_w(b, size, wt); if (align == 1) x -= w / 2; else if (align == 2) x -= w;
    for (const char *p = b; *p; p++) { glyph *g = gl((unsigned char)*p, size, wt);
        for (int j = 0; j < g->h; j++) { int yy = y + g->yo + j; if (yy < 0 || yy >= H) continue;
            for (int i = 0; i < g->w; i++) { int xx = x + g->xo + i; if (xx < 0 || xx >= W) continue; unsigned a = g->bm[j * g->w + i] * (c >> 24) / 255; if (!a) continue;
                uint32_t pc = a << 24 | ((c >> 16 & 255) * a / 255) << 16 | ((c >> 8 & 255) * a / 255) << 8 | ((c & 255) * a / 255); px[yy * W + xx] = blend(px[yy * W + xx], pc); } }
        x += g->adv; }
}

/* ================================================================ tracks + decks */
typedef struct { char name[200], path[600]; int mp3; } entry;
static entry *tl; static int ntl, tpage, tcur, sel_deck;
static int cmp_e(const void *a, const void *b) { return strcasecmp(((const entry *)a)->name, ((const entry *)b)->name); }
static void scan_tab(void);
static int rescan;
static void scan_tracks(void) { rescan = 1; scan_tab(); }   /* 1.40: the open tab of the load popup */

typedef struct {
    /* track (audio thread reads; loader swaps under lock) */
    int16_t *pcm; long frames; int sr; char name[200]; float wf[446]; int loading;
    double pos;               /* in track frames */
    double vel;               /* platter speed, 1 = nominal 33/45 at 0 pitch */
    int playing, rpm45, x2; double pitch;   /* pitch -1..1 of range */
    int touch; double touch_vel, touch_ang; double touch_t;   /* finger on the record */
    double ang;               /* platter angle (radians) */
    double cue[4]; int cueset[4];
    int keylock; double mcue; int mcue_prev;   /* 1.7 */
    int lock; double lock_corr, lock_next;     /* 1.27 kick lock: follower, speed factor, position of the next check */
    double zoom, vcen; int vfollow;           /* 1.9: track picture zoom */
    int pend; double pend_pos, pend_ph;       /* 1.15: cue waiting for the other deck's beat */
    double anchor; int has_anchor;            /* 1.18: where this deck was last started = its beat 1 */
    double bpm, beat0;        /* detected tempo of the track at 0 pitch, first beat (track frames) */
    float peak;
    int loop, jn; double la, lb, lbeats, jp;   /* LOOP ON */
} deck_t;
static deck_t dk[2];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
/* mixer */
static double m_fx[2] = { 0, 0 };   /* 1.30 FX send per deck */
static volatile int kn_touch[16]; static volatile long long kn_t;   /* 1.30 Q-link touched / last change */
static double m_trim[2] = { 0.5, 0.5 }, m_hi[2] = { 0.5, 0.5 }, m_mid[2] = { 0.5, 0.5 }, m_low[2] = { 0.5, 0.5 }, m_filt[2] = { 0.5, 0.5 }, m_fad[2] = { 0.8, 0.8 }, m_x = 0.5, m_master = 0.3;
static int m_cue[2];
static float vu_l, vu_r;
static char msg[160]; static long long msg_t;
static void say(const char *f, ...) { va_list ap; va_start(ap, f); vsnprintf(msg, sizeof msg, f, ap); va_end(ap); msg_t = now_ms(); L("say: %s", msg); }


/* ---- tempo: low-band onset envelope at ~400 Hz, autocorrelation over 70-180 BPM (leaning to 90-150), then the beat phase ---- */
static void bpm_detect(const int16_t *st, long n, unsigned sr, double *bpm_out, double *beat0_out) {
    *bpm_out = 0; *beat0_out = 0; if (!sr || n < (long)sr * 8) return;
    int hop = (int)(sr / 400); long a = n / 10; if (a > (long)sr * 10) a = sr * 10; long b = a + (long)sr * 90; if (b > n) b = n;
    long nf = (b - a) / hop; if (nf < 2000) return;
    double *sq = calloc(b - a + 1, sizeof(double)), lp = 0, k = 1 - exp(-2 * M_PI * 160.0 / sr); const int WIN = 1024;   /* low band energy over ~23 ms windows */
    for (long s = a; s < b; s++) { double x = (st[s*2] + st[s*2+1]) / 65536.0; lp += k * (x - lp); sq[s - a + 1] = sq[s - a] + lp * lp; }
    float *env = calloc(nf, sizeof(float)), *on = calloc(nf, sizeof(float));
    for (long f = 0; f < nf; f++) { long c0 = f * hop, c1 = c0 + WIN; if (c1 > b - a) c1 = b - a; env[f] = (float)log(1 + 1000 * (sq[c1] - sq[c0]) / WIN); }
    free(sq);
    for (long f = 3; f < nf; f++) { float d = env[f] - env[f-3]; on[f] = d > 0 ? d : 0; }
    double fr = (double)sr / hop; int lmin = (int)(fr * 60 / 180), lmax = (int)(fr * 60 / 70) + 1; double best = -1; int bl = 0; double *ac = calloc(lmax + 2, sizeof(double));
    for (int L = lmin; L <= lmax + 1; L++) { double s = 0; for (long f = 0; f + L < nf; f++) s += on[f] * on[f + L]; ac[L] = s / (nf - L); }
    for (int L = lmin + 1; L <= lmax; L++) { double t = 60 * fr / L, w = exp(-0.5 * pow(log2(t / 122.0) / 0.9, 2)), sc = ac[L] * (0.6 + 0.4 * w);
        if (sc > best) { best = sc; bl = L; } }
    if (!bl) { free(env); free(on); free(ac); return; }
    double y0 = ac[bl - 1], y1 = ac[bl], y2 = ac[bl + 1], den = y0 - 2 * y1 + y2, Lf = bl + (fabs(den) > 1e-12 ? 0.5 * (y0 - y2) / den : 0);
    double bpm = 60 * fr / Lf; double P = Lf; double bp = 0; double bestp = -1;
    for (int ph = 0; ph < (int)P; ph++) { double s = 0; for (double f = ph; f < nf; f += P) s += on[(long)f]; if (s > bestp) { bestp = s; bp = ph; } }
    double beat0 = a + bp * hop + 0.65 * WIN; double blen = 60.0 * sr / bpm; beat0 = fmod(beat0, blen);
    free(env); free(on); free(ac);
    /* 1.26: fine-tune over the whole track - onset strength of the low band at every 2.5 ms, then the beat length (+-0.6 BPM, 0.001 steps)
       and start that put the most onset on the grid lines */
    { long N = n / hop; float *o2 = calloc(N + 2, sizeof(float)); if (o2) { double lp2 = 0, kk = k, e = 0, ep[4] = { 0 };
        for (long f = 0; f < N; f++) { double acc = 0; for (long s = f * hop; s < (f + 1) * hop; s++) { double x = (st[s*2] + st[s*2+1]) / 65536.0; lp2 += kk * (x - lp2); acc += lp2 * lp2; }
            e = log(1 + 1000 * acc / hop); double d = e - ep[0]; o2[f] = d > 0 ? (float)d : 0; ep[0] = ep[1]; ep[1] = ep[2]; ep[2] = e; }
        double bestS = -1, bestB = bpm, bestPh = 0;
        for (int pass = 0; pass < 2; pass++) { double lo = pass ? bestB - 0.02 : bpm - 0.6, hi = pass ? bestB + 0.02 : bpm + 0.6, step = pass ? 0.001 : 0.01;
            for (double tb = lo; tb <= hi; tb += step) { double P = 60.0 * fr / tb; int nph = (int)P;
                for (int ph = 0; ph < nph; ph++) { double sc = 0; for (double f = ph; f < N - 1; f += P) { long i = (long)f; double u = f - i; sc += o2[i] * (1 - u) + o2[i + 1] * u; }
                    if (sc > bestS) { bestS = sc; bestB = tb; bestPh = ph; } } } }
        L("tempo: first guess %.2f BPM, whole-track fine-tune %.3f BPM", bpm, bestB);
        bpm = bestB; double blen2 = 60.0 * sr / bpm; beat0 = fmod(bestPh * hop - 2.0 * hop, blen2); if (beat0 < 0) beat0 += blen2;
        free(o2); } }
    *bpm_out = bpm; *beat0_out = beat0;
}
static long long sync_t[2];
static void wview(deck_t *k, double *st, double *sp) {   /* 1.9: which part of the track the picture shows */
    double z = k->zoom < 1 ? 1 : k->zoom, span = k->frames / z, c = k->vfollow || z <= 1 ? k->pos : k->vcen, a = c - span / 2;
    if (a > k->frames - span) a = k->frames - span; if (a < 0) a = 0; *st = a; *sp = span > 1 ? span : 1;
}
static float wpeak(deck_t *k, double a, double b) {
    long i0 = (long)a, i1 = (long)b; if (i1 <= i0) i1 = i0 + 1; if (i1 > k->frames) i1 = k->frames; long step = (i1 - i0) / 48; if (step < 1) step = 1; int mx = 0;
    for (long i = i0; i < i1; i += step) { int v = abs(k->pcm[i * 2]) + abs(k->pcm[i * 2 + 1]); if (v > mx) mx = v; } return mx / 65536.0f;
}
static const uint32_t CUECOL[4] = { 0xFFE8EAFFu, 0xFF2F55FFu, 0xFF2FE0E0u, 0xFFB26BFFu };   /* 1.22: white, Fullban dark blue, cyan, purple */
#define KEYCOL 0xFFFFD23Bu   /* 1.23: KEY yellow */
#define SYNCCOL 0xFF2FD16Bu  /* 1.23: SYNC green */
#define GMAX 48
static double gm[2][GMAX]; static int gmn[2];   /* 1.29 grid markers (frames), sorted; changed under mu */
static int ge = -1, ge_follow = 1, ge_metro, ge_sel = -1, ge_ti = -1, ge_dirty; static double ge_secs = 4, ge_cen;   /* 1.29 GRID EDIT: deck open (-1 = closed) */
static void ge_draw(void);
/* ================= 1.29 GRID: markers bend the beat grid ================= */
static double g_bl(deck_t *k) { return 60.0 * k->sr / (k->bpm > 0 ? k->bpm : 120); }
static double g_seg(int d, int i, int *nb) {   /* beat length between marker i and i+1 */
    deck_t *k = &dk[d]; double bl = g_bl(k), span = gm[d][i + 1] - gm[d][i]; int n = (int)floor(span / bl + 0.5); if (n < 1) n = 1; if (nb) *nb = n; return span / n;
}
static double gbeat(int d, double fr) {   /* beat number at a frame (whole numbers = beats) */
    deck_t *k = &dk[d]; int n = gmn[d];
    if (!n) { double ref = k->has_anchor ? k->anchor : k->beat0; return (fr - ref) / g_bl(k); }
    if (n == 1 || fr <= gm[d][0]) { double L = n > 1 ? g_seg(d, 0, NULL) : g_bl(k); return (fr - gm[d][0]) / L; }
    double B = 0; for (int i = 0; i < n - 1; i++) { int nb; double L = g_seg(d, i, &nb); if (fr <= gm[d][i + 1]) return B + (fr - gm[d][i]) / L; B += nb; }
    return B + (fr - gm[d][n - 1]) / g_seg(d, n - 2, NULL);
}
static double gframe(int d, double b) {   /* frame of beat number b */
    deck_t *k = &dk[d]; int n = gmn[d];
    if (!n) { double ref = k->has_anchor ? k->anchor : k->beat0; return ref + b * g_bl(k); }
    if (n == 1 || b <= 0) { double L = n > 1 ? g_seg(d, 0, NULL) : g_bl(k); return gm[d][0] + b * L; }
    double B = 0; for (int i = 0; i < n - 1; i++) { int nb; double L = g_seg(d, i, &nb); if (b <= B + nb) return gm[d][i] + (b - B) * L; B += nb; }
    return gm[d][n - 1] + (b - B) * g_seg(d, n - 2, NULL);
}
static double gbpm(int d, double fr) {   /* local tempo at a frame */
    deck_t *k = &dk[d]; int n = gmn[d]; if (n < 2) return k->bpm;
    int i = 0; while (i < n - 2 && fr > gm[d][i + 1]) i++; return 60.0 * k->sr / g_seg(d, i, NULL);
}
static int sync_user;   /* 1.27: 1 = SYNC pressed by hand (pad/button/screen) */
static void do_sync(int d) {
    deck_t *me = &dk[d], *ot = &dk[!d];
    if (me->lock && sync_user && now_ms() - sync_t[d] > 800) { me->lock = 0; me->lock_corr = 1; sync_t[d] = 0; say("Deck %c unlocked", 'A' + d); return; }   /* 1.27: SYNC again = let go */
    if (!me->pcm || me->bpm <= 0) { say("Deck %c: no tempo yet", 'A' + d); return; }
    if (!ot->pcm || ot->bpm <= 0) { say("Load a track on deck %c to sync to", 'A' + !d); return; }
    double obpm = gbpm(!d, ot->pos) * (1 + ot->pitch * (ot->x2 ? 0.16 : 0.08)), pct = obpm / gbpm(d, me->pos) - 1;   /* 1.29: local tempos */
    if (fabs(pct) > 0.16) { say("Tempos too far apart (%.0f vs %.0f BPM)", me->bpm, obpm); return; }
    pthread_mutex_lock(&mu);
    if (fabs(pct) > 0.08) me->x2 = 1;
    double range = me->x2 ? 0.16 : 0.08; me->pitch = pct / range;
    if (ot->vel > 0.3) {   /* line the beats up with the other deck */
        double ph = fmod(gbeat(!d, ot->pos), 1.0); if (ph < 0) ph += 1;   /* 1.29: marked grid, else from where each was started (1.28) */
        double cur = gbeat(d, me->pos), nb = floor(cur) + ph; if (nb - cur > 0.5) nb -= 1; if (cur - nb > 0.5) nb += 1;
        double np = gframe(d, nb); if (np >= 0 && np < me->frames) me->pos = np;
        L("sync %c: lined up from %s / %s", 'A' + d, gmn[d] ? "its markers" : me->has_anchor ? "its cue" : "grid", gmn[!d] ? "other's markers" : ot->has_anchor ? "other's cue" : "other's grid"); }
    me->lock = 1; if (ot->lock) ot->lock = 0;   /* 1.29: keep following the other deck's local tempo */
    pthread_mutex_unlock(&mu);
    sync_t[d] = now_ms(); say("Deck %c synced to %.2f BPM", 'A' + d, obpm);
}


/* 1.2: start lands on the beat - if the other deck is playing, this deck jumps to the nearest spot whose beat lines up with it */
static void beat_snap(int d) {
    deck_t *me = &dk[d], *ot = &dk[!d];
    if (!me->pcm || me->bpm <= 0 || !ot->pcm || ot->bpm <= 0 || ot->vel < 0.3) return;
    /* 1.28: the other deck's beat counted from where IT was started; this deck's current spot (usually a cue on a kick) counts as a beat */
    double ph = fmod(gbeat((int)(ot - dk), ot->pos), 1.0); if (ph < 0) ph += 1;   /* 1.29 */
    if (gmn[d]) { double cur = gbeat(d, me->pos), nb = floor(cur) + ph; if (nb - cur > 0.5) nb -= 1; if (cur - nb > 0.5) nb += 1; double np = gframe(d, nb); if (np >= 0 && np < me->frames) me->pos = np; return; }
    if (ph > 0.5) ph -= 1;
    double bm = 60.0 * me->sr / me->bpm, np = me->pos + ph * bm; if (np < 0) np += bm; if (np >= 0 && np < me->frames) me->pos = np;
}
static void start_stop(int d) {
    pthread_mutex_lock(&mu); deck_t *k = &dk[d];
    if (k->pend) { k->pend = 0; pthread_mutex_unlock(&mu); return; }   /* 1.15: PLAY/STOP cancels a cue waiting for the beat */
    if (!k->playing) { beat_snap(d); k->playing = 1; k->vfollow = 1; k->anchor = k->pos; k->has_anchor = 1; } else k->playing = 0;
    pthread_mutex_unlock(&mu);
}

typedef struct { int d; char path[600], name[200]; int mp3; } loadjob;
static char deck_path[2][600];   /* 1.23: the loaded track's file, for its .cues */
static void cues_file(const char *track, char *out, size_t n) { const char *b = strrchr(track, '/'); b = b ? b + 1 : track; snprintf(out, n, "%s/.cues/%s.cues", TRACKDIR, b); }
static void cues_load(int d) {   /* lock held */
    gmn[d] = 0; char f[800]; cues_file(deck_path[d], f, sizeof f); FILE *fp = fopen(f, "r"); if (!fp) return; int q, got = 0; double p; char ln[100];
    while (fgets(ln, sizeof ln, fp)) {
        if (ln[0] == 'm') { if (sscanf(ln + 1, "%lf", &p) == 1 && p >= 0 && p < dk[d].frames && gmn[d] < GMAX) gm[d][gmn[d]++] = p; }   /* 1.29 grid marker */
        else if (sscanf(ln, "%d %lf", &q, &p) == 2 && q >= 0 && q < 4 && p >= 0 && p < dk[d].frames) { dk[d].cue[q] = p; dk[d].cueset[q] = 1; got++; } }
    fclose(fp); if (got || gmn[d]) L("deck %c: %d saved cues, %d grid markers loaded", 'A' + d, got, gmn[d]);
}
static void say(const char *fmt, ...);
static long long save_t;   /* 1.46 */
static void cues_save(void) {
    save_t = now_ms();
    char dir[700]; snprintf(dir, sizeof dir, "%s/.cues", TRACKDIR); mkdir(dir, 0755); int n = 0;
    pthread_mutex_lock(&mu);
    for (int d = 0; d < 2; d++) { if (!dk[d].pcm || !deck_path[d][0]) continue; char f[800]; cues_file(deck_path[d], f, sizeof f); FILE *fp = fopen(f, "w"); if (!fp) continue;
        for (int q = 0; q < 4; q++) if (dk[d].cueset[q]) fprintf(fp, "%d %.1f\n", q, dk[d].cue[q]);
        for (int i = 0; i < gmn[d]; i++) fprintf(fp, "m %.1f\n", gm[d][i]); fclose(fp); n++; }
    pthread_mutex_unlock(&mu); sync(); say(n ? "Cue markers saved - they come back when the track is loaded" : "Nothing to save - load a track first"); L("cues saved (%d decks)", n);
}
/* ================================================================ 1.40 STEMS SCREEN (11 Dec 2026, src-1211h-decks-stems) */
/* stem files: TRACKDIR/.stems/<track file name without extension>/{drums,bass,melody,vocals}.wav - written by step 2 (Decks asks
 * the MPC to split). Any that are there are drawn + played; a part not split yet is drawn grey. */
#define WV_X 44
#define WV_W 1220
#define WV_H 68
static const int WV_Y[2] = { 648, 724 };
static const char *STEMNAME[4] = { "Drums", "Bass", "Melody", "Vocals" }, *STEMFILE[4] = { "drums", "bass", "melody", "vocals" };
static const uint32_t STEMCOL[4] = { 0xFF4A96FFu, 0xFFA06EFFu, 0xFF3CDCF5u, 0xFFF0F2F8u };   /* drums blue, bass purple, melody cyan, vocals white */
static const uint8_t GRLO[6][3] = { { 30, 90, 220 }, { 95, 55, 200 }, { 10, 150, 185 }, { 165, 172, 190 }, { 40, 110, 230 }, { 60, 66, 78 } };   /* 4 = whole mix, 5 = not split yet */
static const uint8_t GRHI[6][3] = { { 110, 180, 255 }, { 185, 140, 255 }, { 120, 240, 255 }, { 255, 255, 255 }, { 170, 215, 255 }, { 130, 138, 150 } };
typedef struct { int16_t *pcm[4]; long n[4]; float *env[5]; long nenv; double blk, gain; int have; long done;
    int growing; long frames; FILE *gf[4]; char dir[700], state[24], msg[100]; long long t_gain; } stems_t;   /* 1.42: growing = the MPC is splitting it now */
static pthread_mutex_t gmu[2] = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER };   /* 1.42: the stems of a deck while they grow / are swapped */
#define DS_REQ "/run/fullban-decks/split"
static void env_fill(float *e, const int16_t *st, long n, double blk, long b0, long b1) {
    for (long b = b0; b < b1; b++) { long a = (long)(b * blk), z = (long)((b + 1) * blk); if (z > n) z = n; double s = 0; int pk = 0;
        for (long i = a; i < z; i++) { int v = (st[i * 2] + st[i * 2 + 1]) / 2; s += (double)v * v; if (abs(v) > pk) pk = abs(v); }
        e[b * 2] = z > a ? (float)(sqrt(s / (z - a)) / 32768.0) : 0; e[b * 2 + 1] = pk / 32768.0f; } }
static int split_state(const char *dir, char *st, size_t cap, long *done, long *tot, char *msg, size_t mcap) {
    char p[800]; snprintf(p, sizeof p, "%s/.split", dir); FILE *f = fopen(p, "r"); if (!f) return 0; char l[300] = ""; if (!fgets(l, sizeof l, f)) l[0] = 0; fclose(f);
    char a[24] = ""; long x = 0, y = 0; int sr = 0, k = 0; if (sscanf(l, "%23s %ld %ld %d %n", a, &x, &y, &sr, &k) < 4) return 0;
    snprintf(st, cap, "%s", a); if (done) *done = x; if (tot) *tot = y; if (msg) { snprintf(msg, mcap, "%s", l + k); msg[strcspn(msg, "\r\n")] = 0; } return 1; }   /* env: rms,peak pairs per block; 4 = whole mix */
static stems_t stx[2];               /* swapped under mu */
static int stem_on[2][4] = { { 1, 1, 1, 1 }, { 1, 1, 1, 1 } };
static double stem_w[2];   /* 1.43: 0 = the track, 1 = the sum of the stems that are on */
static double stem_g[2][4] = { { 1, 1, 1, 1 }, { 1, 1, 1, 1 } };
static double wv_secs[2] = { 8, 8 };   /* how many seconds the big waveform shows */
static void stem_base(const char *path, char *o, size_t n) { const char *b = strrchr(path, '/'); b = b ? b + 1 : path; snprintf(o, n, "%s", b); char *e = strrchr(o, '.'); if (e) *e = 0; }
static int stem_find(const char *path, int i, char *o, size_t n) { static const char *MP[4] = { "Drums", "Bass", "Other", "Vocals" }; char b[300]; stem_base(path, b, sizeof b);
    snprintf(o, n, "%s/%s/%s.wav", STEMDIR, b, STEMFILE[i]); if (!access(o, R_OK)) return 1;
    snprintf(o, n, "%.*s/%s - %s.wav", (int)(strrchr(path, '/') ? strrchr(path, '/') - path : 0), path, b, MP[i]); if (!access(o, R_OK)) return 1;
    snprintf(o, n, "%s/Stems/%s - %s.wav", TRACKDIR, b, MP[i]); return !access(o, R_OK); }
static int stems_count(const char *path) { char b[300], f[900]; stem_base(path, b, sizeof b); int c = 0;
    { char p[900], l[40] = ""; snprintf(p, sizeof p, "%s/%s/.split", STEMDIR, b); FILE *fp = fopen(p, "r"); if (fp) { if (!fgets(l, sizeof l, fp)) l[0] = 0; fclose(fp); if (strncmp(l, "done", 4)) return 0; } }   /* 1.42 */
    for (int i = 0; i < 4; i++) c += stem_find(path, i, f, sizeof f); return c; }
static float *env_make(const int16_t *st, long n, double blk, long nb) {
    float *e = calloc((size_t)nb * 2, sizeof(float)); if (!e) return NULL;
    for (long b = 0; b < nb; b++) { long a = (long)(b * blk), z = (long)((b + 1) * blk); if (z > n) z = n; double s = 0; int pk = 0;
        for (long i = a; i < z; i++) { int v = (st[i * 2] + st[i * 2 + 1]) / 2; s += (double)v * v; if (abs(v) > pk) pk = abs(v); }
        e[b * 2] = z > a ? (float)(sqrt(s / (z - a)) / 32768.0) : 0; e[b * 2 + 1] = pk / 32768.0f; }
    return e;
}
static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? -1 : x > y; }
static void stems_build(stems_t *s, const int16_t *mix, long frames, unsigned sr, const char *path, int d) {   /* loader thread, no lock */
    memset(s, 0, sizeof *s); s->blk = sr / 400.0; s->nenv = (long)(frames / s->blk) + 1; s->env[4] = env_make(mix, frames, s->blk, s->nenv);
    char b[300], f[900]; stem_base(path, b, sizeof b); s->done = frames; s->frames = frames; snprintf(s->dir, sizeof s->dir, "%s/%s", STEMDIR, b);
    { char st[24] = ""; long dn = 0, tt = 0; int have_state = split_state(s->dir, st, sizeof st, &dn, &tt, NULL, 0);   /* 1.42: ask the MPC unless a finished split is there */
      int finished = stems_count(path) == 4; (void)have_state;
      if (!finished && !access(DS_REQ "/ready", F_OK)) {
        for (int i = 0; i < 4; i++) { snprintf(f, sizeof f, "%s/%s.wav", s->dir, STEMFILE[i]); unlink(f); } snprintf(f, sizeof f, "%s/.split", s->dir); unlink(f);
        for (int i = 0; i < 4; i++) { s->pcm[i] = calloc((size_t)frames * 2, sizeof(int16_t)); s->env[i] = calloc((size_t)s->nenv * 2, sizeof(float)); }
        if (s->pcm[0] && s->pcm[1] && s->pcm[2] && s->pcm[3] && s->env[0] && s->env[1] && s->env[2] && s->env[3]) {
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); char q[300], q2[300];
            snprintf(q, sizeof q, "%s/%015lld-%c.req.tmp", DS_REQ, (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000, 'A' + d); snprintf(q2, sizeof q2, "%.*s", (int)strlen(q) - 4, q);
            FILE *fp = fopen(q, "w"); if (fp) { fprintf(fp, "%s\n%s\n", path, s->dir); fclose(fp); rename(q, q2); }
            s->growing = 1; s->have = 4; s->done = 0; snprintf(s->state, sizeof s->state, "asked"); s->gain = 1;
            { float *t = malloc(sizeof(float) * s->nenv); long m = 0; if (t) { for (long k = 0; k < s->nenv; k++) if (s->env[4][k * 2] > 0.002f) t[m++] = s->env[4][k * 2];   /* first guess: from the mix */
                if (m) { qsort(t, m, sizeof(float), cmpf); float p = t[(long)(m * 0.98)]; s->gain = p > 0.01f ? 0.55 / p : 20; } free(t); } }
            L("stems for %s: asked the MPC (%s)", b, q2); return; }
        for (int i = 0; i < 4; i++) { free(s->pcm[i]); s->pcm[i] = 0; free(s->env[i]); s->env[i] = 0; } } }
    for (int i = 0; i < 4; i++) { stem_find(path, i, f, sizeof f); unsigned ch = 0, r = 0; drwav_uint64 n = 0;
        int16_t *p = drwav_open_file_and_read_pcm_frames_s16(f, &ch, &r, &n, NULL); if (!p) { s->done = 0; continue; }
        if (r != sr || !ch || !n) { L("stem %s: %u Hz / %u ch - not used (track %u Hz)", f, r, ch, sr); drwav_free(p, NULL); s->done = 0; continue; }
        if ((long)n > frames) n = frames; int16_t *q = malloc((size_t)n * 4);
        if (q) for (drwav_uint64 k = 0; k < n; k++) { q[k * 2] = p[k * ch]; q[k * 2 + 1] = p[k * ch + (ch > 1)]; }
        drwav_free(p, NULL); if (!q) { s->done = 0; continue; }
        s->pcm[i] = q; s->n[i] = n; s->have++; if ((long)n < s->done) s->done = n;
        s->env[i] = env_make(q, n, s->blk, s->nenv); }
    if (s->have < 4) s->done = 0;   /* drawn grey until all four are there */
    /* display gain: the loud end (98th percentile) of the stacked size -> 0.8 of the half height */
    float *t = malloc(sizeof(float) * s->nenv); long m = 0;
    if (t) { for (long k = 0; k < s->nenv; k++) { float v = 0; if (s->have == 4) for (int i = 0; i < 4; i++) v += s->env[i] ? s->env[i][k * 2] : 0; else v = s->env[4] ? s->env[4][k * 2] : 0; if (v > 0.002f) t[m++] = v; }
        if (m) { qsort(t, m, sizeof(float), cmpf); float p98 = t[(long)(m * 0.98)]; s->gain = p98 > 0.01f ? 0.8 / p98 : 20; } else s->gain = 1; free(t); }
    L("stems for %s: %d of 4 (%.1f s of %.1f), display gain %.2f", b, s->have, (double)s->done / sr, (double)frames / sr, s->gain);
}
static void stems_free(stems_t *s) { for (int i = 0; i < 4; i++) { free(s->pcm[i]); if (s->gf[i]) fclose(s->gf[i]); } for (int i = 0; i < 5; i++) free(s->env[i]); memset(s, 0, sizeof *s); }
static inline void env_at(const stems_t *s, int i, double f0, double f1, float *rms, float *pk) {
    *rms = *pk = 0; if (!s->env[i]) return; long b0 = (long)(f0 / s->blk), b1 = (long)(f1 / s->blk); if (b1 < b0) b1 = b0;
    if (b0 < 0) b0 = 0; if (b1 >= s->nenv) b1 = s->nenv - 1; for (long b = b0; b <= b1; b++) { if (s->env[i][b * 2] > *rms) *rms = s->env[i][b * 2]; if (s->env[i][b * 2 + 1] > *pk) *pk = s->env[i][b * 2 + 1]; }
}

static void stems_grow(int d) {   /* 1.42: main loop every 0.4 s - read what the MPC has added to the stem files */
    pthread_mutex_lock(&gmu[d]); stems_t *s = &stx[d];
    if (!s->growing) { pthread_mutex_unlock(&gmu[d]); return; }
    char st[24] = "", msg[100] = ""; long sd = 0, stt = 0; int hs = split_state(s->dir, st, sizeof st, &sd, &stt, msg, sizeof msg);
    long mind = s->frames;
    for (int i = 0; i < 4; i++) { char f[900]; snprintf(f, sizeof f, "%s/%s.wav", s->dir, STEMFILE[i]);
        if (!s->gf[i] && hs) s->gf[i] = fopen(f, "rb");
        if (s->gf[i]) { struct stat sb; if (!fstat(fileno(s->gf[i]), &sb)) { long av = (long)((sb.st_size - 44) / 4); if (av > s->frames) av = s->frames; long n0 = s->n[i];
            if (av > n0 && !fseek(s->gf[i], 44 + n0 * 4, SEEK_SET)) { size_t got = fread(s->pcm[i] + n0 * 2, 4, av - n0, s->gf[i]); long n1 = n0 + (long)got;
                long b0 = (long)(n0 / s->blk), b1 = n1 >= s->frames ? s->nenv : (long)(n1 / s->blk); if (b1 > s->nenv) b1 = s->nenv;
                if (b1 > b0) env_fill(s->env[i], s->pcm[i], n1, s->blk, b0, b1);
                __atomic_store_n(&s->n[i], n1, __ATOMIC_RELEASE); } } }
        if (s->n[i] < mind) mind = s->n[i]; }
    s->done = mind; if (hs) { snprintf(s->state, sizeof s->state, "%s", st); snprintf(s->msg, sizeof s->msg, "%s", msg); }
    long long t = now_ms();
    if (s->done > s->frames / 20 && t - s->t_gain > 3000) { s->t_gain = t; long nb = (long)(s->done / s->blk), m = 0; float *tt = malloc(sizeof(float) * (nb / 4 + 1));   /* display gain from the split part */
        if (tt) { for (long k = 0; k < nb; k += 4) { float v = 0; for (int i = 0; i < 4; i++) v += s->env[i][k * 2]; if (v > 0.002f) tt[m++] = v; }
            if (m > 20) { qsort(tt, m, sizeof(float), cmpf); float p = tt[(long)(m * 0.98)]; if (p > 0.01f) s->gain = 0.8 / p; } free(tt); } }
    int end = hs && strcmp(st, "running") && strcmp(st, "asked");
    if (end && (strcmp(st, "done") || s->done >= s->frames)) { s->growing = 0; for (int i = 0; i < 4; i++) if (s->gf[i]) { fclose(s->gf[i]); s->gf[i] = 0; }
        L("deck %c stems %s: %.1f of %.1f s %s", 'A' + d, st, s->done / (s->blk * 400), s->frames / (s->blk * 400), msg); }
    pthread_mutex_unlock(&gmu[d]);
}
typedef struct { double bpm, secs; int stems, hasdir; } tinfo; static tinfo *tin;
static double stems_gb; static int del_arm = -1; static long long del_t;   /* 1.44: delete stems (-2 = all) */
static int stems_busy(const char *dir) { for (int d = 0; d < 2; d++) if (stx[d].growing && !strcmp(stx[d].dir, dir)) return 1; return 0; }
static void rm_dir(const char *dir) { DIR *dd = opendir(dir); if (!dd) return; struct dirent *e; char p[900];
    while ((e = readdir(dd))) { if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue; snprintf(p, sizeof p, "%s/%s", dir, e->d_name); unlink(p); }
    closedir(dd); rmdir(dir); }
static double stems_du(void) { double t = 0; DIR *d = opendir(STEMDIR); if (!d) return 0; struct dirent *e; char p[900], q[1200];
    while ((e = readdir(d))) { if (e->d_name[0] == '.' && (!e->d_name[1] || e->d_name[1] == '.')) continue; snprintf(p, sizeof p, "%s/%s", STEMDIR, e->d_name);
        DIR *s2 = opendir(p); if (!s2) continue; struct dirent *f; while ((f = readdir(s2))) { struct stat sb; snprintf(q, sizeof q, "%s/%s", p, f->d_name); if (!stat(q, &sb) && S_ISREG(sb.st_mode)) t += sb.st_size; } closedir(s2); }
    closedir(d); return t / 1e9; }
static void info_file(const char *track, char *o, size_t n) { const char *b = strrchr(track, '/'); b = b ? b + 1 : track; snprintf(o, n, "%s/.cues/%s.info", TRACKDIR, b); }
static void info_save(const char *track, double bpm, double secs) { char f[900]; info_file(track, f, sizeof f); char dd[700]; snprintf(dd, sizeof dd, "%s/.cues", TRACKDIR); mkdir(dd, 0755);
    FILE *fp = fopen(f, "w"); if (fp) { fprintf(fp, "%.3f %.2f\n", bpm, secs); fclose(fp); } }
static void *loader(void *arg) {
    loadjob *j = arg; unsigned ch = 0, sr = 0; drwav_uint64 n = 0; int16_t *p = NULL;
    if (j->mp3) { drmp3_config cf; drmp3_uint64 nn = 0; p = drmp3_open_file_and_read_pcm_frames_s16(j->path, &cf, &nn, NULL); ch = cf.channels; sr = cf.sampleRate; n = nn; }
    else p = drwav_open_file_and_read_pcm_frames_s16(j->path, &ch, &sr, &n, NULL);
    if (!p || !n || !ch) { say("Could not read %s", j->name); pthread_mutex_lock(&mu); dk[j->d].loading = 0; pthread_mutex_unlock(&mu); free(j); return NULL; }
    int16_t *st = malloc((size_t)n * 4);
    for (drwav_uint64 i = 0; i < n; i++) { if (ch == 1) st[i*2] = st[i*2+1] = p[i]; else { st[i*2] = p[i*ch]; st[i*2+1] = p[i*ch+1]; } }
    if (j->mp3) drmp3_free(p, NULL); else drwav_free(p, NULL);
    float wf[446]; for (int c = 0; c < 446; c++) { long a = (long)(n * c / 446), b = (long)(n * (c + 1) / 446); int mx = 0;
        for (long i = a; i < b; i += 4) { int v = abs(st[i*2]) + abs(st[i*2+1]); if (v > mx) mx = v; } wf[c] = mx / 65536.0f; }
    double bpm = 0, beat0 = 0; bpm_detect(st, n, sr, &bpm, &beat0);
    stems_t ns; stems_build(&ns, st, (long)n, sr, j->path, j->d); stems_t os;   /* 1.40 */
    pthread_mutex_lock(&gmu[j->d]); pthread_mutex_lock(&mu); deck_t *d = &dk[j->d]; int16_t *old = d->pcm; os = stx[j->d]; stx[j->d] = ns; for (int i = 0; i < 4; i++) { stem_on[j->d][i] = 1; stem_g[j->d][i] = 1; } d->bpm = bpm; d->beat0 = beat0;
    d->pcm = st; d->frames = n; d->sr = sr; d->pos = 0; d->has_anchor = 0; d->pend = 0; d->loop = 0; d->jn = 0; memcpy(d->wf, wf, sizeof wf); snprintf(d->name, sizeof d->name, "%s", j->name);
    for (int k = 0; k < 4; k++) d->cueset[k] = 0; snprintf(deck_path[j->d], sizeof deck_path[j->d], "%s", j->path); cues_load(j->d); d->loading = 0; pthread_mutex_unlock(&mu);
    info_save(j->path, bpm, (double)n / sr); usleep(300000); stems_free(&os); pthread_mutex_unlock(&gmu[j->d]);   /* 1.40: old stems freed once the screen has moved on */
    free(old); L("deck %c: %s (%u Hz, %u ch, %.1f s, %.1f BPM, first beat %.3f s)", 'A' + j->d, j->name, sr, ch, (double)n / sr, bpm, beat0 / sr); free(j); return NULL;
}
static void load_track(int d, int i) {
    if (i < 0 || i >= ntl) return;
    if (dk[d].playing && dk[d].vel > 0.05) { say("Stop deck %c first", 'A' + d); return; }
    if (dk[d].loading) return;
    loadjob *j = malloc(sizeof *j); j->d = d; j->mp3 = tl[i].mp3; snprintf(j->path, sizeof j->path, "%s", tl[i].path); snprintf(j->name, sizeof j->name, "%s", tl[i].name);
    dk[d].loading = 1; pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED); pthread_create(&t, &a, loader, j);
}

/* ================================================================ audio engine */
typedef struct { double b0, b1, b2, a1, a2, z1[2], z2[2]; } bq;
static void bq_set(bq *f, int type, double fc, double q, double db) {   /* RBJ: 0 low shelf, 1 peak, 2 high shelf, 3 LP, 4 HP */
    double A = pow(10, db / 40), w = 2 * M_PI * fc / SR, cw = cos(w), sw = sin(w), al = sw / (2 * q), b0, b1, b2, a0, a1, a2;
    if (type == 1) { b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A; a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A; }
    else if (type == 0 || type == 2) { double sA = 2 * sqrt(A) * al, s = type == 0 ? 1 : -1;
        b0 = A * ((A + 1) - s * (A - 1) * cw + sA); b1 = 2 * s * A * ((A - 1) - s * (A + 1) * cw); b2 = A * ((A + 1) - s * (A - 1) * cw - sA);
        a0 = (A + 1) + s * (A - 1) * cw + sA; a1 = -2 * s * ((A - 1) + s * (A + 1) * cw); a2 = (A + 1) + s * (A - 1) * cw - sA; }
    else if (type == 3) { b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; }
    else { b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0; a0 = 1 + al; a1 = -2 * cw; a2 = 1 - al; }
    f->b0 = b0 / a0; f->b1 = b1 / a0; f->b2 = b2 / a0; f->a1 = a1 / a0; f->a2 = a2 / a0;
}
static inline double bq_run(bq *f, int c, double x) { double y = f->b0 * x + f->z1[c]; f->z1[c] = f->b1 * x - f->a1 * y + f->z2[c]; f->z2[c] = f->b2 * x - f->a2 * y; return y; }
static double dcx[2][2], dcy_in[2][2];
static bq eq[2][3], flt_l[2], flt_h[2]; static double flt_v[2], flt_wl[2], flt_wh[2], flt_set[2] = { 9, 9 }; static double eq_k[2][5] = { { -99 }, { -99 } };
static double eqdb(double v) { return v >= 0.5 ? (v - 0.5) * 12 : (v < 0.02 ? -60 : (v - 0.5) * 52); }   /* knob 0..1 -> -26 (kill) .. +6 dB */
static void eq_update(int c) {
    double k[5] = { m_hi[c], m_mid[c], m_low[c], m_filt[c], 0 };
    if (!memcmp(k, eq_k[c], sizeof k)) return; memcpy(eq_k[c], k, sizeof k);
    bq_set(&eq[c][0], 2, 3200, 0.7, eqdb(m_hi[c])); bq_set(&eq[c][1], 1, 1000, 0.7, eqdb(m_mid[c])); bq_set(&eq[c][2], 0, 220, 0.7, eqdb(m_low[c]));
}
static void flt_move(int c) {   /* every 32 samples: nearer to the knob */
    double t = m_filt[c] - 0.5, v = flt_v[c]; v += (t - v) * 0.04; if (fabs(t - v) < 1e-5) v = t; flt_v[c] = v; if (v == flt_set[c]) return; flt_set[c] = v;
    bq_set(&flt_l[c], 3, 20000 * pow(200 / 20000.0, v < 0 ? -v * 2 : 0), 0.9, 0); bq_set(&flt_h[c], 4, 20 * pow(6000 / 20.0, v > 0 ? v * 2 : 0), 0.9, 0); }
static inline double flt_run(int c, int ch, double x) { double a = bq_run(&flt_l[c], ch, x) - x, b = bq_run(&flt_h[c], ch, x) - x; return x + flt_wl[c] * a + flt_wh[c] * b; }
static inline double samp(const int16_t *p, long n, double pos, int c) {   /* cubic hermite */
    long i = (long)floor(pos); double t = pos - i; double y[4];
    for (int k = 0; k < 4; k++) { long j = i - 1 + k; y[k] = (j < 0 || j >= n) ? 0 : p[j * 2 + c] / 32768.0; }
    double c0 = y[1], c1 = 0.5 * (y[2] - y[0]), c2 = y[0] - 2.5 * y[1] + 2 * y[2] - 0.5 * y[3], c3 = 0.5 * (y[3] - y[0]) + 1.5 * (y[1] - y[2]);
    return ((c3 * t + c2) * t + c1) * t + c0;
}
/* recording */
static volatile int rec_on; static FILE *rec_f; static long rec_frames; static int16_t *rec_ring; static volatile unsigned rec_w, rec_r;
#define RECN (SR * 8)
/* 1.7 KEY lock: the record plays at speed v (so the pitch goes up by v); a two-tap rotating delay line brings it back down by 1/v.
 * 2048-sample (46 ms) window, two taps half a window apart, sin^2 crossfade - the classic tape-head shifter, clean over the +-16% range. */
#define KLN 8192
#define KLW 2048.0
static float kl_buf[2][2][KLN]; static int kl_w[2]; static double kl_ph[2], kl_mix[2];
static double kl_tap(int c, int ch, double dly) { double rp = kl_w[c] - 1 - dly; while (rp < 0) rp += KLN; int i0 = (int)rp; double f = rp - i0; return kl_buf[c][ch][i0 % KLN] * (1 - f) + kl_buf[c][ch][(i0 + 1) % KLN] * f; }
static void keylock_run(int c, deck_t *d, double *l, double *r) {
    double v = d->vel, want = d->keylock && !d->touch && v > 0.5 && fabs(v - 1) > 0.0005 ? 1 : 0;
    kl_mix[c] += (want - kl_mix[c]) * 0.0015;   /* ~15 ms */
    int w = kl_w[c]; kl_buf[c][0][w] = (float)*l; kl_buf[c][1][w] = (float)*r; kl_w[c] = (w + 1) % KLN;
    if (kl_mix[c] < 0.0005) { kl_ph[c] = 0.25; return; }
    double vv = v > 0.5 ? v : 1; kl_ph[c] += (1 - 1 / vv) / KLW; kl_ph[c] -= floor(kl_ph[c]);
    double p1 = kl_ph[c], p2 = p1 + 0.5; if (p2 >= 1) p2 -= 1;
    double g1 = sin(M_PI * p1), g2 = sin(M_PI * p2); g1 *= g1; g2 *= g2;
    double sl = kl_tap(c, 0, p1 * KLW) * g1 + kl_tap(c, 0, p2 * KLW) * g2, sr = kl_tap(c, 1, p1 * KLW) * g1 + kl_tap(c, 1, p2 * KLW) * g2;
    double m = kl_mix[c]; *l = *l * (1 - m) + sl * m; *r = *r * (1 - m) + sr * m;
}
static double beat_phase(deck_t *ot) {   /* 1.18 -> 1.29: the other deck's position in its beat (marked grid, else from where it was started) */
    double ph = fmod(gbeat((int)(ot - dk), ot->pos), 1.0); return ph < 0 ? ph + 1 : ph;
}
#include "play.inc"
#include "meter.inc"
static void mix_block(float *out, float *fxo, int n) {
    float mp[6] = { 0 };
    pthread_mutex_lock(&mu);
    double xa = cos(m_x * M_PI / 2), xb = sin(m_x * M_PI / 2), ms = pow(m_master, 1.3) * 2.4; float pl = 0, pr = 0;   /* 1.1: master 0.8 = +4 dB */
    double fgain[2] = { pow(m_fad[0], 1.2) * 1.25, pow(m_fad[1], 1.2) * 1.25 };
    double dt = 1.0 / SR;
    for (int c = 0; c < 2; c++) eq_update(c);
    double tgain[2] = { pow(10, (m_trim[0] - 0.5) * 24 / 20), pow(10, (m_trim[1] - 0.5) * 24 / 20) };
    static int clk_n = 99999, clk_bar; double mnext = -1; int mg_ = ge;   /* 1.29 metronome on the marked grid */
    if (mg_ >= 0 && ge_metro && dk[mg_].pcm && dk[mg_].bpm > 0) mnext = gframe(mg_, floor(gbeat(mg_, dk[mg_].pos)) + 1);
    double fxg[2] = { pow(m_fx[0], 1.5), pow(m_fx[1], 1.5) };   /* 1.30 */
    for (int i = 0; i < n; i++) {
        double L = 0, R = 0, FL = 0, FR = 0;
        for (int c = 0; c < 2; c++) { deck_t *d = &dk[c];
            if (d->pend) { deck_t *ot = &dk[!c];   /* 1.15: waiting for the other deck's next beat */
                if (!ot->pcm || ot->vel < 0.3 || ot->bpm <= 0 || d->bpm <= 0) { d->pend = 0; d->pos = d->pend_pos; d->playing = 1; }
                else { double ph = beat_phase(ot);
                    if (ph < d->pend_ph - 0.5) { d->pend = 0; d->pos = d->pend_pos; d->playing = 1; d->vel = 1 + d->pitch * (d->x2 ? 0.16 : 0.08); }
                    d->pend_ph = ph; } }
            double range = d->x2 ? 0.16 : 0.08, target = d->playing ? (1 + d->pitch * range) * (d->lock && d->lock_corr > 0 ? d->lock_corr : 1) : 0;
            if (d->touch) d->vel += (d->touch_vel - d->vel) * 0.02;           /* the finger drives the record */
            else if (d->vel < target) d->vel = fmin(target, d->vel + dt / 0.003); /* 1.13: instant start (3 ms) */
            else if (d->vel > target) d->vel = fmax(target, d->vel - dt / (d->playing ? 0.05 : 0.35));  /* brake ~0.35 s */
            double rpmrate = (d->rpm45 ? 45.0 : 100.0 / 3) / 60.0 * 2 * M_PI; d->ang += d->vel * rpmrate * dt;
            if (!d->pcm) continue;
            double l = samp(d->pcm, d->frames, d->pos, 0), r = samp(d->pcm, d->frames, d->pos, 1);
            { stems_t *sx = &stx[c]; int all = 1, anyoff = 0;   
              for (int si = 0; si < 4; si++) { double tg = stem_on[c][si], *sg = &stem_g[c][si]; if (*sg != tg) { *sg += (tg - *sg) * 0.0023; if (fabs(*sg - tg) < 1e-4) *sg = tg; }
                  if (!sx->pcm[si] || d->pos >= sx->n[si]) all = 0; if (!stem_on[c][si]) anyoff = 1; }
              double tw = all && anyoff ? 1 : 0, *w = &stem_w[c]; if (*w != tw) { *w += (tw - *w) * 0.0023; if (fabs(*w - tw) < 1e-4) *w = tw; }
              if (*w > 0 && all) { double sl = 0, sr2 = 0; for (int si = 0; si < 4; si++) { double g = stem_g[c][si]; if (g <= 0) continue;
                      sl += g * samp(sx->pcm[si], sx->n[si], d->pos, 0); sr2 += g * samp(sx->pcm[si], sx->n[si], d->pos, 1); }
                  l = l * (1 - *w) + sl * *w; r = r * (1 - *w) + sr2 * *w; } }
            if (d->loop && !d->touch && d->pos < d->lb && d->pos > d->lb - 256 && d->lb - d->la > 1024 && d->la > 256) { double f = 1 - (d->lb - d->pos) / 256.0, l2, r2; deck_at(c, d->pos - (d->lb - d->la), &l2, &r2); l = l * (1 - f) + l2 * f; r = r * (1 - f) + r2 * f; }   /* 6 ms over the join */
            if (d->jn > 0) { double f = d->jn-- / 256.0, l2, r2; deck_at(c, d->jp, &l2, &r2); d->jp += d->vel * d->sr / (double)SR; l = l * (1 - f) + l2 * f; r = r * (1 - f) + r2 * f; }   /* a skip: 6 ms out of the old place */
            double av = fabs(d->vel), mg = av > 0.05 ? 1 : av / 0.05; l *= mg; r *= mg;   /* 1.4: a record that is not moving makes no sound */
            dcx[c][0] = l - dcy_in[c][0] + 0.9995 * dcx[c][0]; dcy_in[c][0] = l; l = dcx[c][0];   /* DC blocker */
            dcx[c][1] = r - dcy_in[c][1] + 0.9995 * dcx[c][1]; dcy_in[c][1] = r; r = dcx[c][1];
            keylock_run(c, d, &l, &r);
            { double was = d->pos; d->pos += d->vel * d->sr / (double)SR; if (d->loop && !d->touch && was < d->lb && d->pos >= d->lb) d->pos -= d->lb - d->la; } if (d->pos < 0) d->pos = 0; if (d->pos > d->frames) { d->pos = d->frames; }
            l *= tgain[c]; r *= tgain[c];
            for (int k = 0; k < 3; k++) { l = bq_run(&eq[c][k], 0, l); r = bq_run(&eq[c][k], 1, r); }
            if (!(i & 31)) flt_move(c); { double *w = &flt_wl[c], t = flt_v[c] < -0.02; *w += (t - *w) * 0.002; if (fabs(*w - t) < 1e-5) *w = t; w = &flt_wh[c]; t = flt_v[c] > 0.02; *w += (t - *w) * 0.002; if (fabs(*w - t) < 1e-5) *w = t; }
            l = flt_run(c, 0, l); r = flt_run(c, 1, r);
            double fg = fgain[c] * (c ? xb : xa) * 1.41421;
            { float a_ = fabs(l) * fg, b_ = fabs(r) * fg; if (a_ > mp[2 + c * 2]) mp[2 + c * 2] = a_; if (b_ > mp[3 + c * 2]) mp[3 + c * 2] = b_; }
            L += l * fg; R += r * fg; FL += l * fg * fxg[c]; FR += r * fg * fxg[c]; }
        L *= ms; R *= ms;
        if (mnext >= 0) { deck_t *g = &dk[mg_];
            if (g->pos >= mnext) { double b = gbeat(mg_, g->pos); if (g->pos - mnext < g->sr * 0.05) { clk_n = 0; clk_bar = (((long)floor(b + 0.5)) % 4 + 4) % 4 == 0; } mnext = gframe(mg_, floor(b) + 1); }
            if (clk_n < 1500) { double v = sin(2 * M_PI * (clk_bar ? 2000.0 : 1300.0) * clk_n / SR) * exp(-clk_n / 300.0) * 0.4; L += v; R += v; clk_n++; } }
        L = fabs(L) < 0.7 ? L : copysign(0.7 + 0.3 * tanh((fabs(L) - 0.7) / 0.3), L); R = fabs(R) < 0.7 ? R : copysign(0.7 + 0.3 * tanh((fabs(R) - 0.7) / 0.3), R);   /* soft limiter */
        if (L > 1) L = 1; if (L < -1) L = -1; if (R > 1) R = 1; if (R < -1) R = -1;
        if (fabs(L) > pl) pl = fabs(L); if (fabs(R) > pr) pr = fabs(R);
        out[i * 2] = (float)L; out[i * 2 + 1] = (float)R;
        if (fxo) { FL = fabs(FL) < 0.7 ? FL : copysign(0.7 + 0.3 * tanh((fabs(FL) - 0.7) / 0.3), FL); FR = fabs(FR) < 0.7 ? FR : copysign(0.7 + 0.3 * tanh((fabs(FR) - 0.7) / 0.3), FR);
            if (FL > 1) FL = 1; if (FL < -1) FL = -1; if (FR > 1) FR = 1; if (FR < -1) FR = -1; fxo[i * 2] = (float)FL; fxo[i * 2 + 1] = (float)FR; }
    }
    mp[0] = pl; mp[1] = pr; for (int k = 0; k < 6; k++) if (mp[k] > mt_pk[k]) mt_pk[k] = mp[k];
    if (pl > vu_l) vu_l = pl; if (pr > vu_r) vu_r = pr;
    pthread_mutex_unlock(&mu);
    if (rec_on && rec_ring) for (int i = 0; i < n * 2; i++) { if (rec_w - rec_r >= RECN * 2) break; rec_ring[rec_w % (RECN * 2)] = (int16_t)(out[i] * 32767); rec_w++; }
}
static int (*a_open)(void **, const char *, int, int), (*a_set)(void *, int, int, unsigned, unsigned, int, unsigned), (*a_recover)(void *, int, int), (*a_close)(void *);
static long (*a_writei)(void *, const void *, unsigned long);
static void *audio_thread(void *arg) {   /* 1.30: main mix + FX bus, each device tried again every 2 s until it is there */
    (void)arg; void *h = dlopen("libasound.so.2", RTLD_NOW); void *pcm = NULL, *fxp = NULL;
    if (h) { a_open = dlsym(h, "snd_pcm_open"); a_set = dlsym(h, "snd_pcm_set_params"); a_writei = dlsym(h, "snd_pcm_writei"); a_recover = dlsym(h, "snd_pcm_recover"); a_close = dlsym(h, "snd_pcm_close"); }
    const char *dev = getenv("FBDECKS_DEV") ? getenv("FBDECKS_DEV") : "plughw:Loopback,1";
    const char *fdev = getenv("FBDECKS_FXDEV") ? getenv("FBDECKS_FXDEV") : "plughw:Loopback,1,1";
    float fb[256 * 2], fx[256 * 2]; int32_t buf[256 * 2], fbuf[256 * 2]; long long tryt = 0; int said = 0, fsaid = 0;
    while (!g_quit) {
        long long t = now_ms();
        if ((!pcm || !fxp) && t - tryt >= 2000 && a_open) { tryt = t;
            if (!pcm) { if (a_open(&pcm, dev, 0, 0) < 0 || a_set(pcm, 10 /*S32_LE, what the MPC's loopback feed records*/, 3 /*RW_INTERLEAVED*/, 2, SR, 1, 30000) < 0) {
                    if (pcm) { a_close(pcm); pcm = NULL; } if (!said) { said = 1; L("no sound device %s - trying every 2 s", dev); say("No sound yet: %s", dev); } }
                else { L("sound -> %s", dev); if (said) say("Sound on"); } }
            if (pcm && !fxp) { if (a_open(&fxp, fdev, 0, 0) < 0 || a_set(fxp, 10, 3, 2, SR, 1, 30000) < 0) { if (fxp) { a_close(fxp); fxp = NULL; } if (!fsaid) { fsaid = 1; L("no FX send device %s - trying every 2 s", fdev); } }
                else L("FX send -> %s", fdev); } }
        mix_block(fb, fx, 256); for (int i = 0; i < 512; i++) { buf[i] = (int32_t)(fb[i] * 2147483000.0f); fbuf[i] = (int32_t)(fx[i] * 2147483000.0f); }
        if (pcm) { long r = a_writei(pcm, buf, 256); if (r < 0) a_recover(pcm, (int)r, 1); }
        else { struct timespec ts = { 0, 5800000 }; nanosleep(&ts, NULL); }
        if (fxp) { long r = a_writei(fxp, fbuf, 256); if (r < 0 && a_recover(fxp, (int)r, 1) < 0) { a_close(fxp); fxp = NULL; } }
    }
    if (pcm) a_close(pcm); if (fxp) a_close(fxp);
    return NULL;
}
static void wav_header(FILE *f, long frames) {
    uint32_t data = frames * 4; unsigned char h[44] = "RIFF____WAVEfmt ";
    put32(h + 4, 36 + data); put32(h + 16, 16); put16(h + 20, 1); put16(h + 22, 2); put32(h + 24, SR); put32(h + 28, SR * 4); put16(h + 32, 4); put16(h + 34, 16);
    memcpy(h + 36, "data", 4); put32(h + 40, data); fseek(f, 0, SEEK_SET); fwrite(h, 1, 44, f); fseek(f, 0, SEEK_END);
}
static char rec_name[300];
static void *rec_thread(void *arg) {
    (void)arg;
    while (!g_quit || rec_f) { usleep(50000); if (g_quit) rec_on = 0;
        if (rec_f) { while (rec_r < rec_w) { unsigned n = rec_w - rec_r; if (n > 8192) n = 8192; int16_t tmp[8192];
                for (unsigned i = 0; i < n; i++) tmp[i] = rec_ring[(rec_r + i) % (RECN * 2)]; fwrite(tmp, 2, n, rec_f); rec_r += n; rec_frames += n / 2; } }
        if (!rec_on && rec_f) { wav_header(rec_f, rec_frames); fclose(rec_f); rec_f = NULL; L("recording saved: %s (%.1f s)", rec_name, rec_frames / (double)SR); say("Mix saved: %s", strrchr(rec_name, '/') + 1); scan_tracks(); } }
    return NULL;
}
static void rec_toggle(void) {
    if (rec_on) { rec_on = 0; return; }
    char mx[700]; snprintf(mx, sizeof mx, "%s/Mixes", TRACKDIR); mkdir(TRACKDIR, 0755); mkdir(mx, 0755);
    time_t t = time(0); struct tm tm; localtime_r(&t, &tm); snprintf(rec_name, sizeof rec_name, "%s/mix-%04d%02d%02d-%02d%02d%02d.wav", mx, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    rec_f = fopen(rec_name, "w+b"); if (!rec_f) { say("Cannot record to the SSD"); return; }
    if (!rec_ring) rec_ring = malloc(RECN * 2 * 2);
    rec_frames = 0; rec_r = rec_w; wav_header(rec_f, 0); rec_on = 1; say("Recording the mix");
}

/* ================================================================ layout (screen coords) */
static const int DXo[2] = { 14, 796 }; enum { DYo = 64, MXo = 496, MYo = 64 };
#define PCX(d) (DXo[d] + 185)
#define PCY 242
static const int KCX[2] = { 62, 226 }, KY[5] = { 66, 126, 186, 246, 306 };
static double *knob_val(int ch, int k) { double *t[5] = { &m_trim[ch], &m_hi[ch], &m_mid[ch], &m_low[ch], &m_filt[ch] }; return t[k]; }
static double fadcap_y(int c) { return MYo + 498 - m_fad[c] * 98; }   /* cap centre */
static double xcap_x(void) { return MXo + 78 + m_x * 132; }
static double pcap_y(double p) { return DYo + 260 + p * 53; }

static void draw_knob(int cx, int cy, int r, double v) {
    double a = (-135 + v * 270) * M_PI / 180; double s = sin(a), c = -cos(a);
    line(cx + r * 0.6 * s, cy + r * 0.6 * c, cx + (r - 2) * s, cy + (r - 2) * c, 2.5, 0xFFFFFFFFu);
}
static void fmt_time(char *b, int n, double s) { if (s < 0) s = 0; int m = (int)s / 60; snprintf(b, n, "%d:%02d", m, (int)s % 60); }
static uint32_t wv_bg[WV_H];   /* navy vertical gradient (7,27,59) -> (13,52,107) */
static uint32_t wv_lut[6][33]; /* each colour band: inner (lo) -> its edge (hi) */
static void wv_prepare(void) {
    for (int y = 0; y < WV_H; y++) { double t = y / (double)(WV_H - 1); wv_bg[y] = 0xFF000000u | (uint32_t)(7 + 6 * t) << 16 | (uint32_t)(27 + 25 * t) << 8 | (uint32_t)(59 + 48 * t); }
    for (int g = 0; g < 6; g++) for (int k = 0; k <= 32; k++) { double t = k / 32.0; uint32_t c = 0xFF000000u;
        for (int ch = 0; ch < 3; ch++) c |= (uint32_t)(GRLO[g][ch] + (GRHI[g][ch] - GRLO[g][ch]) * t) << (16 - ch * 8); wv_lut[g][k] = c; }
}
static inline uint32_t mixc(uint32_t a, uint32_t b, double t) {   /* a*(1-t) + b*t */
    uint32_t o = 0xFF000000u; for (int s = 0; s < 24; s += 8) o |= (uint32_t)(((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t) << s; return o; }
static void wave_draw(int d, deck_t *k) {   /* OPTION A "STACKED" in the Sample Edit style (slick.py stacked) */
    int y0 = WV_Y[d]; const stems_t *s = &stx[d]; double c = (WV_H - 1) / 2.0;
    for (int y = 0; y < WV_H; y++) for (int x = 0; x < WV_W; x++) px[(y0 + y) * W + WV_X + x] = wv_bg[y];
    if (!k->pcm) { text(WV_X + WV_W / 2, y0 + 40, d ? "Deck B - press SELECT or tap the deck's name to load a track" : "Deck A - press SELECT or tap the deck's name to load a track", 13, 0, 0xFF8B97A8u, 1, 0); return; }
    double span = wv_secs[d] * k->sr, st = k->pos - span / 2, fpx = span / WV_W; static const int ORDER[4] = { 1, 2, 3, 0 };   /* bass in the middle .. drums outside */
    for (int x = 0; x < WV_W; x++) { double f0 = st + x * fpx, f1 = f0 + fpx; if (f1 < 0 || f0 >= k->frames) continue;
        double edge[5]; int grp[4]; double muted[4] = { 0 }; int nb = 0; double acc = 0, pks = 0;
        int split = s->have == 4 && f1 <= s->done;
        if (split) for (int o = 0; o < 4; o++) { int i = ORDER[o]; float r, p; env_at(s, i, f0, f1, &r, &p); double g = stem_g[d][i];
                double rr = r * s->gain * (0.25 + 0.75 * g); edge[nb] = acc; grp[nb] = i; muted[nb] = 1 - g; acc += rr; pks += (p - r) * s->gain * (0.25 + 0.75 * g); nb++; }
        else { float r, p; env_at(s, 4, f0, f1, &r, &p); edge[0] = 0; grp[0] = s->have ? 5 : 4; acc = r * s->gain; pks = (p - r) * s->gain; nb = 1; }
        if (acc > 0.95) { for (int b = 0; b < nb; b++) edge[b] *= 0.95 / acc; acc = 0.95; }
        edge[nb] = acc; double pk = acc + pks * 0.6; if (pk > 0.98) pk = 0.98;
        for (int y = 0; y < WV_H; y++) { double dist = fabs(y - c) / c; uint32_t *q = &px[(y0 + y) * W + WV_X + x];
            if (dist < acc) { int b = 0; while (b < nb - 1 && dist >= edge[b + 1]) b++; double w = edge[b + 1] - edge[b], t = w > 1e-4 ? (dist - edge[b]) / w : 1;
                uint32_t col = wv_lut[grp[b]][(int)(t * 32)]; *q = muted[b] > 0.01 ? mixc(col, *q, 0.65 * muted[b]) : col; }
            else if (dist < pk && !(x & 1)) *q = mixc(*q, 0xFFC8D7F0u, split ? 0.6 : 0.36); }
    }
    for (int x = 0; x < WV_W; x++) { uint32_t *q = &px[(y0 + (int)c) * W + WV_X + x]; *q = mixc(*q, 0xFFFFFFFFu, 0.15); }   /* centre line */
    char b[16];
    if (k->bpm > 0) { double bm = 60.0 * k->sr / k->bpm; if (WV_W * bm / span >= 4) { double n0 = ceil(gbeat(d, st)); for (double n = n0; n < n0 + 4000; n += 1) { double fp = gframe(d, n); if (fp > st + span) break; int x = (int)((fp - st) / fpx);
        if (x < 0 || x >= WV_W) continue; int bar = ((long)n % 4 + 4) % 4 == 0; if (bar) rect(WV_X + x, y0, 1, WV_H, 0xFF96AAC8u); else rect(WV_X + x, y0, 1, 6, 0xFF788CAAu); } } }
    for (int q = 0; q < 4; q++) if (k->cueset[q]) { int x = (int)((k->cue[q] - st) / fpx); if (x < -14 || x >= WV_W) continue; int cx = WV_X + x; uint32_t cc = CUECOL[q];
        rect(cx - 1, y0, 3, WV_H, cc); rect(cx, y0, 15, 15, cc); snprintf(b, sizeof b, "%d", q + 1); text(cx + 7, y0 + 12, b, 11, 1, 0xFF0B0C0Eu, 1, 0); }
    if (k->loop) { int xa = (int)((k->la - st) / fpx), xb = (int)((k->lb - st) / fpx); if (xa < 0) xa = 0; if (xb > WV_W) xb = WV_W; if (xb > xa) { rect(WV_X + xa, y0, xb - xa, WV_H, 0x3CFFB24Au); rect(WV_X + xa, y0, 3, WV_H, 0xFFFFB24Au); rect(WV_X + xb - 3, y0, 3, WV_H, 0xFFFFB24Au); }
        char lt[32]; snprintf(lt, sizeof lt, "LOOP %s", loop_name(k->lbeats)); rect(WV_X + 6, y0 + 6, text_w(lt, 14, 1) + 14, 22, 0xE0FFB24Au); text(WV_X + 13, y0 + 22, lt, 14, 1, 0xFF111215u, 0, 0); }
    rect(WV_X + WV_W / 2, y0 - 4, 2, WV_H + 8, 0xFFFFFFFFu);   /* fixed playhead */
    if (fabs(wv_secs[d] - 8) > 0.01) { snprintf(b, sizeof b, "%.0f s", wv_secs[d]); text(WV_X + WV_W - 6, y0 + 14, b, 10, 1, 0xFF8B97A8u, 2, 0); }
}
/* ---------------- buttons (Sample Edit style: dark, a line top and bottom, a coloured line under the label) */
static void sbtn(int x, int y, int w, int h, const char *t, uint32_t cc, int on, int ready) {
    rect(x, y, w, h, 0xFF1A1B1Eu); rect(x, y, w, 1, 0xFF33363Bu); rect(x, y + h - 1, w, 1, 0xFF33363Bu);
    text(x + w / 2, y + h / 2 + 2, t, 13, 0, ready ? 0xFFCFE1FFu : 0xFF6A7280u, 1, 0);
    uint32_t rgb = cc & 0x00FFFFFFu;
    if (!ready) rect(x + 8, y + h - 8, w - 16, 2, 0x33505050u);
    else if (on) { rect(x + 6, y + h - 11, w - 12, 2, rgb | 0x33000000u); rect(x + 6, y + h - 9, w - 12, 4, cc | 0xFF000000u); rect(x + 6, y + h - 5, w - 12, 1, rgb | 0x55000000u); }
    else rect(x + 8, y + h - 8, w - 16, 2, rgb | 0x4D000000u);
}
/* ---------------- FX chooser: names from /data/fullban/decks-fx.cfg (one per line), the MPC's own effects on the FX send track */
static char fxn[16][32] = { "Off", "FX send" }; static int nfx = 2, fx_sel[2], fx_pop = -1;
static void fx_names(void) { FILE *f = fopen(cfgp("decks-fx.cfg"), "r"); if (!f) return; char l[80]; int n = 1; snprintf(fxn[0], 32, "Off");
    while (fgets(l, sizeof l, f) && n < 16) { l[strcspn(l, "\r\n#")] = 0; char *p = l; while (*p == ' ') p++; if (!*p || !strcasecmp(p, "off")) continue; snprintf(fxn[n++], 32, "%s", p); }
    fclose(f); if (n > 1) nfx = n; }
static void fx_box(int d, int *x, int *y, int *w, int *h) { *w = 220; *h = 56 + nfx * 30 + 46; *x = DXo[d] + 470 - *w; *y = 440 + 104 - *h; }
static void fx_draw(int d) { int x, y, w, h; fx_box(d, &x, &y, &w, &h); char b[40];
    rect(x, y, w, h, 0xFF4AA8FFu); rect(x + 2, y + 2, w - 4, h - 4, 0xFF111215u);
    snprintf(b, sizeof b, "Deck %c effect", 'A' + d); text(x + 14, y + 26, b, 14, 1, 0xFFE8EDF4u, 0, 0);
    for (int i = 0; i < nfx; i++) { int ry = y + 40 + i * 30, on = (i == 0 && m_fx[d] < 0.005) || (i && i == fx_sel[d] && m_fx[d] >= 0.005);
        if (on) { rect(x + 6, ry, w - 12, 28, 0xFF173158u); rect(x + 6, ry, 3, 28, 0xFF4AA8FFu); }
        text(x + 18, ry + 19, fxn[i], 14, 0, 0xFFD7DDE6u, 0, w - 30); }
    int ay = y + h - 32; text(x + 14, ay + 9, "Amount", 11, 0, 0xFF8B97A8u, 0, 0);
    rect(x + 70, ay + 2, w - 84, 6, 0xFF2A2C30u); rect(x + 70, ay + 2, (int)((w - 84) * m_fx[d]), 6, 0xFF4AA8FFu);
}
/* ---------------- LOAD POPUP: SELECT on a deck (or tap its name); tabs Fullban Decks / Fullban Grab / My Samples */
static char smpdir[600];   /* /data/fullban/decks-folders.cfg: samples=<folder> */
static int pop = -1, ptab, ptop, pdrag_y, pdrag_top; static long long pdrag_t;
static int is_stem(const char *dir, const char *n) {   /* "<song> - Drums.wav" with <song> next to it = a stem, not a track */
    static const char *E[4] = { " - Drums.wav", " - Bass.wav", " - Other.wav", " - Vocals.wav" }; size_t l = strlen(n);
    for (int i = 0; i < 4; i++) { size_t k = strlen(E[i]); if (l <= k || strcasecmp(n + l - k, E[i])) continue; char p[900]; for (int m = 0; m < 2; m++) { snprintf(p, sizeof p, "%s/%.*s%s", dir, (int)(l - k), n, m ? ".mp3" : ".wav"); if (!access(p, F_OK)) return 1; } } return 0; }
static void scan_dir(const char *dir, const char *prefix, int depth, int *cap) {
    DIR *d = opendir(dir); if (!d) return; struct dirent *e;
    while ((e = readdir(d))) { const char *n = e->d_name; if (n[0] == '.' || !strcmp(n, "Stems") || is_stem(dir, n)) continue; char p[700]; snprintf(p, sizeof p, "%s/%s", dir, n); size_t l = strlen(n); struct stat sb;
        if (ntl >= 5000) break; if (e->d_type == DT_UNKNOWN ? !stat(p, &sb) && S_ISDIR(sb.st_mode) : e->d_type == DT_DIR) { if (depth <= 0) continue; if (strcmp(n, "Mixes") || ptab == 0) scan_dir(p, ptab == 0 ? "Mix: " : prefix, depth - 1, cap); continue; }
        if (l < 5) continue; int mp3 = !strcasecmp(n + l - 4, ".mp3"), wav = !strcasecmp(n + l - 4, ".wav"); if (!mp3 && !wav) continue;
        if (ntl >= *cap) { *cap = *cap ? *cap * 2 : 64; tl = realloc(tl, *cap * sizeof *tl); }
        snprintf(tl[ntl].name, sizeof tl[ntl].name, "%s%.*s", prefix, (int)(l - 4), n); snprintf(tl[ntl].path, sizeof tl[ntl].path, "%s", p); tl[ntl].mp3 = mp3; ntl++; }
    closedir(d);
}
static void find_dirs(void) {   /* the first drive that has <drive>/Fullban/Decks or <drive>/Fullban Decks; none = make "Fullban Decks" on the first drive, else inside */
    static const char *N[2] = { "Fullban/Decks", "Fullban Decks" }, *S[3] = { "My Samples", "Samples", "MPC Documents/Samples" }; char dr[12][300]; int n = 0; struct stat sb; char p[700];
    DIR *d = opendir("/media"); struct dirent *e; if (d) { while ((e = readdir(d)) && n < 9) if (e->d_name[0] != '.') snprintf(dr[n++], 300, "/media/%s", e->d_name); closedir(d); }
    int ext = n; snprintf(dr[n++], 300, "/nvme/MPC Documents"); snprintf(dr[n++], 300, "/nvme"); snprintf(dr[n++], 300, "/data");
    for (int k = 0; k < 2 && !TRACKDIR[0]; k++) for (int i = 0; i < n && !TRACKDIR[0]; i++) { snprintf(p, sizeof p, "%s/%s", dr[i], N[k]); if (!stat(p, &sb) && S_ISDIR(sb.st_mode)) snprintf(TRACKDIR, sizeof TRACKDIR, "%s", p); }
    for (int i = 0; i < n && !TRACKDIR[0]; i++) if (!stat(dr[i], &sb)) { snprintf(p, sizeof p, "%s/Fullban Decks", dr[i]); if (!mkdir(p, 0755)) snprintf(TRACKDIR, sizeof TRACKDIR, "%s", p); }
    for (int k = 0; k < 3 && !smpdir[0]; k++) for (int i = 0; i < n && !smpdir[0]; i++) { snprintf(p, sizeof p, "%s/%s", dr[i], S[k]); if (!stat(p, &sb) && S_ISDIR(sb.st_mode)) snprintf(smpdir, sizeof smpdir, "%s", p); }
    snprintf(STEMDIR, sizeof STEMDIR, "%s/.stems", TRACKDIR); L("drives %d, tracks in %s, samples in %s", ext, TRACKDIR, smpdir); }
static void pop_open(int d); static void pop_close(void); static void cues_save(void); static void rec_toggle(void); static int ge; static int in(int x, int y, int rx, int ry, int rw, int rh);
static void scan_tab(void);
#include "music.inc"
static void tin_fill(int i) { if (tin[i].stems >= 0) return; char f[900]; info_file(tl[i].path, f, sizeof f); FILE *fp = fopen(f, "r"); if (fp) { if (fscanf(fp, "%lf %lf", &tin[i].bpm, &tin[i].secs) != 2) tin[i].bpm = tin[i].secs = 0; fclose(fp); }
        if (0) { drwav w; if (drwav_init_file(&w, tl[i].path, NULL)) { if (w.sampleRate) tin[i].secs = (double)w.totalPCMFrameCount / w.sampleRate; drwav_uninit(&w); } }
        tin[i].stems = stems_count(tl[i].path);
        { char b2[300], dd[700]; stem_base(tl[i].path, b2, sizeof b2); snprintf(dd, sizeof dd, "%s/%s", STEMDIR, b2); struct stat sb; tin[i].hasdir = !stat(dd, &sb) && S_ISDIR(sb.st_mode); } }
static void scan_tab(void) {   /* replaces scan_tracks(): the list of the open tab */
    { FILE *f = fopen(cfgp("decks-folders.cfg"), "r"); if (f) { char l[700]; while (fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; if (!strncmp(l, "samples=", 8)) snprintf(smpdir, sizeof smpdir, "%s", l + 8); } fclose(f); } }
    mkdir(TRACKDIR, 0755); char mx[700]; snprintf(mx, sizeof mx, "%s/Mixes", TRACKDIR); mkdir(mx, 0755);
    if (rescan) { rescan = 0; int keep = ptab; for (int k = 0; k < 2; k++) { int cap = 0; free(cl[k]); tl = NULL; ntl = 0; ptab = k; if (k == 0) scan_dir(TRACKDIR, "", 1, &cap); else if (smpdir[0] && strcmp(smpdir, TRACKDIR)) scan_dir(smpdir, "", 4, &cap); cl[k] = tl; cn[k] = ntl; } ptab = keep; tl = NULL; }
    free(tl); ntl = 0; tl = malloc((cn[0] + cn[1] + 1) * sizeof *tl);
    for (int k = 0; k < 2; k++) { if (!sq[0] && k != ptab) continue; for (int i = 0; i < cn[k]; i++) if (!sq[0] || sq_hit(cl[k][i].name)) tl[ntl++] = cl[k][i]; }
    if (ntl) qsort(tl, ntl, sizeof *tl, cmp_e);
    free(tin); tin = calloc(ntl ? ntl : 1, sizeof *tin);
    for (int i = 0; i < ntl; i++) tin[i].stems = -1;
    stems_gb = stems_du(); del_arm = -1;   /* 1.44 */
    if (tcur >= ntl) tcur = ntl ? ntl - 1 : 0; if (tcur < 0) tcur = 0;
    L("tab %d: %d tracks", ptab, ntl);
}
static void pop_open(int d) { pop = d; rescan = 1; sel_deck = d; fx_pop = -1; scan_tab(); tcur = 0; for (int i = 0; i < ntl; i++) if (!strcmp(tl[i].path, deck_path[d])) tcur = i; ptop = tcur > 1 ? tcur - 1 : 0; }
static void pop_close(void) { pop = -1; kbd = 0; }
#define PROWS 4
static void pop_keep(void) { if (tcur < ptop) ptop = tcur; if (tcur >= ptop + PROWS) ptop = tcur - PROWS + 1; if (ptop > ntl - PROWS) ptop = ntl - PROWS; if (ptop < 0) ptop = 0; }
static const char *TABN[2] = { "Fullban Decks", "My Samples" };
static void pop_draw(void) {
    for (int y = 432; y < H; y++) for (int x = 0; x < W; x++) { uint32_t *q = &px[y * W + x]; *q = 0xFF000000u | ((*q >> 1) & 0x7F7F7Fu); }
    rect(40, 446, 1200, 346, 0xFF4AA8FFu); rect(42, 448, 1196, 342, 0xFF111215u); char b[80];
    snprintf(b, sizeof b, "Load deck %c", 'A' + pop); text(60, 482, b, 20, 0, 0xFFE8EDF4u, 0, 0);
    for (int t = 0; t < 2; t++) { int x = 290 + t * 150; rect(x, 458, 141, 33, t == ptab ? 0xFF173158u : 0xFF1A1B1Eu); { const char *u = strrchr(smpdir, '/'); text(x + 70, 480, t && u ? u + 1 : TABN[t], 14, 0, 0xFFE8EDF4u, 1, 131); } }
    rect(590, 458, 170, 33, sq[0] || kbd ? 0xFF173158u : 0xFF1A1B1Eu); text(675, 480, sq[0] ? sq : "Search", 14, 0, 0xFFE8EDF4u, 1, 160); rect(768, 458, 130, 33, 0xFF1A1B1Eu); text(833, 480, "Pick folder", 14, 0, 0xFFE8EDF4u, 1, 0);
    rect(1120, 458, 105, 33, 0xFF1A1B1Eu); text(1172, 480, "Close", 14, 0, 0xFFE8EDF4u, 1, 0);
    text(64, 519, "TRACK", 11, 0, 0xFF8B97A8u, 0, 0); text(860, 519, "BPM", 11, 0, 0xFF8B97A8u, 0, 0); text(940, 519, "TIME", 11, 0, 0xFF8B97A8u, 0, 0); text(1030, 519, "STEMS", 11, 0, 0xFF8B97A8u, 0, 0);
    pop_keep();
    for (int r = 0; r < PROWS; r++) { int i = ptop + r, y = 528 + r * 62; if (i >= ntl) break;
        if (i == tcur) { rect(52, y, 1177, 56, 0xFF173158u); rect(52, y, 3, 56, 0xFF4AA8FFu); } else if (r & 1) rect(52, y, 1177, 56, 0xFF1A1B1Eu);
        text(64, y + 34, tl[i].name, 17, 0, 0xFFD7DDE6u, 0, 770);
        tin_fill(i); if (tin[i].hasdir) { int armed = del_arm == i && now_ms() - del_t < 3000; rect(1102, y + 12, 118, 32, armed ? 0xFFB0242Au : 0xFF1A1B1Eu); rect(1102, y + 12, 118, 1, 0xFF33363Bu);
            text(1161, y + 33, armed ? "Sure?" : "Delete stems", 12, 0, armed ? 0xFFFFFFFFu : 0xFFCFE1FFu, 1, 0); }   /* 1.44 */
        if (tin[i].bpm > 0) { snprintf(b, sizeof b, "%.0f", tin[i].bpm); text(860, y + 34, b, 15, 0, 0xFF9FA9B8u, 0, 0); }
        tin_fill(i); if (!tin[i].secs && !tl[i].mp3) { drwav w; tin[i].secs = -1; if (drwav_init_file(&w, tl[i].path, NULL)) { if (w.sampleRate) tin[i].secs = (double)w.totalPCMFrameCount / w.sampleRate; drwav_uninit(&w); } }
        if (tin[i].secs > 0) { fmt_time(b, sizeof b, tin[i].secs); text(940, y + 34, b, 15, 0, 0xFF9FA9B8u, 0, 0); }
        else text(940, y + 34, tl[i].mp3 ? "MP3" : "WAV", 13, 0, 0xFF6A7280u, 0, 0);
        for (int s = 0; s < 4; s++) rect(1030 + s * 15, y + 22, 11, 13, s < tin[i].stems ? STEMCOL[s] : 0xFF2A2C30u); }
    if (!ntl) { snprintf(b, sizeof b, "No WAV or MP3 files in %s", ptab == 0 ? TRACKDIR : smpdir); text(64, 570, b, 15, 0, 0xFF8B97A8u, 0, 0); }
    if (ntl > PROWS) { int bh = 248 * PROWS / ntl; if (bh < 20) bh = 20; int by = 528 + (248 - bh) * ptop / (ntl - PROWS); rect(1232, by, 3, bh, 0xFF4AA8FFu); }
    { char fb[160]; snprintf(fb, sizeof fb, "UP / DOWN or swipe  -  SELECT or tap loads it  -  %d tracks  -  saved stems use %.1f GB", ntl, stems_gb); text(64, 782, fb, 12, 0, 0xFF8B97A8u, 0, 0); }
    { int armed = del_arm == -2 && now_ms() - del_t < 3000; rect(905, 458, 205, 33, armed ? 0xFFB0242Au : 0xFF1A1B1Eu);   /* 1.44 */
      text(1007, 480, armed ? "Sure? deletes ALL stems" : "Delete all stems", 13, 0, armed ? 0xFFFFFFFFu : 0xFFE8EDF4u, 1, 0); }
    { int x = 1222 - text_w("Made by Fullban - built with Claude", 12, 0); text(x, 782, "Made by ", 12, 0, 0xFFB4BCC8u, 0, 0); x += text_w("Made by ", 12, 0);
      text(x, 782, "Fullban", 12, 0, 0xFF4AA8FFu, 0, 0); x += text_w("Fullban", 12, 0); text(x, 782, " - built with ", 12, 0, 0xFFB4BCC8u, 0, 0); x += text_w(" - built with ", 12, 0);
      text(x, 782, "Claude", 12, 0, 0xFFD97757u, 0, 0); }
}
static void bg_repaint(void) {   /* once at start: the parts of the 1.31 background picture that the stems screen replaces */
    uint32_t *keep = px; px = im_bg.p;
    for (int d = 0; d < 2; d++) { int ox = DXo[d]; rect(ox, 440, 470, 193, 0xFF1A1B1Eu); rect(ox + 1, 441, 468, 191, 0xFF151619u); }
    rect(0, 638, W, H - 638, 0xFF0F1012u);
    for (int m = 0; m < 2; m++) for (int i = 0; i < 15; i++) { uint32_t col = i < 8 ? 0xFF4A96FFu : i < 10 ? 0xFF3CDCF5u : i < 13 ? 0xFFF0F2F8u : 0xFFFF4A3Au;
        rect(MXo + (m ? 156 : 132) - 5, MYo + (int)(300 - i * 15.5), 10, 10, mixc(0xFF000000u, col, 0.18)); }
    text(22, WV_Y[0] + 42, "A", 20, 1, 0xFF4AA8FFu, 1, 0); text(22, WV_Y[1] + 42, "B", 20, 1, 0xFF4AA8FFu, 1, 0);
    px = keep;
}
#include "card.inc"
#include "about.inc"
static int snd_dst(void); static void snd_flip(void);
static void draw(void) {
    memcpy(px, im_bg.p, PIXSZ);
    rect(240, 10, 110, 36, 0xFF1A1B1Eu); rect(246, 41, 98, 2, snd_dst() ? 0xFFFFB24Au : 0xFF4AA8FFu); text(295, 31, snd_dst() ? "Out: MPC track" : "Out: 1 / 2", 13, 0, 0xFFE8EDF4u, 1, 0);
    static deck_t snap[2]; pthread_mutex_lock(&mu); memcpy(snap, dk, sizeof snap); float vlv[2] = { vu_l, vu_r }; pthread_mutex_unlock(&mu);
    for (int d = 0; d < 2; d++) { deck_t *k = &snap[d]; int ox = DXo[d], oy = DYo;
        platter_draw(&im_plat[d], ox + 11, oy + 4, k->ang);
        lamp_draw(d);
        blit(&im_sheen, ox + 11, oy + 4);
        blit(&im_arm, ox + 300, oy);
        blit(&im_pcap, ox + 420, (int)(pcap_y(k->pitch) - 16));
        /* LEDs: 33 / 45 / x2, start-stop light */
        rect(ox + 76, oy + 347, 7, 3, k->rpm45 ? 0xFF333333u : 0xFFFF5A1Fu); rect(ox + 102, oy + 347, 7, 3, k->rpm45 ? 0xFFFF5A1Fu : 0xFF333333u);
        rect(ox + 440, oy + 172, 8, 3, k->x2 ? 0xFFFF5A1Fu : 0xFF333333u);
        if (k->playing) rect(ox + 14, oy + 357, 40, 2, 0xC04AA8FFu);
        /* 1.40 deck panel: name row, CUE 1-4 / SYNC / KEY, stems + FX, split line */
        char b[64]; const stems_t *sx = &stx[d];
        if (d == sel_deck) { rect(ox, 440, 470, 2, 0xFF4AA8FFu); rect(ox, 631, 470, 2, 0xFF4AA8FFu); rect(ox, 440, 2, 193, 0xFF4AA8FFu); rect(ox + 468, 440, 2, 193, 0xFF4AA8FFu); }
        text(ox + 20, 471, d ? "B" : "A", 24, 0, 0xFF4AA8FFu, 0, 0);
        if (k->loading) text(ox + 48, 467, "Loading...", 15, 0, 0xFFE8EDF4u, 0, 250);
        else text(ox + 48, 467, k->pcm ? k->name : "Tap here or press SELECT to load", 15, 0, k->pcm ? 0xFFE8EDF4u : 0xFF8B97A8u, 0, k->pcm ? 250 : 300);
        double rate = k->sr ? (double)k->sr : SR, pct = k->pitch * (k->x2 ? 16 : 8);
        snprintf(b, sizeof b, "%s  %s   %+.1f%% (+-%s)", k->rpm45 ? "45" : "33", k->playing ? "PLAY" : "STOP", pct, k->x2 ? "16" : "8"); text(ox + 48, 484, b, 11, 0, 0xFF8B97A8u, 0, 0);
        if (k->pcm) { char t1[16]; fmt_time(t1, sizeof t1, (k->frames - k->pos) / rate); snprintf(b, sizeof b, "-%s", t1); text(ox + 455, 471, b, 22, 1, 0xFFE8EDF4u, 2, 0); }
        if (k->bpm > 0) { snprintf(b, sizeof b, "%.1f", k->bpm * (1 + pct / 100)); text(ox + 372, 471, b, 22, 1, 0xFF9FD2FFu, 2, 0); text(ox + 376, 471, "BPM", 10, 0, 0xFF8B97A8u, 0, 0);
            double ph = beat_phase(&dk[d]); if (ph < 0.15 && k->vel > 0.3) rect(ox + 381, 476, 6, 6, 0xFF4AA8FFu); }
        static const char *R1[6] = { "CUE 1", "CUE 2", "CUE 3", "CUE 4", "SYNC", "KEY" };
        for (int q = 0; q < 6; q++) { uint32_t cc = q < 4 ? CUECOL[q] : q == 4 ? SYNCCOL : KEYCOL; int on = q < 4 ? k->cueset[q] : q == 4 ? (k->lock || now_ms() - sync_t[d] < 600) : k->keylock;
            sbtn(ox + 12 + q * 75, 494, 69, 40, R1[q], cc, on, 1); }
        for (int i = 0; i < 4; i++) sbtn(ox + 12 + i * 82, 544, 76, 40, STEMNAME[i], STEMCOL[i], stem_on[d][i], sx->pcm[i] != NULL && sx->n[i] > 0);
        { int fo = m_fx[d] >= 0.005, fx = ox + 342; rect(fx, 544, 116, 40, fo ? 0xFF173158u : 0xFF1A1B1Eu); rect(fx, 544, 116, 1, 0xFF33363Bu); rect(fx, 583, 116, 1, 0xFF33363Bu);
          text(fx + 12, 568, "FX", 11, 0, 0xFF8B97A8u, 0, 0); text(fx + 36, 570, fo ? fxn[fx_sel[d] > 0 && fx_sel[d] < nfx ? fx_sel[d] : nfx - 1] : "Off", 15, 0, 0xFFCFE1FFu, 0, 62);
          for (int t = 0; t < 6; t++) rect(fx + 98 + t, 561 + t, 12 - 2 * t, 1, 0xFFCFE1FFu); }
        rect(ox + 12, 598, 446, 4, 0xFF282A2Eu);
        if (k->pcm && (sx->growing || (sx->state[0] && strcmp(sx->state, "done")))) { int pc = sx->frames > 0 ? (int)(100.0 * sx->done / sx->frames) : 0; rect(ox + 12, 598, 446 * pc / 100, 4, 0xFF4AA8FFu);   /* 1.42 */
            if (sx->growing && sx->done > 0) snprintf(b, sizeof b, "splitting stems %d%%", pc); else if (sx->growing) snprintf(b, sizeof b, "the MPC is starting the stems split...");
            else snprintf(b, sizeof b, "stems %s %s", sx->state, sx->msg);
            text(ox + 12, 622, b, 11, 0, 0xFF8B97A8u, 0, 440); }
        else if (k->pcm) { rect(ox + 12, 598, 446 * sx->have / 4, 4, 0xFF4AA8FFu);
            if (sx->have == 4) text(ox + 12, 622, "stems ready", 11, 0, 0xFF8B97A8u, 0, 0);
            else if (sx->have) { snprintf(b, sizeof b, "stems: %d of 4 found", sx->have); text(ox + 12, 622, b, 11, 0, 0xFF8B97A8u, 0, 0); }
            else text(ox + 12, 622, "no stems for this track yet", 11, 0, 0xFF8B97A8u, 0, 0); }
        if (pop < 0) wave_draw(d, k);   /* hidden under the load popup */
    }
    /* mixer moving parts */
    for (int c = 0; c < 2; c++) { for (int k = 0; k < 5; k++) draw_knob(MXo + KCX[c], MYo + KY[k], 16, *knob_val(c, k));
        blit(&im_fcap, MXo + KCX[c] - 26, (int)(fadcap_y(c) - 18));
        rect(MXo + KCX[c] - 12, MYo + 363, 24, 2, m_cue[c] ? 0xFFFF8A3Bu : 0x33FF8A3Bu); }
    draw_knob(MXo + 144, MYo + 358, 17, m_master);
    blit(&im_xcap, (int)(xcap_x() - 26), MYo + 523);
    float *lv = vlv;
    for (int m = 0; m < 2; m++) { double db = 20 * log10(lv[m] + 1e-6); int n = (int)((db + 36) / 39 * 15 + 0.5); if (n > 15) n = 15;
        for (int i = 0; i < n; i++) { uint32_t col = i < 8 ? 0xFF4A96FFu : i < 10 ? 0xFF3CDCF5u : i < 13 ? 0xFFF0F2F8u : 0xFFFF4A3Au;   /* 1.40 */ rect(MXo + (m ? 156 : 132) - 5, MYo + (int)(300 - i * 15.5), 10, 10, col); } }
    char b[64];
    if (rec_on) { rect(1091, 6, 115, 44, 0xA0FF3B2Fu); snprintf(b, sizeof b, "REC %ld:%02ld", rec_frames / SR / 60, rec_frames / SR % 60); text(1148, 34, b, 15, 1, 0xFFFFFFFFu, 1, 0); }
    for (int dd = 0; dd < 2; dd++) { int bx = 795 + dd * 96; rect(bx, 6, 86, 44, 0xFF1A1B1Eu); rect(bx, 6, 86, 1, 0xFF33363Bu); rect(bx + 10, 44, 66, 3, gmn[dd] ? 0xFFFFD23Bu : 0x66FFD23Bu);   /* 1.29 */
        text(bx + 43, 33, dd ? "Grid B" : "Grid A", 15, 1, 0xFFE8EDF4u, 1, 0); }
    rect(360, 10, 80, 36, 0xFF1A1B1Eu); text(400, 31, "About", 13, 0, 0xFFE8EDF4u, 1, 0);
    if (fx_pop >= 0 && pop < 0) fx_draw(fx_pop);
    if (pop >= 0 && ge < 0) { pop_draw(); if (kbd) kbd_draw(); }
    if (fbr && ge < 0) fold_draw();
    if (ge >= 0) ge_draw();
    if (about_on) about_draw();
    if (u_shift && now_ms() - u_shift_t > 350) help_draw();
    if (msg[0] && now_ms() - msg_t < 4000) { int w = text_w(msg, 15, 1) + 32; rect(640 - w / 2, 8, w, 40, 0xE0101215u); text(640, 34, msg, 15, 1, 0xFFFFFFFFu, 1, 0); }
}


/* 1.25: the start of the strongest low-end hit in the 150 ms before 'at' (+10 ms after) - lock held */
static double kick_near(deck_t *k, double at) {
    if (!k->pcm || k->sr <= 0) return at; int sr = k->sr, blk = sr / 1000; if (blk < 8) blk = 8;   /* 1 ms blocks */
    long a = (long)at - sr * 150 / 1000 - sr * 30 / 1000, b = (long)at + sr * 10 / 1000; if (a < 0) a = 0; if (b > (long)k->frames) b = (long)k->frames; if (b - a < blk * 40) return at;
    int nb = (int)((b - a) / blk); float *e = malloc(sizeof(float) * nb); if (!e) return at; float lp = 0;
    for (int i = 0; i < nb; i++) { double acc = 0; for (long f = a + (long)i * blk; f < a + (long)(i + 1) * blk; f++) { float x = (k->pcm[f * 2] + k->pcm[f * 2 + 1]) / 65536.0f; lp += 0.02f * (x - lp); acc += lp * lp; } e[i] = (float)acc; }
    int best = -1; float bestv = 0;
    for (int i = 30; i < nb; i++) { float before = 0; for (int j = i - 30; j < i - 2; j++) before += e[j]; before /= 28; float now = e[i] + e[i < nb - 1 ? i + 1 : i];
        float rise = now - 2 * before; if (rise > bestv) { bestv = rise; best = i; } }
    double r = at; if (best >= 0) { int i = best; while (i > 30 && e[i - 1] > e[i] * 0.25f && e[i - 1] > e[i - 2]) i--; r = a + (double)i * blk; }   /* walk back to the hit's start */
    free(e); L("cue set at %.3f s -> kick at %.3f s (%+.0f ms)", at / sr, r / sr, (r - at) * 1000.0 / sr); return r;
}
/* 1.27 KICK LOCK - the strongest kick (start of the biggest low-end rise) within +-half a window around 'c'; -1 if none is clear */
static double kick_find(deck_t *k, double c, double half) {
    if (!k->pcm || k->sr <= 0) return -1; int blk = k->sr / 1000; if (blk < 8) blk = 8;
    long a = (long)(c - half) - 40 * blk, b = (long)(c + half); if (a < 0) a = 0; if (b > (long)k->frames) b = (long)k->frames; int nb = (int)((b - a) / blk); if (nb < 60) return -1;
    float *e = malloc(sizeof(float) * nb); if (!e) return -1; float lp = 0;
    for (int i = 0; i < nb; i++) { double acc = 0; for (long f = a + (long)i * blk; f < a + (long)(i + 1) * blk; f++) { float x = (k->pcm[f * 2] + k->pcm[f * 2 + 1]) / 65536.0f; lp += 0.02f * (x - lp); acc += lp * lp; } e[i] = (float)acc; }
    int best = -1; float bestv = 0, tot = 0;
    for (int i = 40; i < nb; i++) { float before = 0; for (int j = i - 30; j < i - 2; j++) before += e[j]; before /= 28; float rise = e[i] + e[i < nb - 1 ? i + 1 : i] - 2 * before; tot += e[i];
        if (rise > bestv) { bestv = rise; best = i; } }
    double r = -1; if (best >= 0 && bestv > 4 * (tot / (nb - 40) + 1e-9)) { int i = best; while (i > 40 && e[i - 1] > e[i] * 0.25f && e[i - 1] > e[i - 2]) i--; r = a + (double)i * blk; }   /* clear hit only */
    free(e); return r;
}
static void lock_tick(void) {   /* main loop: each locked deck, once every 2 bars of its own position */
    for (int d = 0; d < 2; d++) { deck_t *f = &dk[d], *l = &dk[!d]; if (!f->lock) continue;
        if (!f->pcm || !l->pcm || f->bpm <= 0 || l->bpm <= 0) continue;
        if (!f->playing || l->vel < 0.3 || f->vel < 0.3 || f->touch || l->touch) continue;
        if (f->pos < f->lock_next) continue;
        double bf = 60.0 * f->sr / f->bpm, bl = 60.0 * l->sr / l->bpm, vf = f->vel, vl = l->vel;
        f->lock_next = f->pos + 8 * bf;                                     /* next check in 2 bars */
        double T = 8 * bf / (f->sr * vf);                                   /* 2 bars from now, in seconds */
        double kf = kick_find(f, f->pos + 8 * bf, 0.3 * bf), kl = kick_find(l, l->pos + T * l->sr * vl, 0.3 * bl);
        if (kf < 0 || kl < 0) { L("lock %c: no clear kick 2 bars ahead - speed kept", 'A' + d); continue; }
        double tf = (kf - f->pos) / (f->sr * vf), tl = (kl - l->pos) / (l->sr * vl), bls = bl / (l->sr * vl), diff = tf - tl;   /* + = follower's kick later */
        diff = fmod(diff, bls); if (diff > bls / 2) diff -= bls; if (diff < -bls / 2) diff += bls;                              /* same beat */
        if (tf - diff < 1.0) continue;
        double factor = tf / (tf - diff), nc = f->lock_corr * factor; if (nc > 1.005) nc = 1.005; if (nc < 0.995) nc = 0.995;
        pthread_mutex_lock(&mu); f->lock_corr = nc; pthread_mutex_unlock(&mu);
        L("lock %c: kicks %+.1f ms apart 2 bars ahead -> speed x%.5f", 'A' + d, diff * 1000, nc);
    }
}
static void grid_follow(void) {   /* 1.29: a synced deck keeps the other deck's local tempo as both play through their markers */
    for (int d = 0; d < 2; d++) { deck_t *f = &dk[d], *l = &dk[!d]; if (!f->lock || !f->pcm || !l->pcm || (!gmn[0] && !gmn[1])) continue;
        double want = gbpm(!d, l->pos) * (1 + l->pitch * (l->x2 ? 0.16 : 0.08)), mine = gbpm(d, f->pos), range = f->x2 ? 0.16 : 0.08, p = (want / mine - 1) / range;
        if (p >= -1 && p <= 1) f->pitch = p; }
}
static int cue_was[2][4];

static double cue_snap(int d, double cue) {
    deck_t *me = &dk[d], *ot = &dk[!d];
    if (!me->pcm || me->bpm <= 0 || !ot->pcm || ot->bpm <= 0 || ot->vel < 0.3) return cue;
    double bo = 60.0 * ot->sr / ot->bpm, ph = fmod((ot->pos - ot->beat0) / bo, 1.0); if (ph < 0) ph += 1;
    if (ph > 0.5) ph -= 1;
    double bm = 60.0 * me->sr / me->bpm, np = cue + ph * bm;
    return np < 0 ? np + bm : np >= me->frames ? cue : np;
}
static void cue_down(int d, int q) { sel_deck = d;   
    if (dk[d].cueset[q] && dk[!d].vel > 0.3 && dk[d].bpm > 0 && dk[!d].bpm > 0) do_sync(d);   /* 1.12: tempo of the other deck first */
    pthread_mutex_lock(&mu); deck_t *k = &dk[d]; cue_was[d][q] = k->cueset[q]; if (k->cueset[q]) k->loop = 0;
    if (k->pcm) { if (k->cueset[q]) { deck_t *ot = &dk[!d]; k->vfollow = 1;
            if (k->bpm > 0 && ot->pcm && ot->bpm > 0 && ot->vel > 0.3) {   /* 1.15: start exactly at the cue, on the other deck's beat */
                double ph = beat_phase(ot);
                k->anchor = k->cue[q]; k->has_anchor = 1;
                if (ph < 0.06) { k->pos = k->cue[q] + ph * 60.0 * k->sr / k->bpm; k->playing = 1; k->vel = 1 + k->pitch * (k->x2 ? 0.16 : 0.08); k->pend = 0; }
                else { k->pos = k->cue[q]; k->playing = 0; k->vel = 0; k->pend = 1; k->pend_pos = k->cue[q]; k->pend_ph = ph; } }
            else { k->pos = k->cue[q]; k->anchor = k->cue[q]; k->has_anchor = 1; k->playing = 1; k->vel = 1 + k->pitch * (k->x2 ? 0.16 : 0.08); k->pend = 0; } }   /* jump and play at full speed at once */
                  else { k->cue[q] = k->playing && k->vel > 0.3 ? kick_near(k, k->pos) : k->pos; k->cueset[q] = 1; } }
    pthread_mutex_unlock(&mu);
}
static void cue_up(int d, int q, long long held) {   /* held over 0.6 s on a cue that was already set = clear it */
    pthread_mutex_lock(&mu); deck_t *k = &dk[d];
    if (held > 600 && cue_was[d][q] && k->cueset[q]) { k->cueset[q] = 0; say("Deck %c cue %d cleared", 'A' + d, q + 1); }
    pthread_mutex_unlock(&mu);
}

static void main_cue(int d, int on) {   /* 1.7: MAIN CUE pad */
    pthread_mutex_lock(&mu); deck_t *k = &dk[d];
    if (k->pcm) {
        if (on) { if (k->playing && !k->mcue_prev) { k->pos = k->mcue; k->playing = 0; k->vel = 0; }
                  else { k->mcue = k->pos; k->playing = 1; k->mcue_prev = 1; } }
        else if (k->mcue_prev) { k->mcue_prev = 0; k->playing = 0; k->vel = 0; k->pos = k->mcue; } }
    pthread_mutex_unlock(&mu);
}
static void start_stop(int d);
static long long clr_t0[2]; static int clr_used[2];   /* 1.23 CLEAR pad held since / used on a cue */
/* ================= 1.29 GRID EDIT ================= */
static double kick_near(deck_t *k, double at);
static void ge_add(void) {   /* a marker on the kick just played (or just under the playhead when stopped) */
    if (ge < 0) return; int d = ge; deck_t *k = &dk[d]; pthread_mutex_lock(&mu); if (!k->pcm) { pthread_mutex_unlock(&mu); return; }
    double at = kick_near(k, k->pos), near = k->sr * 0.06; int i, rep = -1;
    for (i = 0; i < gmn[d]; i++) if (fabs(gm[d][i] - at) < near) rep = i;
    if (rep >= 0) { gm[d][rep] = at; ge_sel = rep; }
    else if (gmn[d] < GMAX) { for (i = gmn[d]; i > 0 && gm[d][i - 1] > at; i--) gm[d][i] = gm[d][i - 1]; gm[d][i] = at; gmn[d]++; ge_sel = i; }
    else { pthread_mutex_unlock(&mu); say("%d markers is the most", GMAX); return; }
    ge_dirty = 1; pthread_mutex_unlock(&mu); L("grid %c: marker at %.3f s (%d markers)", 'A' + d, at / k->sr, gmn[d]); say("Marker %d of %d placed", ge_sel + 1, gmn[d]);
}
static int ge_nearest(int d) { int b = -1; double bd = 1e18; for (int i = 0; i < gmn[d]; i++) { double x = fabs(gm[d][i] - dk[d].pos); if (x < bd) { bd = x; b = i; } } return b; }
static void ge_del(void) {
    if (ge < 0) return; int d = ge; pthread_mutex_lock(&mu); int i = ge_sel >= 0 && ge_sel < gmn[d] ? ge_sel : ge_nearest(d);
    if (i >= 0) { for (int j = i; j < gmn[d] - 1; j++) gm[d][j] = gm[d][j + 1]; gmn[d]--; ge_dirty = 1; } ge_sel = -1; pthread_mutex_unlock(&mu);
    if (i >= 0) say("Marker deleted (%d left)", gmn[d]); else say("No markers yet");
}
static void ge_move(int d, int i, double fr) {   /* keep the order: a marker can't pass its neighbours */
    double lo = i > 0 ? gm[d][i - 1] + dk[d].sr * 0.1 : 0, hi = i < gmn[d] - 1 ? gm[d][i + 1] - dk[d].sr * 0.1 : dk[d].frames - 1;
    if (fr < lo) fr = lo; if (fr > hi) fr = hi; gm[d][i] = fr; ge_dirty = 1;
}
static void ge_nudge(int dir) {
    if (ge < 0) return; int d = ge; pthread_mutex_lock(&mu); int i = ge_sel >= 0 && ge_sel < gmn[d] ? ge_sel : ge_nearest(d);
    if (i >= 0) { ge_move(d, i, gm[d][i] + dir * dk[d].sr / 1000.0); ge_sel = i; } pthread_mutex_unlock(&mu);
    if (i < 0) say("No markers yet - ADD MARKER first");
}
static void ge_open(int d) {
    if (!dk[d].pcm) { say("Load a track on deck %c first", 'A' + d); return; }
    if (!ntl) scan_tracks(); ge_ti = -1; for (int i = 0; i < ntl; i++) if (!strcmp(tl[i].path, deck_path[d])) ge_ti = i;
    ge = d; ge_sel = -1; ge_follow = 1; ge_cen = dk[d].pos; ge_dirty = 0; L("grid edit %c open (%d markers)", 'A' + d, gmn[d]);
}
static void ge_close(void) { if (ge < 0) return; if (ge_dirty) cues_save(); ge_dirty = 0; L("grid edit %c closed", 'A' + ge); ge = -1; ge_metro = 0; }
static void ge_song(int step) {
    if (ge < 0 || !ntl) return; int d = ge, ni = (ge_ti < 0 ? tcur : ge_ti) + step; if (ge_ti < 0 && step > 0) ni = tcur;
    if (ni < 0) ni = ntl - 1; if (ni >= ntl) ni = 0;
    if (ge_dirty) cues_save(); ge_dirty = 0;
    pthread_mutex_lock(&mu); dk[d].playing = 0; dk[d].vel = 0; dk[d].pend = 0; pthread_mutex_unlock(&mu);
    ge_ti = ni; tcur = ni; ge_sel = -1; ge_follow = 1; load_track(d, ni);
}
static int ge_btn(int x, int y, int w, int h, const char *t, uint32_t line, int lit) {
    rect(x, y, w, h, lit ? 0xFF24272Cu : 0xFF1A1B1Eu); rect(x, y, w, 1, 0xFF33363Bu); rect(x, y + h - 1, w, 1, 0xFF0B0C0Eu);
    rect(x + 12, y + h - 9, w - 24, lit ? 4 : 3, lit ? line | 0xFF000000u : (line & 0x00FFFFFFu) | 0x66000000u);
    text(x + w / 2, y + h / 2 + 4, t, 15, 1, 0xFFE8EDF4u, 1, w - 10); return 0;
}
#define GX 20
#define GW 1240
#define GVY 146
#define GVH 340
static const int GB1[8][2] = { {20,200},{232,180},{424,120},{556,120},{688,160},{860,170},{1042,104},{1156,104} };   /* row 1 x, w */
static void ge_view(deck_t *k, double *vst, double *span) { *span = ge_secs * k->sr; double c = ge_follow ? k->pos : ge_cen; *vst = c - *span / 2; }
static void ge_draw(void) {
    int d = ge; deck_t *k = &dk[d]; char b[160]; if (k->sr <= 0) return;
    rect(0, 0, W, H, 0xFF101215u); rect(0, 56, W, 1, 0xFF26292Eu);
    snprintf(b, sizeof b, "GRID EDIT  -  Deck %c", 'A' + d); text(20, 36, b, 20, 1, 0xFFFFD23Bu, 0, 0);
    text(290, 36, k->loading ? "Loading..." : k->name, 16, 0, 0xFFE8EDF4u, 0, 560);
    snprintf(b, sizeof b, "%.2f BPM here   %d marker%s", gbpm(d, k->pos), gmn[d], gmn[d] == 1 ? "" : "s"); text(1130, 36, b, 14, 0, 0xFF9FD2FFu, 2, 0);
    ge_btn(1150, 6, 116, 44, "Done", 0xFF4AA8FFu, 0);
    if (!k->pcm || k->frames <= 0) return;
    /* overview */
    rect(GX, 70, GW, 60, 0xFF07090Bu);
    for (int c = 0; c < GW; c++) { int hh = (int)(k->wf[c * 446 / GW] * 54); if (hh < 1) hh = 1; rect(GX + c, 100 - hh / 2, 1, hh, 0xFF2A5F99u); }
    for (int i = 0; i < gmn[d]; i++) rect(GX + (int)(gm[d][i] * GW / k->frames), 70, 2, 60, 0xFFFFD23Bu);
    double vst, span; ge_view(k, &vst, &span);
    { int x0 = GX + (int)(vst * GW / k->frames), w = (int)(span * GW / k->frames); if (w < 4) w = 4; rect(x0, 70, w, 2, 0xFFFFFFFFu); rect(x0, 128, w, 2, 0xFFFFFFFFu); rect(x0, 70, 2, 60, 0xFFFFFFFFu); rect(x0 + w - 2, 70, 2, 60, 0xFFFFFFFFu); }
    rect(GX + (int)(k->pos * GW / k->frames), 66, 2, 68, 0xFFFF7A2Fu);
    /* zoomed view */
    rect(GX, GVY, GW, GVH, 0xFF07090Bu);
    int phx = (int)((k->pos - vst) * GW / span);
    for (int c = 0; c < GW; c++) { double a = vst + span * c / GW; if (a < 0 || a >= k->frames) continue; int hh = (int)(wpeak(k, a, a + span / GW) * (GVH - 20)); if (hh < 1) hh = 1;
        rect(GX + c, GVY + GVH / 2 - hh / 2, 1, hh, c < phx ? 0xFF2A5F99u : 0xFF4AA8FFu); }
    if (gmn[d] && k->bpm > 0) { double bl = g_bl(k), n0 = ceil((vst - k->beat0) / bl);   /* the old (detected) grid, faint red at the bottom */
        for (double n = n0; n < n0 + 2000; n += 1) { double fp = k->beat0 + n * bl; if (fp > vst + span) break; rect(GX + (int)((fp - vst) * GW / span), GVY + GVH - 30, 1, 30, 0x99FF3B2Fu); } }
    if (k->bpm > 0) { double n0 = ceil(gbeat(d, vst));
        for (double n = n0; n < n0 + 2000; n += 1) { double fp = gframe(d, n); if (fp > vst + span) break; int x = (int)((fp - vst) * GW / span); if (x < 0 || x >= GW) continue;
            int bar = (((long)n) % 4 + 4) % 4 == 0; rect(GX + x, GVY, bar ? 2 : 1, GVH, bar ? 0xCCFFFFFFu : 0x55FFFFFFu);
            if (bar) { snprintf(b, sizeof b, "%ld", (long)floor(n / 4) + 1); text(GX + x + 5, GVY + GVH - 8, b, 11, 0, 0xAAFFFFFFu, 0, 0); } } }
    for (int i = 0; i < gmn[d]; i++) { int x = (int)((gm[d][i] - vst) * GW / span); if (x < -12 || x > GW + 12) continue; uint32_t mc = i == ge_sel ? 0xFFFFFFFFu : 0xFFFFD23Bu;
        if (x >= 0 && x < GW) rect(GX + x - 1, GVY, 3, GVH, mc); int hx = GX + x - 14; if (hx < GX) hx = GX; if (hx > GX + GW - 28) hx = GX + GW - 28;
        rect(hx, GVY, 28, 26, mc); snprintf(b, sizeof b, "%d", i + 1); text(hx + 14, GVY + 19, b, 13, 1, 0xFF0B0C0Eu, 1, 0); }
    if (phx >= 0 && phx < GW) rect(GX + phx - 1, GVY - 6, 3, GVH + 12, 0xFFFF7A2Fu);
    snprintf(b, sizeof b, "%.1f s across", ge_secs); text(GX + GW - 8, GVY + 18, b, 11, 0, 0xFF8B97A8u, 2, 0);
    /* row 1 */
    static const char *L1[8] = { "ADD MARKER", "DELETE MARKER", "NUDGE <", "NUDGE >", "PLAY / STOP", "METRONOME", "ZOOM -", "ZOOM +" };
    static const uint32_t C1[8] = { 0xFFFFD23Bu, 0xFFFF3B2Fu, 0xFFE8EAFFu, 0xFFE8EAFFu, 0xFFFF7A2Fu, 0xFF2FD16Bu, 0xFF4AA8FFu, 0xFF4AA8FFu };
    for (int i = 0; i < 8; i++) ge_btn(GB1[i][0], 504, GB1[i][1], 70, L1[i], C1[i], i == 4 ? (k->playing && k->vel > 0.3 && beat_phase(k) < 0.25) || (!k->playing) * 0 : i == 5 ? ge_metro : 0);
    /* row 2: songs */
    ge_btn(20, 592, 190, 70, "< PREV SONG", 0xFF4AA8FFu, 0); ge_btn(890, 592, 190, 70, "NEXT SONG >", 0xFF4AA8FFu, 0); ge_btn(1100, 592, 160, 70, "SAVE", 0xFF2FD16Bu, ge_dirty);
    rect(222, 592, 656, 70, 0xFF15171Au);
    if (ge_ti >= 0) snprintf(b, sizeof b, "Song %d of %d", ge_ti + 1, ntl); else snprintf(b, sizeof b, "%d songs", ntl);
    text(550, 616, b, 12, 0, 0xFF8B97A8u, 1, 0); text(550, 646, k->loading ? "Loading..." : k->name, 16, 1, 0xFFE8EDF4u, 1, 630);
    text(20, 706, "Tap the picture = move the playhead.  Drag a yellow marker to move it.  Drag empty space to scroll.  ADD MARKER while playing = on the kick you just heard.", 13, 0, 0xFF8B97A8u, 0, 1240);
    text(20, 732, "Put a marker on the kick every so often through the track (start, middle, end, and where the grid drifts). The grid bends to land on every marker.", 13, 0, 0xFF8B97A8u, 0, 1240);
    text(20, 762, "XL pads:  1 add   2 delete   3 / 4 nudge   5 play / stop          Saved with the cues (SAVE, REC, Done or changing song)", 13, 1, 0xFFFFD23Bu, 0, 1240);
}
/* 1.47 CONTROL MAP (the rest is after pop_req) */
enum { K_NONE, K_CUE, K_SYNC, K_KEY, K_CLEAR, K_PLAYSTOP, K_PLAY, K_STOP, K_DECK, K_UP, K_DOWN, K_LOAD, K_SAVE, K_STEM, K_FOLDER, K_BROWSE, K_RECMIX, K_LOOP, K_LOOPM, K_LOOPP, K_STEMS, K_GRID, K_TAP };
typedef struct { unsigned char kind, deck, arg; } act_t;   /* deck 0 = A, 1 = B, 2 = the picked deck */
static act_t map_pad[16], map_strip[16], map_btn[128]; static signed char map_knob[16] = { 0, 3, 2, 1, 4, 5, 6, 7, 8, 9, 10, 11, 14, 13, 12, 15 };
static void act_do(act_t a, int on, int src); static int act_light(act_t a, int *on, unsigned char rgb[3]); static void map_load(void);
static void xl_pad(int on, int pad) {   /* 1.8+1.23: pad 0 = bottom-left. Bottom 8 = deck A, top 8 = deck B; lower row CUE 1-4, upper row SYNC, KEY, CLEAR, PLAY/STOP */
    if (pad < 0 || pad > 15) return;
    if (ge >= 0) { if (!on) return; int p = pad % 8; if (p == 0) ge_add(); else if (p == 1) ge_del(); else if (p == 2) ge_nudge(-1); else if (p == 3) ge_nudge(1); else if (p == 4) start_stop(ge); return; }   /* 1.29 */
    act_do(map_pad[pad], on, pad);   /* 1.47 */
}

typedef struct { int on, f[2]; double x0[2], x[2], zoom0, fmid; } pinch_t; static pinch_t pz[2];

static void xl_button(int st, int d1, int d2);
static void stem_toggle(int d, int i) {   /* 1.45: screen button or strip button */
    if (!stx[d].pcm[i] || !stx[d].n[i]) { say("No %s stem for deck %c yet", STEMNAME[i], 'A' + d); return; }
    stem_on[d][i] = !stem_on[d][i]; L("deck %c %s %s", 'A' + d, STEMNAME[i], stem_on[d][i] ? "on" : "off"); }
static void grid_follow(void);
static void *xl_thread(void *arg) {   /* 1.13: XL buttons + pads straight away, not after the screen is drawn */
    int xs = *(int *)arg; unsigned char xb[16]; ssize_t k; int nlog = 0;
    while (!g_quit) { k = recv(xs, xb, sizeof xb, 0);
        if (k == 3 && xb[0] == 'X' && xb[1] == 'F') { pthread_mutex_lock(&mu); m_x = (xb[2] & 127) / 127.0; pthread_mutex_unlock(&mu); kn_t = now_ms(); continue; }   /* 1.30 Force crossfader */
        if (k != 5) continue;
        if (xb[0] == 'X' && xb[1] == 'B') { if (nlog < 40) { nlog++; L("XL %02x %02x %02x", xb[2], xb[3], xb[4]); } xl_button(xb[2], xb[3], xb[4]); }
        else if (xb[0] == 'X' && xb[1] == 'P') { if (nlog < 40) { nlog++; L("pad %d %s v%d", xb[3], xb[2] ? "on" : "off", xb[4]); } xl_pad(xb[2], xb[3]); } }
    return NULL;
}
static int pl_fd = -1, pl_flip; static struct sockaddr_in pl_to;
/* 1.30 KNOB SCREENS (1.31: 16 displays x 128 x 32, one per knob), column bytes page by page, LSB = top row -> edit 1.41 ('X' 'S' d + 512) */
#include "kfont.h"
static double *qk_val(int k); static int qk_centred(int k);
static void ks_text(unsigned char *fb, int x, int y, const char *t, int inv) {
    for (; *t; t++) { int c = (unsigned char)*t; if (c < 32 || c > 126) c = '?'; c -= 32;
        for (int q = KF_OFF[c]; q < KF_OFF[c + 1]; q++, x++) { if (x < 0 || x >= 128) continue; unsigned m = KF_COL[q];
            for (int r = 0; r < 11; r++) { int py = y + r; if (py < 0 || py >= 32) continue; int bit = (m >> r) & 1; if (inv) bit = !bit;
                if (bit) fb[(py / 8) * 128 + x] |= 1 << (py % 8); else fb[(py / 8) * 128 + x] &= ~(1 << (py % 8)); } } } }
static int ks_width(const char *t) { int w = 0; for (; *t; t++) { int c = (unsigned char)*t; if (c < 32 || c > 126) c = '?'; c -= 32; w += KF_OFF[c + 1] - KF_OFF[c]; } return w; }
static void ks_px(unsigned char *fb, int x, int y, int on) { if (x < 0 || x >= 128 || y < 0 || y >= 32) return; if (on) fb[(y / 8) * 128 + x] |= 1 << (y % 8); else fb[(y / 8) * 128 + x] &= ~(1 << (y % 8)); }
static void ks_value(int k, double v, char *o, size_t n) {
    if (k == 1 || k == 2 || k == 3 || k == 12 || k == 13 || k == 14) { double db = eqdb(v); if (db <= -59) snprintf(o, n, "KILL"); else snprintf(o, n, "%+.0f dB", db); }
    else if (k == 5 || k == 10) snprintf(o, n, "%+.0f dB", (v - 0.5) * 24);
    else if (k == 4 || k == 11) { if (fabs(v - 0.5) < 0.005) snprintf(o, n, "OFF"); else snprintf(o, n, "%s %.0f", v < 0.5 ? "LP" : "HP", fabs(v - 0.5) * 200); }
    else if (k == 8) { int a = (int)lround((1 - v) * 100), b = (int)lround(v * 100); snprintf(o, n, "A%d B%d", a, b); }
    else snprintf(o, n, "%.0f%%", v * 100); }
static void knob_screens(void) {   /* main loop: on change (30 ms) and every 3 s. 1.31: one knob per screen (16 x 128x32, display = knob 0-15) */
    static const char *NAME[16] = { "VOL A", "HI A", "MID A", "LOW A", "FILTER A", "TRIM A", "FX A", "MASTER", "X-FADE", "FX B", "TRIM B", "FILTER B", "LOW B", "MID B", "HI B", "VOL B" };
    static unsigned char last[16][512]; static long long lt[16], ldone; long long t = now_ms();
    if (pl_fd < 0 || t - ldone < 30) return; ldone = t;
    double val[16]; pthread_mutex_lock(&mu); for (int k = 0; k < 16; k++) val[k] = *qk_val(k); pthread_mutex_unlock(&mu);
    for (int d = 0; d < 16; d++) { unsigned char fb[512]; memset(fb, 0, sizeof fb); int k = map_knob[d]; int inv = kn_touch[d]; if (k < 0) { if (!memcmp(fb, last[d], 512) && t - lt[d] < 3000) continue; memcpy(last[d], fb, 512); lt[d] = t; unsigned char m[515] = { 'X', 'S', (unsigned char)d }; memcpy(m + 3, fb, 512); (void)u_packet(m, 515); continue; }   /* 1.47: knob with no job = blank screen */
        char vs[24]; ks_value(k, val[k], vs, sizeof vs);
        if (inv) for (int y = 0; y < 11; y++) for (int x = 8; x < 120; x++) ks_px(fb, x, y, 1);
        ks_text(fb, 64 - ks_width(NAME[k]) / 2, 0, NAME[k], inv);
        ks_text(fb, 64 - ks_width(vs) / 2, 12, vs, 0);
        const int x0 = 10, bwid = 108;   /* bar outline x0..x0+bwid-1, rows 25-30 */
        for (int x = x0; x < x0 + bwid; x++) { ks_px(fb, x, 25, 1); ks_px(fb, x, 30, 1); }
        for (int y = 26; y <= 29; y++) { ks_px(fb, x0 - 1, y, 1); ks_px(fb, x0 + bwid, y, 1); }
        if (qk_centred(k)) { int c = x0 + bwid / 2; int a = (int)lround((val[k] - 0.5) * (bwid - 2));
            for (int x = a < 0 ? c + a : c; x <= (a < 0 ? c : c + a); x++) for (int y = 27; y <= 28; y++) ks_px(fb, x, y, 1);
            ks_px(fb, c, 26, 1); ks_px(fb, c, 29, 1); }
        else { int bw = (int)lround(val[k] * (bwid - 2)); for (int x = x0 + 1; x < x0 + 1 + bw; x++) for (int y = 27; y <= 28; y++) ks_px(fb, x, y, 1); }
        if (!memcmp(fb, last[d], 512) && t - lt[d] < 3000) continue;
        memcpy(last[d], fb, 512); lt[d] = t; unsigned char m[515] = { 'X', 'S', (unsigned char)d }; memcpy(m + 3, fb, 512);
        (void)u_packet(m, 515); }
}
static int dim_by(act_t a) { int d = a.deck == 2 ? sel_deck : a.deck; return a.kind == K_CUE || a.kind == K_STEM ? 20 : a.kind == K_SYNC || a.kind == K_KEY || (a.kind == K_PLAYSTOP && dk[d].playing) ? 10 : 3; }
static void u_top(const unsigned char *c);
static void ps_light(int d, unsigned char *lo, unsigned char *hi) { deck_t *k = &dk[d]; int pl = k->playing || k->pend, g = pl && (k->pend || k->bpm <= 0 || beat_phase(k) < 0.25) ? 127 : 24, rd = !pl && k->pcm ? 48 : 8; lo[0] = 0; lo[1] = g; lo[2] = g > 100 ? 8 : 0; hi[0] = rd; hi[1] = hi[2] = 0; }
static void pad_lights(void) {   /* 1.10: main loop, every frame; sends on change and once a second */
    static unsigned char last[48]; static long long lt; unsigned char c[48], top[48]; memset(c, 0, sizeof c);
    if (pl_fd < 0) { pl_fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0); memset(&pl_to, 0, sizeof pl_to); pl_to.sin_family = AF_INET; pl_to.sin_port = htons(7497); pl_to.sin_addr.s_addr = htonl(0x7F000001);
        FILE *f = fopen(cfgp("decks-padlight.cfg"), "r"); if (f) { char w[16] = ""; if (fscanf(f, "%15s", w) == 1 && !strcmp(w, "flip")) pl_flip = 1; fclose(f); } if (pl_fd < 0) return; }
    for (int pad = 0; pad < 16; pad++) { int on = 0; unsigned char rgb[3]; int lit = act_light(map_pad[pad], &on, rgb);   /* 1.47: from the map */
        int L = pl_flip ? (3 - pad / 4) * 4 + pad % 4 : pad;
        if (ge >= 0) { int p = pad % 8; on = 1; deck_t *g = &dk[ge];   /* 1.29 GRID EDIT pads: 1 add, 2 delete, 3/4 nudge, 8 play/stop */
            static const unsigned char GC[5][3] = { {127,100,0}, {127,0,0}, {127,127,127}, {127,127,127}, {127,20,0} }; int gi = p < 4 ? p : p == 4 ? 4 : -1;
            if (gi == 4) on = !(g->playing && g->vel > 0.3) || beat_phase(g) < 0.25;
            if (gi >= 0) for (int ch = 0; ch < 3; ch++) c[L * 3 + ch] = on ? GC[gi][ch] : GC[gi][ch] / 5;
            continue; }
        if (lit) for (int ch = 0; ch < 3; ch++) c[L * 3 + ch] = on ? rgb[ch] : rgb[ch] / dim_by(map_pad[pad]); }
    memcpy(top, c, 48); for (int pad = 0; pad < 16; pad++) { int g = ge >= 0; if (g ? pad % 8 == 4 : map_pad[pad].kind == K_PLAYSTOP) { int L = pl_flip ? (3 - pad / 4) * 4 + pad % 4 : pad; ps_light(g ? ge : map_pad[pad].deck == 2 ? sel_deck : map_pad[pad].deck, c + L * 3, top + L * 3); } }
    u_top(top);
    { static long long tt0; static int chk; if (++chk >= 30) { chk = 0; if (!tt0 && !access("/tmp/fullban/padtest", F_OK)) { tt0 = now_ms(); L("pad colour chart on"); } }
      if (tt0) { static const unsigned char PADTEST[16][3] = { {127,0,0},{0,127,0},{0,0,127},{127,127,0},{127,0,127},{0,127,127},{127,127,127},{40,0,0},
                                                              {127,8,0},{127,20,0},{127,32,0},{127,48,0},{0,127,40},{0,127,0},{60,0,127},{0,40,127} };
          if (now_ms() - tt0 > 30000) { tt0 = 0; unlink("/tmp/fullban/padtest"); L("pad colour chart off"); } else memcpy(c, PADTEST, 48); } }
    long long t = now_ms(); if (!memcmp(c, last, 48) && t - lt < 1000) return;
    memcpy(last, c, 48); lt = t; unsigned char m[50] = { 'X', 'L' }; memcpy(m + 2, c, 48); (void)u_packet(m, 50);
}
static void button_lights(void) {   /* 1.46 (1.47: from the map): B0 <note> 00 off / 01 dim / 03 bright */
    static unsigned char last[128]; static long long lt; unsigned char v[128]; memset(v, 0, sizeof v); if (pl_fd < 0) return; long long t = now_ms();
    for (int n = 1; n < 128; n++) { int on = 0; unsigned char rgb[3]; if (act_light(map_btn[n], &on, rgb)) { int two = n == 0x32 || n == 0x29 || n == 0x0D || n == 0x4A || n == 0x33 || n == 0x22 || n == 0x3D || n == 0x35 || n == 0x23 || n == 0x24 || n == 0x09; int kd = map_btn[n].kind; if (kd == K_UP || kd == K_DOWN || kd == K_LOAD || kd == K_FOLDER || kd == K_BROWSE || kd == K_SAVE || kd == K_CLEAR || kd == K_LOOPM || kd == K_LOOPP) on = 1; v[n] = on ? (two ? 2 : 3) : 1; } }
    v[0x7B] = 2; v[0x30] = v[0x31] = 3;   /* MENU: hold = leave, SHIFT: hold = help */
    if (!memcmp(v, last, 128) && t - lt < 1000) return;
    memcpy(last, v, 128); lt = t; unsigned char m[130] = { 'X', 'K' }; memcpy(m + 2, v, 128); (void)u_packet(m, 130);
}
static void strip_lights(void) {   /* 1.45 (1.47: from the map): the 16 buttons under the Q-links, on change and once a second */
    static unsigned char last[48]; static long long lt; unsigned char c[48]; memset(c, 0, sizeof c); if (pl_fd < 0) return; mt_tick();
    for (int b = 0; b < 16; b++) { int on = 0; unsigned char rgb[3]; if (map_strip[b].kind == K_NONE) { mt_light(b, c + b * 3); continue; } if (!act_light(map_strip[b], &on, rgb)) continue; for (int ch = 0; ch < 3; ch++) c[b * 3 + ch] = on ? rgb[ch] : rgb[ch] / dim_by(map_strip[b]); }
    long long t = now_ms(); if (!memcmp(c, last, 48) && t - lt < 1000) return;
    memcpy(last, c, 48); lt = t; unsigned char m[50] = { 'X', 'Q' }; memcpy(m + 2, c, 48); (void)u_packet(m, 50);
}

/* ================================================================ touch */
enum { G_NONE, G_PLAT, G_PITCH, G_FADER, G_XF, G_KNOB, G_MASTER, G_CUEHOLD, G_WAVE, G_CUEDRAG, G_PINCH, G_GMARK, G_GPAN, G_GOVER,
       G_BWAVE, G_BCUE, G_BPINCH, G_PROW, G_FXAMT, G_FROW };   /* 1.40 */
typedef struct { int on, f[2]; double x0[2], x[2], w0; } bpinch_t; static bpinch_t bpz[2];
static volatile int pop_req = -1, load_req;   /* 1.40: XL buttons (own thread) ask, the main loop does it */
/* ================================================================ 1.47 CONTROL MAP */
static const char *KIND_NAME[] = { "NONE", "CUE", "SYNC", "KEY", "CLEAR", "PLAYSTOP", "PLAY", "STOP", "DECK", "UP", "DOWN", "LOAD", "SAVE", "STEM", "FOLDER", "BROWSE", "RECMIX", "LOOP", "LOOPHALF", "LOOPDOUBLE", "STEMS", "GRID", "TAP" };
static const char *KNOB_FN[16] = { "VOL_A", "HI_A", "MID_A", "LOW_A", "FILTER_A", "TRIM_A", "FX_A", "MASTER", "XFADE", "FX_B", "TRIM_B", "FILTER_B", "LOW_B", "MID_B", "HI_B", "VOL_B" };
static int save_note;
static int act_parse(const char *w, act_t *a) {   /* e.g. CUE1_A, SYNC_SEL, STEM_VOCALS_B, PLAY_SEL, UP, NONE */
    char n[40]; snprintf(n, sizeof n, "%s", w); for (char *c = n; *c; c++) *c = toupper((unsigned char)*c);
    memset(a, 0, sizeof *a); a->deck = 2; char *u = strrchr(n, '_');
    if (u && (!strcmp(u, "_A") || !strcmp(u, "_B") || !strcmp(u, "_SEL"))) { a->deck = u[1] == 'A' ? 0 : u[1] == 'B' ? 1 : 2; *u = 0; }
    if (!strncmp(n, "CUE", 3) && n[3] >= '1' && n[3] <= '4' && !n[4]) { a->kind = K_CUE; a->arg = n[3] - '1'; return 1; }
    if (!strncmp(n, "STEM_", 5)) { for (int i = 0; i < 4; i++) { char t[16]; snprintf(t, sizeof t, "%s", STEMNAME[i]); for (char *c = t; *c; c++) *c = toupper((unsigned char)*c); if (!strcmp(n + 5, t)) { a->kind = K_STEM; a->arg = i; return 1; } } return 0; }
    for (int k = 0; k < (int)(sizeof KIND_NAME / sizeof *KIND_NAME); k++) if (k != K_CUE && k != K_STEM && !strcmp(n, KIND_NAME[k])) { a->kind = k; return 1; }
    return 0; }
static void map_defaults(void) {
    static const char *PAD[16] = { "CUE1_A", "CUE2_A", "CUE3_A", "CUE4_A", "PLAYSTOP_A", "CLEAR_A", "SYNC_A", "KEY_A", "CUE1_B", "CUE2_B", "CUE3_B", "CUE4_B", "PLAYSTOP_B", "CLEAR_B", "SYNC_B", "KEY_B" };
    static const char *STR[16] = { "STEM_DRUMS_A", "STEM_BASS_A", "STEM_MELODY_A", "STEM_VOCALS_A", "NONE", "NONE", "NONE", "NONE", "NONE", "NONE", "NONE", "NONE", "STEM_DRUMS_B", "STEM_BASS_B", "STEM_MELODY_B", "STEM_VOCALS_B" };
    for (int i = 0; i < 16; i++) { act_parse(PAD[i], &map_pad[i]); act_parse(STR[i], &map_strip[i]); map_knob[i] = i; }
    map_knob[1] = 3; map_knob[3] = 1; map_knob[12] = 14; map_knob[14] = 12;
    memset(map_btn, 0, sizeof map_btn);
    act_parse("PLAY_SEL", &map_btn[0x53]); act_parse("STOP_SEL", &map_btn[0x51]); act_parse("DECK_A", &map_btn[0x4e]); act_parse("DECK_B", &map_btn[0x4f]);
    act_parse("UP", &map_btn[0x4c]); act_parse("DOWN", &map_btn[0x4d]); act_parse("LOAD", &map_btn[0x6f]); act_parse("SYNC_SEL", &map_btn[0x48]);
    act_parse("PLAY_SEL", &map_btn[0x52]); act_parse("SYNC_SEL", &map_btn[0x50]); act_parse("RECMIX", &map_btn[0x49]); act_parse("FOLDER", &map_btn[0x0D]); act_parse("BROWSE", &map_btn[0x29]); act_parse("CLEAR_SEL", &map_btn[0x09]); act_parse("LOOP_SEL", &map_btn[0x4A]); act_parse("LOOPHALF_SEL", &map_btn[0x37]); act_parse("LOOPDOUBLE_SEL", &map_btn[0x36]); act_parse("STEMS_SEL", &map_btn[0x22]); act_parse("GRID_SEL", &map_btn[0x33]); act_parse("SYNC_SEL", &map_btn[0x3D]); act_parse("TAP_SEL", &map_btn[0x35]); act_parse("DECK_A", &map_btn[0x23]); act_parse("DECK_B", &map_btn[0x24]);
    for (int q = 0; q < 4; q++) { char t[16]; snprintf(t, sizeof t, "CUE%d_SEL", q + 1); act_parse(t, &map_btn[0x44 + q]); }
    if (save_note > 0 && save_note < 128) act_parse("SAVE", &map_btn[save_note]); }
static void map_load(void) {   /* main loop: (re)read decks-map.cfg when it changes (checked once a second) */
    static long long chk; static time_t mt = -1; long long t = now_ms(); if (t - chk < 1000) return; chk = t;
    struct stat sb; time_t m = stat(cfgp("decks-map.cfg"), &sb) ? 0 : sb.st_mtime; if (m == mt) return; mt = m;
    map_defaults(); if (!m) { L("map: built-in (no decks-map.cfg)"); return; }
    FILE *f = fopen(cfgp("decks-map.cfg"), "r"); if (!f) return; char l[160]; int n = 0, bad = 0;
    while (fgets(l, sizeof l, f)) { char k[40], v[40]; if (l[0] == '#' || sscanf(l, " %39[^= ] = %39s", k, v) != 2) continue; act_t a; int i;
        if (!strncmp(k, "knob", 4) && (i = atoi(k + 4)) >= 1 && i <= 16) { int fn = -1; for (int q = 0; q < 16; q++) if (!strcasecmp(v, KNOB_FN[q])) fn = q;
            if (fn < 0 && strcasecmp(v, "NONE")) { bad++; continue; } map_knob[i - 1] = fn; n++; continue; }
        if (!act_parse(v, &a)) { bad++; continue; }
        if (!strncmp(k, "pad", 3) && (i = atoi(k + 3)) >= 1 && i <= 16) { map_pad[i - 1] = a; n++; }
        else if (!strncmp(k, "strip", 5) && (i = atoi(k + 5)) >= 1 && i <= 16) { map_strip[i - 1] = a; n++; }
        else if (!strncmp(k, "btn", 3) && (i = (int)strtol(k + 3, NULL, 0)) > 0 && i < 128) { map_btn[i] = a; n++; }
        else bad++; }
    fclose(f); L("map: decks-map.cfg %d lines%s", n, bad ? " (some not understood)" : ""); if (bad) say("Decks map: %d lines not understood", bad); }
static int to_start(int d);
static void stop_btn(int d) { static long long last, tap; static int td; long long t = now_ms(); int o = !d; if (t - tap < 500 && !dk[td].playing && !dk[td].pend) { tap = 0; last = t; to_start(td); return; }
    tap = t; td = d; if (!dk[d].playing && !dk[d].pend && (dk[o].playing || dk[o].pend) && t - last >= 1500) td = o; if (dk[d].playing || dk[d].pend) { start_stop(d); if (dk[d].playing) start_stop(d); last = t; say("Deck %c stopped", 65 + d); return; }
    if (t - last < 1500) return; if (dk[o].playing || dk[o].pend) { start_stop(o); if (dk[o].playing) start_stop(o); last = t; say("Deck %c stopped", 65 + o); } }
static double first_snd(deck_t *k) { long n = k->frames, m = (long)k->sr * 10; if (m > n) m = n; for (long f = 0; f < m; f++) if (abs(k->pcm[f * 2]) > 330 || abs(k->pcm[f * 2 + 1]) > 330) { double p = f - k->sr * 0.002; return p > 0 ? p : 0; } return 0; }
static int to_start(int d) { deck_t *k = &dk[d], *ot = &dk[!d]; int go = k->playing || k->pend; sel_deck = d;
    if (go && ot->vel > 0.3 && k->bpm > 0 && ot->bpm > 0) do_sync(d);
    pthread_mutex_lock(&mu); if (!k->pcm) { pthread_mutex_unlock(&mu); return 0; }
    double at = first_snd(k), v1 = 1 + k->pitch * (k->x2 ? 0.16 : 0.08); k->loop = 0; k->anchor = at; k->has_anchor = 1; k->pos = at;
    if (!go) k->vel = 0;
    else { k->vfollow = 1; double ph = ot->pcm && ot->bpm > 0 && k->bpm > 0 && ot->vel > 0.3 ? beat_phase(ot) : 0;
        if (ph < 0.06) { if (ph > 0) k->pos = at + ph * 60.0 * k->sr / k->bpm; k->playing = 1; k->vel = v1; k->pend = 0; }
        else { k->playing = 0; k->vel = 0; k->pend = 1; k->pend_pos = at; k->pend_ph = ph; } }
    pthread_mutex_unlock(&mu); say("Deck %c back to the start", 65 + d); return go; }
static void act_do(act_t a, int on, int src) {   /* src 0-15 pads, 16-31 strip, 32+note buttons: for hold times */
    static long long t0[160]; int d = a.deck == 2 ? sel_deck : a.deck; if (src < 0 || src >= 160) return;
    if (a.kind == K_CUE) { int col = a.arg;
        if (clr_t0[d]) { if (on) { pthread_mutex_lock(&mu); if (dk[d].cueset[col]) { dk[d].cueset[col] = 0; say("Deck %c cue %d deleted", 'A' + d, col + 1); } pthread_mutex_unlock(&mu); clr_used[d] = 1; } return; }
        if (on) { t0[src] = now_ms(); cue_down(d, col); } else if (t0[src]) { cue_up(d, col, now_ms() - t0[src]); t0[src] = 0; } return; }
    if (a.kind == K_CLEAR) {
        if (on && src < 16 && (dk[d].playing || dk[d].pend)) { to_start(d); clr_t0[d] = 0; return; }
        if (on) { clr_t0[d] = now_ms(); clr_used[d] = 0; }
        else { if (clr_t0[d] && !clr_used[d] && now_ms() - clr_t0[d] >= 1500) { pthread_mutex_lock(&mu); for (int q = 0; q < 4; q++) dk[d].cueset[q] = 0; pthread_mutex_unlock(&mu); say("Deck %c: all cues deleted", 'A' + d); }
               else if (clr_t0[d] && !clr_used[d] && src < 16 && !dk[d].playing && !dk[d].pend && now_ms() - clr_t0[d] < 500) to_start(d);
               clr_t0[d] = 0; } return; }
    if (a.kind == K_TAP) { tap_tempo(d, on); return; }
    if (!on) return;
    switch (a.kind) {
    case K_SYNC: sync_user = 1; do_sync(d); sync_user = 0; break;
    case K_KEY: dk[d].keylock = !dk[d].keylock; say("Deck %c KEY lock %s", 'A' + d, dk[d].keylock ? "on" : "off"); break;
    case K_PLAYSTOP: sel_deck = d; if (clr_t0[d] && !clr_used[d] && !dk[d].playing && !dk[d].pend) { to_start(d); clr_used[d] = 1; } start_stop(d); break;
    case K_PLAY: if (!dk[d].playing) start_stop(d); break;
    case K_STOP: stop_btn(d); break;
    case K_FOLDER: ui_ask(U_FOLDER); break;
    case K_LOOP: loop_toggle(d); break;
    case K_LOOPM: loop_size(d, 0); break;
    case K_LOOPP: loop_size(d, 1); break;
    case K_STEMS: stems_all(d); break;
    case K_GRID: ui_ask(U_GRID); break;
    case K_BROWSE: ui_ask(U_BROWSE); break;
    case K_RECMIX: ui_ask(U_REC); break;
    case K_DECK: if (fbr) { ui_ask(d ? U_RIGHT : U_LEFT); break; } sel_deck = d; if (pop >= 0) pop = d; break;
    case K_UP: if (fbr) ui_ask(U_UP); else if (pop >= 0 && tcur > 0) tcur--; break;
    case K_DOWN: if (fbr) ui_ask(U_DOWN); else if (pop >= 0 && tcur < ntl - 1) tcur++; break;
    case K_LOAD: if (fbr) ui_ask(U_SEL); else if (pop >= 0) load_req = 1; else pop_req = sel_deck; break;
    case K_SAVE: ui_ask(U_SAVE); break;
    case K_STEM: stem_toggle(d, a.arg); break; } }
static int act_light(act_t a, int *on, unsigned char rgb[3]) {   /* 0 = no light; else *on + its colour */
    static const unsigned char LEDC[8][3] = { {127,127,127}, {0,20,127}, {0,127,127}, {60,0,127}, {0,127,8}, {127,64,0}, {127,0,0}, {127,20,0} };
    static const unsigned char SC[4][3] = { {0,40,127}, {60,0,127}, {0,127,127}, {127,127,127} }, WH[3] = { 127, 127, 127 };
    int d = a.deck == 2 ? sel_deck : a.deck; deck_t *k = &dk[d]; const unsigned char *c = WH; *on = 0; int play = k->playing && k->vel > 0.3;
    switch (a.kind) {
    case K_NONE: return 0;
    case K_CUE: c = LEDC[a.arg]; *on = k->cueset[a.arg]; break;
    case K_SYNC: c = LEDC[4]; *on = k->lock || now_ms() - sync_t[d] < 600; break;
    case K_KEY: c = LEDC[5]; *on = k->keylock; break;
    case K_CLEAR: c = LEDC[6]; *on = clr_t0[d] != 0; break;
    case K_PLAYSTOP: c = LEDC[7]; *on = k->pcm && !k->playing; if (play || k->pend) { *on = 1; if (k->bpm > 0 && !k->pend) *on = beat_phase(k) < 0.25; } break;
    case K_PLAY: c = LEDC[4]; *on = play; break;
    case K_STOP: c = LEDC[6]; *on = dk[0].playing || dk[1].playing; break;
    case K_DECK: *on = sel_deck == d; break;
    case K_UP: case K_DOWN: case K_LOAD: *on = pop >= 0 || fbr; break;
    case K_FOLDER: *on = fbr; break;
    case K_LOOP: *on = k->loop; break;
    case K_LOOPM: case K_LOOPP: *on = 0; break;
    case K_STEMS: *on = !(stem_on[d][0] && stem_on[d][1] && stem_on[d][2] && stem_on[d][3]); break;
    case K_GRID: *on = ge >= 0; break;
    case K_TAP: *on = tap_held || (play && k->bpm > 0 && beat_phase(k) < 0.25); break;
    case K_BROWSE: *on = pop >= 0 && !fbr; break;
    case K_RECMIX: *on = rec_on; break;
    case K_SAVE: c = LEDC[6]; *on = now_ms() - save_t < 1000; break;
    case K_STEM: if (!stx[d].pcm[a.arg] || !stx[d].n[a.arg]) return 0; c = SC[a.arg]; *on = stem_on[d][a.arg]; break; }
    memcpy(rgb, c, 3); return 1; }
typedef struct { int kind, a, b, x0, y0; double v0, lang, lt; long long t0; } grab_t;
static grab_t gr[10];
static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; }
static void touch_move(int f, int x, int y);
static void touch_down(int f, int x, int y, int *quit) {
    grab_t *g = &gr[f]; memset(g, 0, sizeof *g); g->x0 = x; g->y0 = y; g->t0 = now_ms();
    if (about_on) { about_on = 0; return; }
    if (ge >= 0) { deck_t *k = &dk[ge]; double vst, span; ge_view(k, &vst, &span);   /* 1.29 GRID EDIT screen */
        if (in(x, y, 1150, 6, 116, 44)) { ge_close(); return; }
        if (!k->pcm || k->frames <= 0) { if (in(x, y, 20, 592, 190, 70)) ge_song(-1); if (in(x, y, 890, 592, 190, 70)) ge_song(1); return; }
        if (in(x, y, GX, 62, GW, 76)) { g->kind = G_GOVER; touch_move(f, x, y); return; }
        if (in(x, y, GX, GVY, GW, GVH)) { int best = -1, bd = 22; for (int i = 0; i < gmn[ge]; i++) { int mx = GX + (int)((gm[ge][i] - vst) * GW / span), dx = abs(mx - x); if (dx < bd) { bd = dx; best = i; } }
            if (best >= 0) { g->kind = G_GMARK; g->a = best; ge_sel = best; g->v0 = gm[ge][best]; return; }
            g->kind = G_GPAN; g->v0 = vst + span / 2; return; }
        for (int i = 0; i < 8; i++) if (in(x, y, GB1[i][0], 504, GB1[i][1], 70)) { switch (i) {
            case 0: ge_add(); break; case 1: ge_del(); break; case 2: ge_nudge(-1); break; case 3: ge_nudge(1); break;
            case 4: start_stop(ge); if (k->playing) ge_follow = 1; break; case 5: ge_metro = !ge_metro; break;
            case 6: if (ge_secs < 60) ge_secs *= 2; break; case 7: if (ge_secs > 0.5) ge_secs /= 2; break; } return; }
        if (in(x, y, 20, 592, 190, 70)) { ge_song(-1); return; } if (in(x, y, 890, 592, 190, 70)) { ge_song(1); return; }
        if (in(x, y, 1100, 592, 160, 70)) { cues_save(); ge_dirty = 0; return; }
        return; }
    if (fbr) { if (in(x, y, 76, 128, 1112, FROWS * 60)) { g->kind = G_FROW; g->a = ftop + (y - 128) / 60; g->b = 0; g->v0 = ftop; } else fold_touch(x, y); return; }
    if (pop >= 0) {   /* 1.40 LOAD POPUP */
        if (kbd && kbd_touch(x, y)) return;
        if (in(x, y, 590, 452, 170, 45)) { kbd = !kbd; return; } if (in(x, y, 768, 452, 130, 45)) { fold_show(); return; }
        if (!in(x, y, 40, 446, 1200, 346) || in(x, y, 1120, 458, 105, 33)) { pop_close(); return; }
        for (int t = 0; t < 2; t++) if (in(x, y, 290 + t * 150, 458, 141, 33)) { if (ptab != t) { ptab = t; scan_tab(); tcur = 0; ptop = 0; } return; }
        if (in(x, y, 905, 458, 205, 33)) {   /* 1.44 delete ALL saved stems (second tap within 3 s) */
            if (del_arm == -2 && now_ms() - del_t < 3000) { int n = 0, kept = 0; DIR *d = opendir(STEMDIR); struct dirent *e; char p[700];
                while (d && (e = readdir(d))) { if (e->d_name[0] == '.' && (!e->d_name[1] || e->d_name[1] == '.')) continue; snprintf(p, sizeof p, "%s/%s", STEMDIR, e->d_name);
                    if (stems_busy(p)) { kept++; continue; } rm_dir(p); n++; }
                if (d) closedir(d); L("deleted all saved stems: %d tracks (%d kept - splitting now)", n, kept); say(kept ? "Stems deleted (%d tracks) - 1 kept: splitting now" : "Stems deleted (%d tracks)", n); scan_tab(); del_arm = -1; }
            else { del_arm = -2; del_t = now_ms(); }
            return; }
        for (int r = 0; r < PROWS; r++) { int i = ptop + r, ry = 528 + r * 62; if (i >= ntl || !tin[i].hasdir || !in(x, y, 1102, ry + 8, 118, 40)) continue;   /* 1.44 one track */
            char b2[300], dd[700]; stem_base(tl[i].path, b2, sizeof b2); snprintf(dd, sizeof dd, "%s/%s", STEMDIR, b2);
            if (del_arm == i && now_ms() - del_t < 3000) { if (stems_busy(dd)) say("Splitting now - stems kept"); else { rm_dir(dd); L("deleted stems of %s", b2); say("Stems deleted: %s", b2); }
                int keep = tcur; scan_tab(); tcur = keep < ntl ? keep : tcur; del_arm = -1; }
            else { del_arm = i; del_t = now_ms(); }
            return; }
        if (in(x, y, 52, 528, 1177, PROWS * 62)) { g->kind = G_PROW; g->a = ptop + (y - 528) / 62; g->b = 0; g->v0 = ptop; }
        return; }
    if (fx_pop >= 0) { int bx, by, bw, bh, d = fx_pop; fx_box(d, &bx, &by, &bw, &bh);   /* 1.40 FX chooser */
        if (!in(x, y, bx, by, bw, bh)) { fx_pop = -1; if (in(x, y, DXo[d] + 342, 544, 116, 44)) return; }
        else { for (int i = 0; i < nfx; i++) if (in(x, y, bx + 6, by + 40 + i * 30, bw - 12, 28)) { pthread_mutex_lock(&mu);
                    if (i == 0) m_fx[d] = 0; else { fx_sel[d] = i; if (m_fx[d] < 0.005) m_fx[d] = 0.5; } pthread_mutex_unlock(&mu); kn_t = now_ms(); return; }
            if (in(x, y, bx + 60, by + bh - 44, bw - 64, 40)) { g->kind = G_FXAMT; g->a = d; touch_move(f, x, y); }
            return; } }
    if (in(x, y, 236, 6, 118, 44)) { snd_flip(); return; }
    if (in(x, y, 356, 6, 90, 44)) { about_on = 1; return; }
    if (in(x, y, 795, 6, 86, 44)) { ge_open(0); return; }   /* 1.29 */
    if (in(x, y, 891, 6, 86, 44)) { ge_open(1); return; }
    if (in(x, y, 1222, 6, 44, 44)) { *quit = 1; return; }
    if (in(x, y, 1091, 6, 115, 44)) { rec_toggle(); return; }
    if (in(x, y, 989, 6, 86, 44)) { pop_open(sel_deck); return; }   /* 1.40: Tracks = the load popup */
    for (int d = 0; d < 2; d++) if (in(x, y, WV_X, WV_Y[d] - 4, WV_W, WV_H + 8)) { deck_t *k = &dk[d]; if (!k->pcm) { pop_open(d); return; }   /* 1.40 big waveform */
        sel_deck = d; bpinch_t *p = &bpz[d];
        for (int o = 0; o < 10; o++) if (o != f && (gr[o].kind == G_BWAVE || gr[o].kind == G_BCUE) && gr[o].a == d) {   /* second finger: pinch */
            p->on = 1; p->f[0] = o; p->f[1] = f; p->x0[0] = p->x[0] = gr[o].lt; p->x0[1] = p->x[1] = x; p->w0 = wv_secs[d]; gr[o].kind = G_BPINCH; g->kind = G_BPINCH; g->a = d; return; }
        double span = wv_secs[d] * k->sr, st = k->pos - span / 2; g->a = d; g->lt = x; g->v0 = k->pos;
        for (int q = 0; q < 4; q++) if (k->cueset[q]) { double cx = WV_X + (k->cue[q] - st) * WV_W / span; if (fabs(x - cx - 7) < 18) { g->kind = G_BCUE; g->b = q; return; } }
        g->kind = G_BWAVE; return; }
    for (int d = 0; d < 2; d++) { int ox = DXo[d], oy = DYo; deck_t *k = &dk[d];
        double rr = hypot(x - PCX(d), y - PCY);
        if (rr < 172 || in(x, y, ox, 440, 470, 193)) sel_deck = d;
        if (rr < 172) { g->kind = G_PLAT; g->a = d; g->lang = atan2(y - PCY, x - PCX(d)); g->lt = now_s(); pthread_mutex_lock(&mu); k->touch = 1; k->touch_vel = 0; pthread_mutex_unlock(&mu); return; }
        if (in(x, y, ox, oy + 318, 60, 48)) { start_stop(d); return; }              /* START-STOP (bigger than drawn) */
        if (in(x, y, ox + 60, oy + 334, 28, 32)) { k->rpm45 = 0; return; }
        if (in(x, y, ox + 88, oy + 334, 30, 32)) { k->rpm45 = 1; return; }
        if (in(x, y, ox + 416, oy + 156, 44, 32)) { k->x2 = !k->x2; return; }
        if (hypot(x - (ox + 402), y - (oy + 295)) < 16) { k->pitch = 0; return; }
        if (in(x, y, ox + 412, oy + 190, 50, 140)) { g->kind = G_PITCH; g->a = d; return; }
        if (in(x, y, ox + 40, 444, 300, 46)) { pop_open(d); return; }   /* 1.40: tap the name = load popup */
        for (int q = 0; q < 4; q++) if (in(x, y, ox + 12 + q * 75, 492, 69, 46)) { g->kind = G_CUEHOLD; g->a = d; g->b = q; cue_down(d, q); return; }
        if (in(x, y, ox + 312, 492, 69, 46)) { sync_user = 1; do_sync(d); sync_user = 0; return; }
        if (in(x, y, ox + 387, 492, 69, 46)) { k->keylock = !k->keylock; say("Deck %c KEY lock %s", 'A' + d, k->keylock ? "on" : "off"); return; }
        for (int i = 0; i < 4; i++) if (in(x, y, ox + 12 + i * 82, 542, 76, 46)) { stem_toggle(d, i); return; }
        if (in(x, y, ox + 342, 542, 116, 46)) { fx_names(); fx_pop = fx_pop == d ? -1 : d; return; } }
    for (int c = 0; c < 2; c++) { int cx = MXo + KCX[c];
        for (int k = 0; k < 5; k++) if (hypot(x - cx, y - (MYo + KY[k])) < 26) { g->kind = G_KNOB; g->a = c; g->b = k; g->v0 = *knob_val(c, k); return; }
        if (in(x, y, cx - 26, MYo + 342, 52, 32)) { m_cue[c] = !m_cue[c]; return; }
        if (in(x, y, cx - 26, MYo + 380, 52, 140)) { g->kind = G_FADER; g->a = c; return; } }
    if (hypot(x - (MXo + 144), y - (MYo + 358)) < 28) { g->kind = G_MASTER; g->v0 = m_master; return; }
    if (in(x, y, MXo + 40, MYo + 515, 210, 50)) { g->kind = G_XF; return; }
}
static void touch_move(int f, int x, int y) {
    grab_t *g = &gr[f]; double v;
    if (ge >= 0) { deck_t *k = &dk[ge]; double vst, span; ge_view(k, &vst, &span); if (!k->pcm || k->frames <= 0) return;   /* 1.29 */
        if (g->kind == G_GOVER) { double fr = (double)(x - GX) / GW * k->frames; if (fr < 0) fr = 0; if (fr > k->frames - 1) fr = k->frames - 1;
            if (!(k->playing && k->vel > 0.3)) { pthread_mutex_lock(&mu); k->pos = fr; pthread_mutex_unlock(&mu); ge_follow = 1; } else { ge_follow = 0; ge_cen = fr; } }
        else if (g->kind == G_GMARK && g->a < gmn[ge]) { pthread_mutex_lock(&mu); ge_move(ge, g->a, g->v0 + (x - g->x0) * span / GW); pthread_mutex_unlock(&mu); }
        else if (g->kind == G_GPAN && (g->b || abs(x - g->x0) > 8)) { g->b = 1; ge_follow = 0; ge_cen = g->v0 - (x - g->x0) * span / GW; }
        return; }
    switch (g->kind) {
    case G_FROW: if (abs(y - g->y0) > 12) g->b = 1; if (g->b) { int t = (int)g->v0 - (int)floor((y - g->y0) / 60.0); if (t > nfe - FROWS) t = nfe - FROWS; if (t < 0) t = 0; ftop = t; if (fcur < ftop) fcur = ftop; if (fcur >= ftop + FROWS) fcur = ftop + FROWS - 1; } break;
    case G_PROW: if (abs(y - g->y0) > 10) g->b = 1; if (g->b) { int t = (int)g->v0 - (int)floor((y - g->y0) / 62.0); if (t > ntl - PROWS) t = ntl - PROWS; if (t < 0) t = 0; ptop = t; if (tcur < ptop) tcur = ptop; if (tcur >= ptop + PROWS) tcur = ptop + PROWS - 1; } break;
    case G_FXAMT: { int bx, by, bw, bh; fx_box(g->a, &bx, &by, &bw, &bh); v = (x - bx - 70) / (double)(bw - 84); pthread_mutex_lock(&mu); m_fx[g->a] = v < 0 ? 0 : v > 1 ? 1 : v; if (m_fx[g->a] >= 0.005 && fx_sel[g->a] == 0) fx_sel[g->a] = 1; pthread_mutex_unlock(&mu); kn_t = now_ms(); break; }
    case G_BWAVE: { deck_t *k = &dk[g->a]; if (!g->b && abs(x - g->x0) < 8) { g->lt = x; break; }   /* 1.41: drag = finger on the record (sound like the platter) */
        double t = now_s(); if (!g->b) { g->b = 1; g->lt = x; g->v0 = t; pthread_mutex_lock(&mu); k->touch = 1; k->touch_vel = 0; k->touch_t = t; pthread_mutex_unlock(&mu); break; }
        double dt = t - g->v0; if (dt < 0.004) dt = 0.004; double fpx = wv_secs[g->a] * k->sr / WV_W;
        pthread_mutex_lock(&mu); k->touch_vel = -(x - g->lt) * fpx / dt / (k->sr ? k->sr : SR); k->touch_t = t; pthread_mutex_unlock(&mu); g->lt = x; g->v0 = t; break; }
    case G_BCUE: { deck_t *k = &dk[g->a]; double span = wv_secs[g->a] * k->sr, fr = k->pos + (x - 7 - WV_X - WV_W / 2) * span / WV_W; if (fr < 0) fr = 0; if (fr > k->frames - 1) fr = k->frames - 1; k->cue[g->b] = fr; g->lt = x; break; }
    case G_BPINCH: { int d = g->a; bpinch_t *p = &bpz[d]; if (!p->on) break; if (f == p->f[0]) p->x[0] = x; else if (f == p->f[1]) p->x[1] = x; else break;
        double d0 = fabs(p->x0[0] - p->x0[1]), d1 = fabs(p->x[0] - p->x[1]); if (d0 < 20) d0 = 20; if (d1 < 20) d1 = 20; double w = p->w0 * d0 / d1; wv_secs[d] = w < 2 ? 2 : w > 64 ? 64 : w; break; }
    case G_PLAT: { deck_t *k = &dk[g->a]; double a = atan2(y - PCY, x - PCX(g->a)), t = now_s(), da = a - g->lang;
        while (da > M_PI) da -= 2 * M_PI; while (da < -M_PI) da += 2 * M_PI; double dt = t - g->lt; if (dt < 0.004) dt = 0.004;
        double rpmrate = (k->rpm45 ? 45.0 : 100.0 / 3) / 60.0 * 2 * M_PI;
        pthread_mutex_lock(&mu); k->touch_vel = (da / dt) / rpmrate; k->touch_t = t; pthread_mutex_unlock(&mu); g->lang = a; g->lt = t; break; }
    case G_PITCH: v = (y - (DYo + 260)) / 53.0; dk[g->a].pitch = v < -1 ? -1 : v > 1 ? 1 : v; if (dk[g->a].lock) { dk[g->a].lock = 0; dk[g->a].lock_corr = 1; say("Deck %c unlocked (pitch moved)", 'A' + g->a); } break;
    case G_FADER: v = (MYo + 498 - y) / 98.0; m_fad[g->a] = v < 0 ? 0 : v > 1 ? 1 : v; break;
    case G_XF: v = (x - (MXo + 78)) / 132.0; m_x = v < 0 ? 0 : v > 1 ? 1 : v; break;
    case G_KNOB: v = g->v0 + (g->y0 - y) / 160.0; if (fabs(v - 0.5) < 0.025) v = 0.5; *knob_val(g->a, g->b) = v < 0 ? 0 : v > 1 ? 1 : v; break;
    case G_MASTER: v = g->v0 + (g->y0 - y) / 160.0; m_master = v < 0 ? 0 : v > 1 ? 1 : v; break;
    case G_CUEDRAG: { deck_t *k = &dk[g->a]; double vst, vsp; wview(k, &vst, &vsp); int ox = g->a ? 796 : 14; double fr = vst + (x - ox - 12) / 446.0 * vsp;
        if (fr < 0) fr = 0; if (fr > k->frames - 1) fr = k->frames - 1; k->cue[g->b] = fr; g->lt = x; break; }
    case G_WAVE: { deck_t *k = &dk[g->a]; if (!g->b && abs(x - g->x0) < 8) { g->lt = x; break; }
        double vst, vsp; wview(k, &vst, &vsp); if (k->zoom > 1.01) { k->vfollow = 0; k->vcen = g->v0 - (x - g->x0) / 446.0 * vsp; } g->lt = x; g->b = 1; break; }
    case G_PINCH: { int d = g->a; pinch_t *p = &pz[d]; deck_t *k = &dk[d]; if (!p->on) break; int ox = d ? 796 : 14;
        if (f == p->f[0]) p->x[0] = x; else if (f == p->f[1]) p->x[1] = x; else break;
        double d0 = fabs(p->x0[0] - p->x0[1]), d1 = fabs(p->x[0] - p->x[1]); if (d0 < 20) d0 = 20; if (d1 < 20) d1 = 20;
        double z = p->zoom0 * d1 / d0; if (z < 1) z = 1; if (z > 200) z = 200; k->zoom = z;
        double sp = k->frames / z, st = p->fmid - ((p->x[0] + p->x[1]) / 2 - ox - 12) / 446 * sp; k->vcen = st + sp / 2; k->vfollow = 0; break; }
    }
}
static void touch_up(int f, int x, int y) {
    grab_t *g = &gr[f]; (void)y;
    if (ge >= 0) { deck_t *k = &dk[ge];   /* 1.29: a tap on the big picture moves the playhead there */
        if (g->kind == G_GPAN && !g->b && k->pcm) { double vst, span; ge_view(k, &vst, &span); double fr = vst + (double)(x - GX) / GW * span;
            if (fr < 0) fr = 0; if (fr > k->frames - 1) fr = k->frames - 1; pthread_mutex_lock(&mu); k->pos = fr; pthread_mutex_unlock(&mu); if (!ge_follow) ge_cen = fr; ge_sel = -1; }
        g->kind = G_NONE; return; }
    if (g->kind == G_PLAT) { pthread_mutex_lock(&mu); dk[g->a].touch = 0; pthread_mutex_unlock(&mu); }
    if (g->kind == G_FROW && !g->b && fbr && g->a < nfe) fold_in(g->a);
    if (g->kind == G_PROW && !g->b && pop >= 0 && g->a < ntl) { int d = pop; tcur = g->a; load_track(d, g->a); if (dk[d].loading) pop_close(); }   /* 1.40 */
    if (g->kind == G_BWAVE && g->b) { pthread_mutex_lock(&mu); dk[g->a].touch = 0; pthread_mutex_unlock(&mu); }   /* 1.41: let go = the deck carries on as it was */
    if (g->kind == G_BWAVE && !g->b) { deck_t *k = &dk[g->a]; double fr = k->pos + (x - WV_X - WV_W / 2) * wv_secs[g->a] * k->sr / WV_W;   /* 1.40 tap = jump there */
        if (fr < 0) fr = 0; if (fr > k->frames) fr = k->frames; pthread_mutex_lock(&mu); k->pos = fr; pthread_mutex_unlock(&mu); }
    if (g->kind == G_BPINCH) { bpinch_t *p = &bpz[g->a]; if (p->on) { p->on = 0; int o = p->f[0] == f ? p->f[1] : p->f[0]; if (o >= 0 && o < 10 && gr[o].kind == G_BPINCH) gr[o].kind = G_NONE; } }
    if (g->kind == G_CUEHOLD) cue_up(g->a, g->b, now_ms() - g->t0);
    if (g->kind == G_WAVE && !g->b) { deck_t *k = &dk[g->a]; double vst, vsp; wview(k, &vst, &vsp); int ox = g->a ? 796 : 14;   /* tap = jump there */
        double fr = vst + (x - ox - 12) / 446.0 * vsp; if (fr < 0) fr = 0; if (fr > k->frames) fr = k->frames; k->pos = fr; }
    if (g->kind == G_PINCH) { pinch_t *p = &pz[g->a]; if (p->on) { p->on = 0; int o = p->f[0] == f ? p->f[1] : p->f[0]; if (o >= 0 && o < 10 && gr[o].kind == G_PINCH) gr[o].kind = G_NONE; } }
    g->kind = G_NONE;
}
static void idle_touch(void) {   /* a finger held still on the record = record held */
    double t = now_s(); pthread_mutex_lock(&mu);
    for (int d = 0; d < 2; d++) if (dk[d].touch && t - dk[d].touch_t > 0.05) dk[d].touch_vel *= 0.5;
    pthread_mutex_unlock(&mu);
}


/* ---- 1.3: the XL's own buttons + touch strip (from fullban_edit.so 1.10, UDP 7496: 'X' 'B' status d1 d2) ---- */
static int strip_on, strip_msb, strip_last = -1; static double strip_t;
static int save_note = -1;   /* 1.23: from /data/fullban/decks-keys.cfg SAVE=0x.. */
/* 1.30 Q-LINKS: knob k (0-15) -> what it moves */
static double *qk_val(int k) {
    static double *t[16]; if (!t[0]) { double *m[16] = { &m_fad[0], &m_hi[0], &m_mid[0], &m_low[0], &m_filt[0], &m_trim[0], &m_fx[0], &m_master, &m_x,
        &m_fx[1], &m_trim[1], &m_filt[1], &m_low[1], &m_mid[1], &m_hi[1], &m_fad[1] }; memcpy(t, m, sizeof m); }
    return t[k]; }
static int qk_centred(int k) { return k == 1 || k == 2 || k == 3 || k == 4 || k == 5 || k == 10 || k == 11 || k == 12 || k == 13 || k == 14; }
static void qk_turn(int k, int v) {   /* relative: 1..63 = right, 65..127 = left */
    int steps = v < 64 ? v : v - 128; double *p = qk_val(k);
    pthread_mutex_lock(&mu); static int hold[16];
    double o = *p, n = o + steps * 0.01;
    if (qk_centred(k) && ((o < 0.5 && n > 0.5) || (o > 0.5 && n < 0.5))) { n = 0.5; hold[k] = 4; }   /* stop at the middle once */
    else if (qk_centred(k) && o == 0.5 && hold[k] > 0) { hold[k]--; n = 0.5; }
    *p = n < 0 ? 0 : n > 1 ? 1 : n; pthread_mutex_unlock(&mu); kn_t = now_ms(); }
static void xl_button(int st, int d1, int d2) {
    if ((st == 0x90 || st == 0x80) && d1 >= 0x5C && d1 <= 0x6B) { if (d1 >= 0x60 && d1 <= 0x67 && map_strip[d1 - 0x5C].kind == K_NONE) { if (st == 0x90 && d2 > 0) mt_next(); return; } act_do(map_strip[d1 - 0x5C], st == 0x90 && d2 > 0, 16 + d1 - 0x5C); return; }   /* 1.45 strip buttons (1.47: map) */
    int on = (st == 0x90 && d2 > 0), off = (st == 0x80 || (st == 0x90 && d2 == 0));
    if (st == 0xB0 && d1 >= 0x10 && d1 <= 0x1F) { int f = map_knob[d1 - 0x10]; if (f >= 0) qk_turn(f, d2); return; }   /* 1.30 (1.47: map) */
    if ((st == 0x90 || st == 0x80) && d1 >= 0x0E && d1 <= 0x1D) { kn_touch[d1 - 0x0E] = on; kn_t = now_ms(); return; }   /* kn_touch = by KNOB (screen) */
    if (st == 0xB0) { if (d1 == 0x21) { strip_msb = d2; return; }
        int v = strip_msb * 128 + d2; double t = now_s();
        if (strip_on && strip_last >= 0) { deck_t *k = &dk[sel_deck]; double dt = t - strip_t; if (dt < 0.004) dt = 0.004;
            double rps = (k->rpm45 ? 45.0 : 100.0 / 3) / 60.0, revs = (v - strip_last) / 16383.0 * 0.75;   /* the whole strip = 3/4 of a turn */
            pthread_mutex_lock(&mu); k->touch_vel = revs / dt / rps; k->touch_t = t; pthread_mutex_unlock(&mu); }
        strip_last = v; strip_t = t; return; }
    if (d1 == 0x41) {   /* finger on / off the strip */
        pthread_mutex_lock(&mu); deck_t *k = &dk[sel_deck];
        if (on) { strip_on = 1; k->touch = 1; k->touch_vel = 0; k->touch_t = now_s(); } else if (off) { strip_on = 0; k->touch = 0; }
        pthread_mutex_unlock(&mu); return; }
    if (d1 == 0x3D && ge >= 0 && (st == 0x90 || st == 0x80)) { if (on) ge_metro = !ge_metro; return; }   /* in GRID EDIT it is the click */
    if ((st == 0x90 || st == 0x80) && d1 > 0 && d1 < 128 && map_btn[d1].kind) { act_do(map_btn[d1], on, 32 + d1); return; }   /* 1.47: every other button from the map */
}

/* ================================================================ main */
static void setup(void) {
    img_load(&im_bg, png_bg, sizeof png_bg); img_load(&im_plat[0], png_platter_A, sizeof png_platter_A); img_load(&im_plat[1], png_platter_B, sizeof png_platter_B);
    img_load(&im_sheen, png_sheen, sizeof png_sheen); img_load(&im_arm, png_arm, sizeof png_arm); img_load(&im_pcap, png_pcap, sizeof png_pcap);
    img_load(&im_fcap, png_fcap, sizeof png_fcap); img_load(&im_xcap, png_xcap, sizeof png_xcap);
    stbtt_InitFont(&ft[0], ttf_Regular, 0); stbtt_InitFont(&ft[1], ttf_SemiBold, 0);
    bg_repaint(); wv_prepare(); fx_names();   /* 1.40 */
    for (int d = 0; d < 2; d++) lamp_prepare(d, PCX(d), PCY, DXo[d] + 40, DYo + 282);
    m_x = 0.5;
}
#include "unit.inc"
int main(int argc, char **argv) {
    lg = fopen(cfgp("decks.log"), "w"); if (!lg) lg = stderr;
    signal(SIGTERM, on_sig); signal(SIGINT, on_sig); signal(SIGPIPE, SIG_IGN);
    setup();
    if (argc > 2 && !strcmp(argv[1], "--png")) {   /* test: one frame to a PPM */
        px = malloc(PIXSZ); scan_tracks();
        if (argc > 3) { loadjob *j = malloc(sizeof *j); j->d = 0; j->mp3 = !strcasecmp(argv[3] + strlen(argv[3]) - 4, ".mp3"); snprintf(j->path, sizeof j->path, "%s", argv[3]); snprintf(j->name, sizeof j->name, "%s", "Test track"); loader(j); dk[0].pos = dk[0].frames / 3; dk[0].cueset[0] = 1; dk[0].cue[0] = dk[0].frames / 5; dk[0].cueset[2] = 1; dk[0].cue[2] = dk[0].frames * 0.6; dk[0].cueset[3] = 1; dk[0].cue[3] = dk[0].frames * 0.8; }
        if (getenv("FB_GE") && dk[0].pcm) { snprintf(deck_path[0], sizeof deck_path[0], "%s", argv[3]); dk[0].pos = dk[0].sr * 20.3; gm[0][0] = dk[0].sr * 0.5; gm[0][1] = dk[0].sr * 20.02; gm[0][2] = dk[0].sr * 40.0; gmn[0] = 3; ge_open(0); ge_sel = 1; ge_metro = 1; }   /* test */
        if (getenv("FB_GE2") && dk[0].pcm) { gmn[0] = 0; snprintf(deck_path[0], sizeof deck_path[0], "%s", argv[3]); ge_open(0); double bl = 44100 * 60 / 128.3; double at[3] = { 0.5 * 44100 + 3 * bl, 0.5 * 44100 + 40 * bl, 0.5 * 44100 + 100 * bl };
            for (int i = 0; i < 3; i++) { dk[0].pos = at[i] + 44100 * 0.04; ge_add(); }
            for (int i = 0; i < gmn[0]; i++) printf("m%d %.1f (true %.1f)\n", i, gm[0][i], at[i]);
            for (int i = 0; i < 3; i++) printf("beat at true kick %d: %.4f  bpm %.3f\n", i, gbeat(0, at[i]), gbpm(0, at[i]));
            printf("beat 120 frame %.1f true %.1f\n", gframe(0, 120 - 3), 0.5 * 44100 + 120 * bl); return 0; }
        if (getenv("FB_B") && argc > 4) { loadjob *j = malloc(sizeof *j); j->d = 1; j->mp3 = 0; snprintf(j->path, sizeof j->path, "%s", argv[4]); snprintf(j->name, sizeof j->name, "Happy House - Siouxsie and the Banshees"); loader(j); dk[1].pos = dk[1].frames * 0.4; dk[1].cueset[0] = 1; dk[1].cue[0] = dk[1].pos + dk[1].sr * 0.6; }
        if (getenv("FB_MUTE")) stem_on[0][3] = 0, stem_g[0][3] = 0;
        if (getenv("FB_STRIP")) { map_load(); int fd = socket(AF_INET, SOCK_DGRAM, 0); struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(7497); a.sin_addr.s_addr = htonl(0x7F000001); bind(fd, (struct sockaddr *)&a, sizeof a);   /* test 1.45 */
            for (int g = 0; g < 50 && !stx[0].pcm[0]; g++) { usleep(100000); }
            xl_button(0x90, 0x5D, 127); xl_button(0x80, 0x5D, 0); xl_button(0x90, 0x60, 127); xl_button(0x90, 0x6A, 127); pad_lights(); strip_lights(); button_lights();
            unsigned char b[64]; long n; do n = recv(fd, b, sizeof b, MSG_DONTWAIT); while (n == 50 && b[1] == 0x4C); { unsigned char kb[200]; long kn = recv(fd, kb, sizeof kb, MSG_DONTWAIT); button_lights(); kn = recv(fd, kb, sizeof kb, MSG_DONTWAIT); printf("K msg %ld %c%c play53=%d stop51=%d rec50=%d left4e=%d right4f=%d cue44=%d sync48=%d 52=%d 35=%d\n", kn, kb[0], kb[1], kb[2+0x53], kb[2+0x51], kb[2+0x50], kb[2+0x4e], kb[2+0x4f], kb[2+0x44], kb[2+0x48], kb[2+0x52], kb[2+0x35]); } printf("A on: %d %d %d %d  msg %ld %c%c\n", stem_on[0][0], stem_on[0][1], stem_on[0][2], stem_on[0][3], n, b[0], b[1]);
            for (int i = 0; i < 16; i++) printf("btn%2d %3d %3d %3d\n", i + 1, b[2 + i * 3], b[3 + i * 3], b[4 + i * 3]); return 0; }
        if (getenv("FB_FX")) { m_fx[0] = 0.6; fx_sel[0] = 1; fx_pop = 0; }
        if (getenv("FB_POP")) pop_open(0);
        if (getenv("FB_DEL")) { int x = getenv("FB_ALL") ? 1000 : 1160, y = getenv("FB_ALL") ? 470 : 550; { int q = 0; touch_down(0, x, y, &q); } touch_up(0, x, y); printf("after 1 tap: armed %d\n", del_arm); { int q = 0; touch_down(0, x, y, &q); } touch_up(0, x, y);
            struct stat sb; printf("after 2 taps: Happy House stems %s, msg '%s'\n", stat("/none", &sb) ? "GONE" : "still there", msg); pop_open(0); }   /* test */
        if (getenv("FB_GROW")) { double w = atof(getenv("FB_GROW")); long long t0 = now_ms(); while (now_ms() - t0 < w * 1000) { stems_grow(0); usleep(100000); } printf("grown: done %ld of %ld state %s\n", stx[0].done, stx[0].frames, stx[0].state); }   /* test */
        dk[0].ang = 0.6; dk[1].ang = 2.1; dk[0].playing = 1; dk[0].pitch = 0.25; m_fad[1] = 0.4; m_x = 0.3; m_hi[0] = 0.2; m_filt[1] = 0.8; vu_l = 0.5; vu_r = 0.3;
        draw(); FILE *f = fopen(argv[2], "wb"); fprintf(f, "P6\n%d %d\n255\n", W, H);
        for (int i = 0; i < W * H; i++) { unsigned char c[3] = { px[i] >> 16, px[i] >> 8, px[i] }; fwrite(c, 1, 3, f); } fclose(f);
        long long t0 = now_ms(); for (int i = 0; i < 30; i++) draw(); printf("draw %.1f ms\n", (now_ms() - t0) / 30.0); return 0; }
    if (argc > 3 && !strcmp(argv[1], "--render")) {   /* test: play deck A through the engine into a WAV (scratch at 2 s, brake at the end) */
        loadjob *j = malloc(sizeof *j); j->d = 0; j->mp3 = !strcasecmp(argv[3] + strlen(argv[3]) - 4, ".mp3"); snprintf(j->path, sizeof j->path, "%s", argv[3]); snprintf(j->name, sizeof j->name, "test"); loader(j);
        double secs = argc > 4 ? atof(argv[4]) : 6; long n = (long)(secs * SR); FILE *f = fopen(argv[2], "w+b"); wav_header(f, 0); dk[0].playing = 1; m_x = 0; if (getenv("FB_MUTE")) stem_on[0][3] = 0;   /* test: vocals muted */
        float fb2[512]; int16_t b[512]; long done = 0;
        while (done < n) { double t = done / (double)SR;
            if (t > 2 && t < 3) { dk[0].touch = 1; dk[0].touch_vel = sin((t - 2) * 2 * M_PI * 3) * 2.5; } else dk[0].touch = 0;
            if (t > secs - 1) dk[0].playing = 0;
            mix_block(fb2, NULL, 256); for (int q = 0; q < 512; q++) b[q] = (int16_t)(fb2[q] * 32767); fwrite(b, 4, 256, f); done += 256; }
        wav_header(f, done); fclose(f); printf("rendered %ld frames, vu %.2f\n", done, vu_l); return 0; }

    const char *app = (argc > 1 && argv[1][0] != '-') ? argv[1] : "decks";
    L("Fullban Decks 1.0.2%s", "");
    return u_run();
}
