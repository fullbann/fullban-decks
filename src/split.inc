#define DRWAV_API static
#define DRWAV_PRIVATE static
#define DRMP3_API static
#define DRMP3_PRIVATE static
#define DR_WAV_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#define DR_WAV_NO_STDIO_WARNINGS
#include "dr_wav.h"
#include "dr_mp3.h"
#include <stdbool.h>
#define DS_REQ FD_RUN "/split"

#define dslog lg
#define sf_now_ms now_ms
#include "sigs.inc"
static uintptr_t ds_at[9];
enum { DS_STR, DS_STRD, DS_MOUNT, DS_REL, DS_RUN, DS_FEED, DS_FIN, DS_KILL, DS_FLAG };
typedef struct { void *obj, *ctrl, *pad; } ds_sp;   /* 24 bytes = returned through x8, like std::shared_ptr from the C++ side */
typedef void (*ds_strc_t)(void *self, const char *s);
typedef void (*ds_strd_t)(void *self);
typedef ds_sp (*ds_mount_t)(void *stdstr);
typedef void (*ds_rel_t)(void *ctrl);
typedef void (*ds_run_t)(float sr, void *runner, int nch, int maxblk, int hq, int residual, void *acb, void *ecb, int nthreads, void *exe, int feedback);
typedef void (*ds_feed_t)(void *runner, float **ch, int n);
typedef void (*ds_one_t)(void *runner);
typedef int (*ds_flag_t)(void);
typedef struct { char *p; size_t len; union { char buf[16]; size_t cap; } u; } ds_lstr;   /* libstdc++ std::string */
typedef struct { void *data[2]; void *mgr; void *inv; } ds_stdfn;                         /* libstdc++ std::function */
/* output: Vocals L/R, Bass L/R, Drums L/R, Other L/R from Akai -> our files */
static const char *DS_FILE[4] = { "vocals", "bass", "drums", "melody" };
typedef struct { FILE *f[4]; long frames, total; int sr, err; long long t_hdr; char dir[600]; } ds_out;
static int ds_hdr(FILE *f, long frames, int sr) {
    uint8_t h[44]; uint32_t d = (uint32_t)(frames * 4); memcpy(h, "RIFF", 4); uint32_t v = 36 + d; memcpy(h + 4, &v, 4); memcpy(h + 8, "WAVEfmt ", 8);
    v = 16; memcpy(h + 16, &v, 4); uint16_t s = 1; memcpy(h + 20, &s, 2); s = 2; memcpy(h + 22, &s, 2); v = sr; memcpy(h + 24, &v, 4); v = sr * 4; memcpy(h + 28, &v, 4);
    s = 4; memcpy(h + 32, &s, 2); s = 16; memcpy(h + 34, &s, 2); memcpy(h + 36, "data", 4); memcpy(h + 40, &d, 4);
    long here = ftell(f); return here >= 0 && !fseek(f, 0, SEEK_SET) && fwrite(h, 1, 44, f) == 44 && !fseek(f, here < 44 ? 44 : here, SEEK_SET);
}
static int ds_status(const ds_out *o, const char *state, const char *msg) {
    char p[700], q[710]; snprintf(p, sizeof p, "%s/.split", o->dir); snprintf(q, sizeof q, "%s.new", p);
    FILE *f = fopen(q, "w"); if (!f) return 0; int ok = fprintf(f, "%s %ld %ld %d %s\n", state, o->frames, o->total, o->sr, msg ? msg : "") > 0; if (fclose(f)) ok = 0;
    if (!ok || rename(q, p)) { unlink(q); return 0; } return 1;
}
/* stopped before the end: close what is open, take the part-made stems away (that also makes room for the message), say why */
static void ds_fail(ds_out *o, const char *msg) { char p[700]; for (int s = 0; s < 4; s++) { if (o->f[s]) fclose(o->f[s]); o->f[s] = 0; snprintf(p, sizeof p, "%s/%s.wav", o->dir, DS_FILE[s]); unlink(p); }
    if (!ds_status(o, "error", msg)) dslog("could not write the message file in %s", o->dir); dslog("stems: %s", msg); }
static long ds_free_mb(void) { long kb = -1; char l[120]; FILE *f = fopen("/proc/meminfo", "r"); if (!f) return -1; while (fgets(l, sizeof l, f)) if (sscanf(l, "MemAvailable: %ld", &kb) == 1) break; fclose(f); return kb < 0 ? -1 : kb / 1024; }
static volatile int ds_err;
static ds_out *ds_cur;
static bool ds_mgr(void *dest, const void *src, int op) { if (op == 0) *(void **)dest = 0; else if (op == 1) *(const void **)dest = src; else if (op == 2) memcpy(dest, src, 16); return false; }
static bool ds_audio(const void *data, float ***chp, int *np) {
    ds_out *o = *(ds_out *const *)data; float **ch = *chp; int n = *np; if (!o || n <= 0 || o->err) return true;
    static int16_t *b; static int bn; if (n > bn) { free(b); b = malloc((size_t)n * 4); bn = b ? n : 0; if (!b) { o->err = 1; return true; } }
    for (int s = 0; s < 4; s++) { if (!o->f[s]) continue; const float *L = ch[s * 2], *R = ch[s * 2 + 1];
        for (int i = 0; i < n; i++) { float l = L[i] * 32767.f, r = R[i] * 32767.f; if (l > 32767) l = 32767; if (l < -32768) l = -32768; if (r > 32767) r = 32767; if (r < -32768) r = -32768;
            b[i * 2] = (int16_t)lrintf(l); b[i * 2 + 1] = (int16_t)lrintf(r); }
        if (fwrite(b, 4, n, o->f[s]) != (size_t)n) o->err = 2; }
    o->frames += n;
    long long now = sf_now_ms(); if (now - o->t_hdr >= 1000) { o->t_hdr = now; for (int s = 0; s < 4; s++) if (o->f[s] && (!ds_hdr(o->f[s], o->frames, o->sr) || fflush(o->f[s]))) o->err = 2; if (!o->err) ds_status(o, "running", ""); }
    return true;
}
static void ds_errcb(const void *data, int *e) { (void)data; ds_err = *e; }
static const char *ds_content(char *out, size_t cap) {
    const char *dirs[8] = { "/nvme/Features" }; int nd = 1; static char md[6][300]; DIR *d = opendir("/media");
    if (d) { struct dirent *e; while ((e = readdir(d)) && nd < 7) if (e->d_name[0] != '.') { snprintf(md[nd - 1], sizeof md[0], "/media/%s/Features", e->d_name); dirs[nd] = md[nd - 1]; nd++; } closedir(d); }
    for (int i = 0; i < nd; i++) for (int k = 0; k < 2; k++) { struct stat st; snprintf(out, cap, "%s/%s", dirs[i], k ? "audiohelper-az04.sqsh.signed" : "AudioHelper-az04.sqsh.signed");
        if (!stat(out, &st) && S_ISREG(st.st_mode) && st.st_size > 1000000) return out; }
    return 0;
}
/* a newer request for the same deck (or none left = removed) -> stop */
static char ds_runreq[300];
static int ds_superseded(char deck) {
    DIR *d = opendir(DS_REQ); if (!d) return 0; struct dirent *e; int r = 0; char mine[300]; snprintf(mine, sizeof mine, "%s", ds_runreq);
    while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l < 7 || strcmp(e->d_name + l - 4, ".req")) continue;
        if (e->d_name[l - 5] == deck && strcmp(e->d_name, mine) > 0) r = 1; }
    closedir(d); return r;
}
static void *ds_ahead(void *x) {   /* read the splitter's program in one go: it starts seconds sooner */
    int fd = open(x, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0; static char b[1 << 20]; while (read(fd, b, sizeof b) > 0) ; close(fd); return 0; }
static int ds_busy(void) {   /* the MPC itself is splitting (Sample Edit) */
    DIR *d = opendir("/proc"); if (!d) return 0; struct dirent *e; int r = 0; while (!r && (e = readdir(d))) { if (e->d_name[0] < '1' || e->d_name[0] > '9') continue; char p[300], c[40] = ""; snprintf(p, sizeof p, "/proc/%s/comm", e->d_name); FILE *f = fopen(p, "r"); if (!f) continue; if (fgets(c, sizeof c, f) && !strncmp(c, "stems-proc", 10)) r = 1; fclose(f); } closedir(d); return r; }
static void ds_split(const char *track, const char *dir, char deck, uintptr_t base) {
    ds_out o; memset(&o, 0, sizeof o); snprintf(o.dir, sizeof o.dir, "%s", dir);
    char msg[160] = ""; long long t0 = sf_now_ms();
    { char p[620]; snprintf(p, sizeof p, "%s", dir); for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; } mkdir(p, 0755); }
    (void)base; for (int i = 0; i < 9; i++) if (!ds_at[i] || !ds_is((void *)ds_at[i], &ds_sig[i])) { ds_status(&o, "error", "this MPC version is not known yet"); dslog("function %d not as expected - nothing done", i + 1); return; }
    { long mb = ds_free_mb(); if (mb >= 0 && mb < 300) { dslog("only %ld MB of memory free", mb); ds_status(&o, "error", "not enough free memory, close some plugins"); return; } }
    /* the track, 16-bit stereo, its own rate */
    unsigned ch = 0, sr = 0; drwav_uint64 n = 0; int16_t *pcm = 0; size_t tl = strlen(track);
    if (tl > 4 && !strcasecmp(track + tl - 4, ".mp3")) { drmp3_config cf; drmp3_uint64 nn = 0; pcm = drmp3_open_file_and_read_pcm_frames_s16(track, &cf, &nn, NULL); ch = cf.channels; sr = cf.sampleRate; n = nn; }
    else pcm = drwav_open_file_and_read_pcm_frames_s16(track, &ch, &sr, &n, NULL);
    if (!pcm || !n || !ch || !sr) { ds_status(&o, "error", "could not read the track"); dslog("could not read %s", track); if (pcm) free(pcm); return; }
    o.total = (long)n; o.sr = (int)sr;
    char cpath[400]; if (!ds_content(cpath, sizeof cpath)) { ds_status(&o, "error", "MPC Stems content missing"); dslog("no AudioHelper-az04.sqsh.signed in a Features folder"); free(pcm); return; }
    int nth = 4, blk = 16384; void *runner = aligned_alloc(64, 0x2000); float *l = malloc(sizeof(float) * blk), *r = malloc(sizeof(float) * blk);
    #define DS_FREE() do { free(runner); free(l); free(r); free(pcm); } while (0)
    if (!runner || !l || !r) { DS_FREE(); ds_status(&o, "error", "not enough free memory, close some plugins"); dslog("no memory for the splitter"); return; }
    memset(runner, 0, 0x2000);
    for (int s = 0; s < 4; s++) { char p[700]; snprintf(p, sizeof p, "%s/%s.wav", dir, DS_FILE[s]); o.f[s] = fopen(p, "w+b"); if (!o.f[s] || !ds_hdr(o.f[s], 0, sr) || fflush(o.f[s])) { int en = errno; dslog("cannot write %s: %s", p, strerror(en)); ds_fail(&o, en == ENOSPC ? "the drive is full" : "could not write the stem files"); DS_FREE(); return; } }
    ds_status(&o, "running", "starting");
    dslog("split %c: %s (%u Hz, %u ch, %.1f s) -> %s", deck, track, sr, ch, (double)n / sr, dir);
    void *A[9]; for (int i = 0; i < 9; i++) A[i] = (void *)ds_at[i];
    /* the app's own mount */
    /* 1.75: 0x277b100 takes a std::string (ProcessImpl turns the found File into one with 0x1079030 at 2468ab4 first) */
    ds_lstr cs; cs.p = cpath; cs.len = strlen(cpath); cs.u.cap = cs.len;
    ds_sp m = ((ds_mount_t)A[DS_MOUNT])(&cs);
    void *mctrl = m.ctrl;
    #define DS_RELEASE() do { if (mctrl) { int *use = (int *)((char *)mctrl + 8); if (__atomic_fetch_sub(use, 1, __ATOMIC_ACQ_REL) == 1) ((ds_rel_t)A[DS_REL])(mctrl); mctrl = 0; } } while (0)
    char exe[600] = ""; if (m.obj) { const ds_lstr *mp = (const ds_lstr *)((char *)m.obj + 0x20); if (mp->p && mp->len > 0 && mp->len < 500) snprintf(exe, sizeof exe, "%.*s/stems-processor", (int)mp->len, mp->p); }
    if (!exe[0] || access(exe, X_OK)) { DS_RELEASE(); ds_fail(&o, "MPC could not open Stems"); dslog("mount failed (content %s, mount object %p, exe '%s')", cpath, m.obj, exe); DS_FREE(); return; }
    /* the MPC's own settings, but on the four fast cores with bigger blocks */
    cpu_set_t old, want; int wide = 0; if (sched_getaffinity(0, sizeof old, &old) == 0) { CPU_ZERO(&want); for (int c = 4; c < 8; c++) CPU_SET(c, &want); wide = sched_setaffinity(0, sizeof want, &want) == 0; }
    pthread_t rt; int ra = !pthread_create(&rt, 0, ds_ahead, exe);
    ds_lstr ep; ep.p = exe; ep.len = strlen(exe); ep.u.cap = ep.len;
    ds_cur = &o; ds_err = -1; ds_out *op = &o;
    ds_stdfn acb = { { op, 0 }, (void *)ds_mgr, (void *)ds_audio }, ecb = { { op, 0 }, (void *)ds_mgr, (void *)ds_errcb };
    int fb = ((ds_flag_t)A[DS_FLAG])() & 1;
    ((ds_run_t)A[DS_RUN])((float)sr, runner, 2, blk, 1, 0, &acb, &ecb, nth, &ep, fb);
    dslog("runner started: %d threads, blocks of %d, %s, feedback %d", nth, blk, wide ? "cores 4-7" : "cores as set", fb);
    int cancelled = 0;
    for (long pos = 0; pos < (long)n;) {
        if (!app_open() || ds_superseded(deck)) { ((ds_one_t)A[DS_KILL])(runner); cancelled = 1; break; }
        int k = (int)((long)n - pos < blk ? (long)n - pos : blk);
        for (int i = 0; i < k; i++) { const int16_t *s = pcm + (size_t)(pos + i) * ch; l[i] = s[0] / 32768.f; r[i] = (ch > 1 ? s[1] : s[0]) / 32768.f; }
        float *cc[2] = { l, r }; ((ds_feed_t)A[DS_FEED])(runner, cc, k);
        if (ds_err >= 0 || o.err) break;
        pos += k;
    }
    ((ds_one_t)A[DS_FIN])(runner);
    if (ra) pthread_join(rt, 0); if (wide) sched_setaffinity(0, sizeof old, &old);
    DS_RELEASE(); ds_cur = 0;
    for (int s = 0; s < 4; s++) { FILE *f = o.f[s]; o.f[s] = 0; if (!ds_hdr(f, o.frames, o.sr) || fflush(f) || fsync(fileno(f))) o.err = 2; if (fclose(f)) o.err = 2; }   /* all four, down to the drive, or it is not done */
    long ms = sf_now_ms() - t0; DS_FREE();
    if (cancelled) { ds_status(&o, "cancelled", "a newer track was loaded"); dslog("split %c cancelled after %ld ms (%ld frames)", deck, ms, o.frames); return; }
    if (ds_err >= 0 || o.err) { snprintf(msg, sizeof msg, "MPC Stems error %d/%d", ds_err, o.err); dslog("split %c: %s", deck, msg); ds_fail(&o, o.err == 2 ? "could not save the stems, is the drive full?" : o.err ? "not enough free memory" : msg); return; }
    if (!ds_status(&o, o.frames >= o.total ? "done" : "short", "")) { ds_fail(&o, "could not save the stems, is the drive full?"); return; } dslog("split %c done: %ld of %ld frames in %ld.%ld s", deck, o.frames, o.total, ms / 1000, ms % 1000 / 100);
}
static int ds_next(char *name, size_t cap) {   /* oldest request file */
    DIR *d = opendir(DS_REQ); if (!d) return 0; struct dirent *e; int got = 0; name[0] = 0;
    while ((e = readdir(d))) { size_t l = strlen(e->d_name); if (l < 7 || strcmp(e->d_name + l - 4, ".req")) continue;
        if (!got || strcmp(e->d_name, name) < 0) { snprintf(name, cap, "%s", e->d_name); got = 1; } }
    closedir(d); return got;
}
static uintptr_t ds_base, ds_lo, ds_hi;
static void *ds_main(void *a) { (void)a; int mv = 0, no = ds_find(ds_base, ds_lo, ds_hi, ds_at, &mv); if (no) { lg("stems: off, this MPC version is not known yet (function %d)", no); return 0; }
    S->split_ok = 1; close(open(DS_REQ "/ready", O_CREAT | O_WRONLY, 0644)); lg("stems: ready%s", mv ? ", another MPC build, functions found by their shape" : ""); if (mv) for (int i = 0; i < 9; i++) lg("stems: %d at %lx, was %x", i + 1, (long)(ds_at[i] - ds_base), ds_sig[i].at);
    for (;;) { usleep(200000); if (!app_open()) continue; char nm[300]; if (!ds_next(nm, sizeof nm)) continue; if (ds_busy()) { usleep(500000); continue; }
        char p[600], track[600] = "", dir[600] = ""; snprintf(p, sizeof p, "%s/%s", DS_REQ, nm); FILE *f = fopen(p, "r"); if (f) { if (fgets(track, sizeof track, f)) track[strcspn(track, "\r\n")] = 0; if (fgets(dir, sizeof dir, f)) dir[strcspn(dir, "\r\n")] = 0; fclose(f); }
        size_t l = strlen(nm); char deck = l > 5 ? nm[l - 5] : 'A'; snprintf(ds_runreq, sizeof ds_runreq, "%s", nm); unlink(p); if (track[0] && dir[0] && !ds_superseded(deck)) ds_split(track, dir, deck, ds_base); }
    return 0; }
static int ds_exe(struct dl_phdr_info *i, size_t z, void *x) { (void)z; (void)x; ds_base = i->dlpi_addr; for (int k = 0; k < i->dlpi_phnum; k++) if (i->dlpi_phdr[k].p_type == PT_LOAD && (i->dlpi_phdr[k].p_flags & PF_X)) { ds_lo = ds_base + i->dlpi_phdr[k].p_vaddr; ds_hi = ds_lo + i->dlpi_phdr[k].p_memsz; } return 1; }   /* the first one is the program itself */
static void split_start(void) {
    char host[64] = ""; gethostname(host, sizeof host - 1); mkdir(DS_REQ, 0755); unlink(DS_REQ "/ready"); { char n[300]; while (ds_next(n, sizeof n)) { char p[400]; snprintf(p, sizeof p, "%s/%s", DS_REQ, n); if (unlink(p)) break; } }
    dl_iterate_phdr(ds_exe, 0); char c[400]; const char *why = 0;
    if (strcmp(host, "mpc-xl")) why = "not an MPC XL";
    if (!why && !ds_content(c, sizeof c)) why = "the MPC's Stems content is not there";
    if (why) { lg("stems: off, %s", why); return; } pthread_t t; if (!pthread_create(&t, 0, ds_main, 0)) pthread_detach(t); }
