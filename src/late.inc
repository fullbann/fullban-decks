/* late.inc - the add-in goes into an MPC app that is already running. Its calls to six functions are looked up in tables (GOT): each entry is
 * pointed at ours, and ours goes on to whatever was there before (the system's, or another add-in's). Nothing on disk changes, a restart undoes it.
 * All or nothing: every entry is found first, and if one is missing nothing is touched. Made by Fullban - built with Claude */
extern int m_ioctl(int, unsigned long, ...) __attribute__((alias("ioctl"), visibility("hidden")));
extern long m_rd(void *, void *, size_t) __attribute__((alias("snd_rawmidi_read"), visibility("hidden"))), m_wr(void *, const void *, size_t) __attribute__((alias("snd_rawmidi_write"), visibility("hidden")));
extern long m_pw(void *, const void *, unsigned long) __attribute__((alias("snd_pcm_writei"), visibility("hidden"))), m_pr(void *, void *, unsigned long) __attribute__((alias("snd_pcm_readi"), visibility("hidden")));
#if defined(__aarch64__)
#define LT_GLOB 1025
#define LT_JUMP 1026
#else
#define LT_GLOB 6
#define LT_JUMP 7
#endif
static const struct { const char *name; void *mine; void **next; int need; } LT[5] = { { "ioctl", (void *)m_ioctl, (void **)&r_ioctl, 1 }, { "snd_rawmidi_read", (void *)m_rd, (void **)&r_rd, 1 }, { "snd_rawmidi_write", (void *)m_wr, (void **)&r_wr, 1 }, { "snd_pcm_writei", (void *)m_pw, (void **)&r_pw, 1 }, { "snd_pcm_readi", (void *)m_pr, (void **)&r_pr, 1 } };
static struct { void **at; int k, done; uintptr_t ro, roe; } lt_s[64]; static int lt_n, lt_full;
static int late_is(void) { return dlsym(RTLD_DEFAULT, "snd_rawmidi_write") != (void *)m_wr; }   /* preloaded = everybody finds ours first */
static int lt_obj(struct dl_phdr_info *i, size_t z, void *x) { (void)z; int *seen = x, first = !(*seen)++; const char *nm = i->dlpi_name ? i->dlpi_name : "", *b = strrchr(nm, '/'); b = b ? b + 1 : nm;
    int drm = !strncmp(b, "libdrm.so", 9); if (!first && !drm) return 0;   /* the program itself (always first), and libdrm for the screen */
    uintptr_t B = i->dlpi_addr, ro = 0, roe = 0, lo = ~0ul, hi = 0; const ElfW(Dyn) *d = 0;
    for (int k = 0; k < i->dlpi_phnum; k++) { const ElfW(Phdr) *h = &i->dlpi_phdr[k]; uintptr_t a = B + h->p_vaddr, e = a + h->p_memsz; if (h->p_type == PT_DYNAMIC) d = (void *)a; else if (h->p_type == PT_GNU_RELRO) { ro = a; roe = e; } else if (h->p_type == PT_LOAD) { if (a < lo) lo = a; if (e > hi) hi = e; } }
    if (!d) return 0; uintptr_t sy = 0, st = 0, rt[2] = { 0, 0 }; size_t rs[2] = { 0, 0 };
    for (; d->d_tag != DT_NULL; d++) switch (d->d_tag) { case DT_SYMTAB: sy = d->d_un.d_ptr; break; case DT_STRTAB: st = d->d_un.d_ptr; break; case DT_JMPREL: rt[0] = d->d_un.d_ptr; break; case DT_PLTRELSZ: rs[0] = d->d_un.d_val; break; case DT_RELA: rt[1] = d->d_un.d_ptr; break; case DT_RELASZ: rs[1] = d->d_un.d_val; break; }
    #define ABS_(v) do { if (v && v < B) v += B; } while (0)
    ABS_(sy); ABS_(st); ABS_(rt[0]); ABS_(rt[1]); if (!sy || !st) return 0;
    for (int t = 0; t < 2; t++) { const ElfW(Rela) *q = (void *)rt[t]; if (!q) continue; for (size_t n = rs[t] / sizeof *q; n--; q++) { unsigned ty = ELF64_R_TYPE(q->r_info); if (ty != LT_GLOB && ty != LT_JUMP) continue; const ElfW(Sym) *y = (const ElfW(Sym) *)sy + ELF64_R_SYM(q->r_info); const char *s = (const char *)st + y->st_name;
        for (int k = 0; k < 5; k++) { if (strcmp(s, LT[k].name) || (!first && k)) continue; void **at = (void **)(B + q->r_offset), *old = *at; if (old == LT[k].mine) continue; if (lt_n == 64) { lt_full = 1; return 1; }
            if ((uintptr_t)old >= lo && (uintptr_t)old < hi) old = dlsym(RTLD_DEFAULT, LT[k].name);   /* never called yet: still points at its own look-up code */
            if (!*LT[k].next) *LT[k].next = old; else if (*LT[k].next != old) { lg("late: %s in %s goes elsewhere, left alone", s, first ? "the MPC" : b); continue; }
            lt_s[lt_n].at = at; lt_s[lt_n].k = k; lt_s[lt_n].ro = ro; lt_s[lt_n++].roe = roe; } } }
    return 0; }
static int late_plan(void) { int seen = 0; dl_iterate_phdr(lt_obj, &seen); if (lt_full) { lg("late: too many places, nothing touched"); return 0; }
    for (int k = 0; k < 5; k++) { int have = 0; for (int i = 0; i < lt_n; i++) have |= lt_s[i].k == k; if (LT[k].need && (!have || !*LT[k].next)) { lg("late: %s not found in the MPC, nothing touched", LT[k].name); return 0; } }
    return 1; }
static int late_in(void) {   /* 1 = every place is ours. One that will not go in: all of them are put back and the MPC is as it was */
    long pg = sysconf(_SC_PAGESIZE); int bad = 0; const char *tb = getenv("FULLBAN_DECKS_TESTBAD"); int tn = tb ? atoi(tb) : -1;
    for (int i = 0; i < lt_n; i++) { uintptr_t a = (uintptr_t)lt_s[i].at, p = a & ~(uintptr_t)(pg - 1); int ro = a >= lt_s[i].ro && a < (lt_s[i].roe & ~(uintptr_t)(pg - 1)); if (i == tn || (ro && mprotect((void *)p, pg, PROT_READ | PROT_WRITE))) { bad++; continue; }
        __atomic_store_n(lt_s[i].at, LT[lt_s[i].k].mine, __ATOMIC_RELEASE); lt_s[i].done = 1; if (ro) mprotect((void *)p, pg, PROT_READ); }
    lg("late: %d places in, %d not", lt_n - bad, bad); if (!bad) return 1;
    for (int i = 0; i < lt_n; i++) if (lt_s[i].done) { uintptr_t a = (uintptr_t)lt_s[i].at, p = a & ~(uintptr_t)(pg - 1); int ro = a >= lt_s[i].ro && a < (lt_s[i].roe & ~(uintptr_t)(pg - 1)); if (ro && mprotect((void *)p, pg, PROT_READ | PROT_WRITE)) continue;
        void *me = LT[lt_s[i].k].mine; __atomic_compare_exchange_n(lt_s[i].at, &me, *LT[lt_s[i].k].next, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); if (ro) mprotect((void *)p, pg, PROT_READ); }
    lg("late: put back as it was"); return 0; }
