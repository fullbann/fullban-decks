/* unit.inc - Fullban Decks, public XL version: the MPC app stays open. Pictures, sound, pads and lights go through shared memory to the add-in
 * inside the MPC (addin.c); touch is read here. Written from Akai's published docs (mpc-sdk, MIT) and the Linux input interface.
 * Made by Fullban - built with Claude. DECKS_SIM=<folder> = tests. */
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sched.h>
#include "shm.h"
static const char *u_sim; static fd_shm *Z; static int u_pid;
static int u_link(void) { int fd = open(FD_SHM, O_RDWR | O_CLOEXEC); struct stat sb; if (fd < 0 || fstat(fd, &sb) || sb.st_size < (off_t)sizeof(fd_shm)) { if (fd >= 0) close(fd); L("the add-in is not in the MPC"); return 0; }
    Z = mmap(0, sizeof(fd_shm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); close(fd); if (Z == MAP_FAILED || Z->magic != FD_MAGIC || kill((pid_t)Z->mpc_pid, 0)) { L("the add-in is not running"); return 0; }
    if (Z->open && now_ms() - Z->beat < 1500) { L("Decks is open already"); return 0; } if (!Z->have_screen) { L("the MPC has not shown a picture yet"); return 0; } u_pid = Z->mpc_pid; return 1; }
static volatile uint8_t *mt_out(int k) { static const int A[3] = { 16, 0, 12 }; if (!Z) return 0; int i = A[k / 2] + (k & 1) * 2; return i < 16 ? &Z->vu[i] : &Z->vum[i - 16]; }   /* MAIN, left panel, USB IN */
static void u_show(const uint32_t *src) { memcpy(Z->px, src, sizeof Z->px); __atomic_add_fetch(&Z->pic, 1, __ATOMIC_RELEASE); }
/* the MPC dims the screen when it feels no touch, and while Decks is open it feels none: keep the light as it was when Decks opened */
static int u_num(const char *p) { int v = -1; FILE *f = fopen(p, "r"); if (f) { if (fscanf(f, "%d", &v) != 1) v = -1; fclose(f); } return v; }
static void u_set(const char *p, int v) { FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%d\n", v); fclose(f); } }
static void u_light(void) { static char b[400], w[400]; static int full = -2, said;
    if (full == -2) { const char *base = u_sim ? u_sim : "/sys/class/backlight"; full = -1; DIR *d = opendir(base); struct dirent *e; if (d) { while ((e = readdir(d))) { if (e->d_name[0] == '.') continue; snprintf(b, sizeof b, "%s/%s/brightness", base, e->d_name); snprintf(w, sizeof w, "%s/%s/bl_power", base, e->d_name); if ((full = u_num(b)) >= 0) break; } closedir(d); } L("screen light: %d", full); }
    if (full < 0) return; int v = u_num(b); if (v > full) full = v; else if (v >= 0 && v < full) { u_set(b, full); if (said++ < 5) L("screen light: the MPC turned it down to %d, back to %d", v, full); } if (u_num(w) > 0) { u_set(w, 0); if (said++ < 5) L("screen light: was off, on again"); } }
static void *u_beat(void *a) { (void)a; while (!g_quit) { Z->beat = now_ms(); u_light(); if ((int)Z->mpc_pid != u_pid || kill(u_pid, 0)) { L("the MPC has gone"); g_quit = 1; } usleep(100000); } return NULL; }
static int snd_dst(void) { return Z ? Z->dst : 0; }
static void snd_flip(void) { if (!Z) return; Z->dst = !Z->dst; FILE *f = fopen(cfgp("sound.cfg"), "w"); if (f) { fprintf(f, "%d\n", Z->dst); fclose(f); } say(Z->dst ? "Sound goes to MPC input USB 21/22: pick it on an audio track" : "Sound goes to outputs 1/2"); }
/* ---------------- touch */
static int u_tfd = -1, u_mx = 2047, u_my = 2047; static struct { int id, x, y, was, lx, ly; } u_s[10]; static int u_slot;
static void u_touch_open(void) {
    for (int i = 0; i < 10; i++) { u_s[i].id = -1; }
    if (u_sim) { char p[300]; snprintf(p, sizeof p, "%s/touch", u_sim); u_tfd = open(p, O_RDONLY | O_NONBLOCK); return; }
    for (int i = 0; i < 24 && u_tfd < 0; i++) { char p[40], n[128] = ""; snprintf(p, sizeof p, "/dev/input/event%d", i); int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof n), n); if (strstr(n, "ouchscreen")) { u_tfd = fd; if (ioctl(fd, EVIOCGRAB, 1)) L("touch: the MPC feels it too (%d)", errno); struct input_absinfo a; if (!ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &a) && a.maximum > 0) u_mx = a.maximum; if (!ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &a) && a.maximum > 0) u_my = a.maximum; L("touch: %s %s %d x %d", p, n, u_mx, u_my); } else close(fd); }
    if (u_tfd < 0) L("touch: none found");
}
static void u_touch(int *quit) {
    struct input_event e[64]; ssize_t n;
    while (u_tfd >= 0 && (n = read(u_tfd, e, sizeof e)) > 0) for (int i = 0; i < (int)(n / sizeof *e); i++) {
        if (e[i].type == EV_ABS) { int v = e[i].value; if (e[i].code == ABS_MT_SLOT) u_slot = v < 0 ? 0 : v; else if (u_slot > 9) ; else if (e[i].code == ABS_MT_TRACKING_ID) u_s[u_slot].id = v; else if (e[i].code == ABS_MT_POSITION_X) u_s[u_slot].x = v; else if (e[i].code == ABS_MT_POSITION_Y) u_s[u_slot].y = v; }
        else if (e[i].type == EV_SYN && e[i].code == SYN_REPORT) for (int s = 0; s < 10; s++) {
            int X = u_s[s].y * (W - 1) / u_my, Y = (H - 1) - u_s[s].x * (H - 1) / u_mx, on = u_s[s].id >= 0;
            if (on && !u_s[s].was) touch_down(s, X, Y, quit); else if (on && (X != u_s[s].lx || Y != u_s[s].ly)) touch_move(s, X, Y); else if (!on && u_s[s].was) touch_up(s, u_s[s].lx, u_s[s].ly);
            u_s[s].was = on; if (on) { u_s[s].lx = X; u_s[s].ly = Y; } } }
}
/* ---------------- pads, knobs, buttons and lights, through the add-in */
static volatile long long u_menu;
static long u_packet(const void *vp, size_t n) { const unsigned char *b = vp; int ch = 0;
    #define PUT(d, s, k) if (memcmp(d, s, k)) { memcpy(d, s, k); ch = 1; }
    if (n == 50 && b[1] == 'L') { PUT(Z->pad, b + 2, 48) } else if (n == 50 && b[1] == 'Q') { PUT(Z->strip, b + 2, 48) } else if (n == 130 && b[1] == 'K') { PUT(Z->btn, b + 2, 128) } else if (n == 515 && b[1] == 'S' && b[2] < 16) { PUT(Z->oled[b[2]], b + 3, 512) }
    if (ch) __atomic_add_fetch(&Z->lseq, 1, __ATOMIC_RELEASE); return n; }
static void u_top(const unsigned char *c) { if (Z && memcmp((void *)Z->padt, c, 48)) { memcpy((void *)Z->padt, c, 48); __atomic_add_fetch(&Z->lseq, 1, __ATOMIC_RELEASE); } }   /* the top half of the pads */
static const unsigned char U_PAD[16] = { 0x25, 0x24, 0x2A, 0x52, 0x28, 0x26, 0x2E, 0x2C, 0x30, 0x2F, 0x2D, 0x2B, 0x31, 0x37, 0x33, 0x35 };
static void u_msg(int st, int a, int b) {
    static int nl; if (nl < 3000 && ((st & 0xEF) == 0x80 || (st == 0xB0 && a != 0x64 && a != 0x21 && a != 0x22 && !(a >= 0x10 && a <= 0x1F)))) { nl++; if ((st & 0xF0) == 0x90 || st == 0xB0) L("surface %02x %02x %02x", st, a, b); }   /* presses only */
    int ch = st & 15, k = st & 0xF0; if (ch == 9) { if (k != 0x90 && k != 0x80) return; for (int i = 0; i < 16; i++) if (U_PAD[i] == a) xl_pad(k == 0x90 && b > 0, i); return; }
    if (ch) return; if ((k == 0x90 || k == 0x80) && a == 0x7B) { u_menu = k == 0x90 && b ? now_ms() : 0; return; }   /* hold MENU = leave */
    if ((k == 0x90 || k == 0x80) && (a == 0x30 || a == 0x31)) { u_shift_t = now_ms(); u_shift = k == 0x90 && b; return; }
    if (k == 0xB0 && a == 0x64) { ui_ask(U_WHEEL + (b < 64 ? b : b - 128)); return; }   /* data wheel = the lists */
    if (k == 0xB0 && !(a >= 0x10 && a <= 0x1F) && a != 0x21 && a != 0x22) return;
    xl_button(st, a, b); }
static void *u_midi_thread(void *arg) { (void)arg; Z->mr = Z->mw; while (!g_quit) { uint32_t w = __atomic_load_n(&Z->mw, __ATOMIC_ACQUIRE), r = Z->mr; if (w == r) { usleep(1000); continue; } while (r != w) { uint8_t *m = Z->midi[r % FD_MIDI]; int a = m[0], b = m[1], c = m[2]; Z->mr = ++r; u_msg(a, b, c); } } return NULL; }
/* ---------------- sound: into the ring the add-in empties at the MPC's own pace */
static void *u_audio(void *arg) { (void)arg; cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(6, &cs); if (!u_sim) sched_setaffinity(0, sizeof cs, &cs); struct sched_param sp = { .sched_priority = 20 }; if (!u_sim && pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp)) L("sound: no realtime");
    float fb[128 * 2], fx[128 * 2]; Z->aw = Z->ar_out = Z->ar_in = 0;
    while (!g_quit) { uint32_t w = Z->aw, r = Z->dst ? Z->ar_in : Z->ar_out; int have = (int)(w - r); if (have < 0 || have > FD_RING) have = 0; if (have >= 768) { usleep(700); continue; }
        mix_block(fb, fx, 128); for (int i = 0; i < 128; i++) { float *q = Z->snd + (size_t)((w + i) % FD_RING) * 4; q[0] = fb[i * 2]; q[1] = fb[i * 2 + 1]; q[2] = fx[i * 2]; q[3] = fx[i * 2 + 1]; } __atomic_store_n(&Z->aw, w + 128, __ATOMIC_RELEASE); }
    return NULL; }
/* ---------------- run */
static void u_snap(void) { static int n; char p[300]; snprintf(p, sizeof p, "%s/shot%d.ppm", u_sim, n++); FILE *f = fopen(p, "wb"); if (!f) return; fprintf(f, "P6\n%d %d\n255\n", W, H); for (int i = 0; i < W * H; i++) { fputc(px[i] >> 16 & 255, f); fputc(px[i] >> 8 & 255, f); fputc(px[i] & 255, f); } fclose(f); }
static int u_run(void) {
    u_sim = getenv("DECKS_SIM"); find_dirs(); if (!u_link()) return 1; { FILE *f = fopen(cfgp("sound.cfg"), "r"); int v = 0; if (f) { if (fscanf(f, "%d", &v) != 1) v = 0; fclose(f); } Z->dst = v == 1; }
    scan_tracks(); px = malloc(PIXSZ); draw(); u_show(px); u_touch_open(); pl_fd = 1; save_note = 0x32;  map_load(); pad_lights(); strip_lights(); button_lights(); knob_screens(); Z->late = 0; Z->beat = now_ms(); Z->open = 1;
    pthread_t at, rt, mt, bt; pthread_create(&bt, NULL, u_beat, NULL); pthread_create(&at, NULL, u_audio, NULL); pthread_create(&rt, NULL, rec_thread, NULL); pthread_create(&mt, NULL, u_midi_thread, NULL); L("on screen, stems %s", Z->split_ok ? "ready" : "not from here");
    long long t0 = now_ms(), last = 0, ts = t0, tg = 0; int quit = 0, frames = 0; double worst = 0, sum = 0; int lim = getenv("DECKS_SECS") ? atoi(getenv("DECKS_SECS")) : 0;
    while (!g_quit && !quit) {
        struct pollfd p = { u_tfd, POLLIN, 0 }; poll(&p, u_tfd >= 0, 5); u_touch(&quit);
        map_load(); pad_lights(); strip_lights(); button_lights(); knob_screens(); grid_follow();
        while (uqr != __atomic_load_n(&uqw, __ATOMIC_ACQUIRE)) { int c = uq[uqr % 32]; uqr++; ui_do(c); }
        if (pop_req >= 0) { int d = pop_req; pop_req = -1; if (ge < 0) pop_open(d); }
        if (load_req) { load_req = 0; if (pop >= 0 && tcur < ntl) { int d = pop; load_track(d, tcur); if (dk[d].loading) pop_close(); } }
        idle_touch(); long long t = now_ms(); if (t - tg >= 400) { tg = t; stems_grow(0); stems_grow(1); } if (u_menu && t - u_menu > 1200) { L("MENU held"); quit = 1; } if (lim && t - t0 > lim * 1000LL) { L("time limit"); quit = 1; }
        if (t - last >= 33) { last = t; vu_l *= 0.82f; vu_r *= 0.82f; double a = now_s(); draw(); u_show(px); a = (now_s() - a) * 1000; sum += a; if (a > worst) worst = a; frames++; }
        if (u_sim) { char q[300]; snprintf(q, sizeof q, "%s/snap", u_sim); if (!unlink(q)) u_snap(); }
        if (t - ts >= 10000) { L("%d pictures in 10 s, %.1f ms each, worst %.1f; sound late %u", frames, sum / (frames ? frames : 1), worst, Z->late); ts = t; frames = 0; sum = worst = 0; } }
    if (rec_on) rec_on = 0; usleep(200000); g_quit = 1; pthread_join(at, NULL); memset((void *)Z->vu, 0, 20); Z->open = 0; if (u_tfd >= 0) { ioctl(u_tfd, EVIOCGRAB, 0); close(u_tfd); } L("closed"); return 0; }
