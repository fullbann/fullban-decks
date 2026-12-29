/* music.inc - pick a music folder (SOUNDS) and search for a song, on the screen or from the buttons. Made by Fullban - built with Claude */
static void ge_open(int d); static void ge_close(void); static void wheel_wave(int d, int n);
static int kbd, fbr, fcur, ftop, nfe, faud; static char sq[40], fpath[600]; static char (*fe)[256]; static entry *cl[2]; static int cn[2], rescan = 1;
static volatile unsigned uqw, uqr; static int uq[32]; enum { U_FOLDER = 1, U_BROWSE, U_UP, U_DOWN, U_LEFT, U_RIGHT, U_SEL, U_SAVE, U_REC, U_GRID, U_WHEEL = 200 };
static void ui_ask(int c) { if (uqw - uqr < 32) { uq[uqw % 32] = c; __atomic_store_n(&uqw, uqw + 1, __ATOMIC_RELEASE); } }   /* buttons come on their own thread: the main loop does the work */
static int cmp_s(const void *a, const void *b) { return strcasecmp(a, b); }
static void fold_scan(void) { nfe = faud = fcur = ftop = 0; if (!fe) fe = malloc(1000 * 256); DIR *d = opendir(fpath[0] ? fpath : "/media"); struct dirent *e;
    while (d && (e = readdir(d)) && nfe < 998) { const char *n = e->d_name; size_t l = strlen(n); if (n[0] == '.' || n[0] == '$' || !strcmp(n, "System Volume Information")) continue; int dir = e->d_type == DT_DIR; if (e->d_type == DT_UNKNOWN) { char p[900]; struct stat sb; snprintf(p, sizeof p, "%s/%s", fpath[0] ? fpath : "/media", n); dir = !stat(p, &sb) && S_ISDIR(sb.st_mode); }
        if (dir) snprintf(fe[nfe++], 256, "%s", n); else if (l > 4 && (!strcasecmp(n + l - 4, ".wav") || !strcasecmp(n + l - 4, ".mp3"))) faud++; }
    if (d) closedir(d); if (nfe) qsort(fe, nfe, 256, cmp_s); if (!fpath[0] && !access("/nvme", F_OK)) snprintf(fe[nfe++], 256, "Internal drive"); }
static void fold_show(void) { snprintf(fpath, sizeof fpath, "%s", smpdir); struct stat sb; if (stat(fpath, &sb)) fpath[0] = 0; kbd = 0; fx_pop = -1; fbr = 1; fold_scan(); }
static void fold_in(int i) { if (i < 0 || i >= nfe) return; char p[900]; if (!fpath[0]) { if (!strcmp(fe[i], "Internal drive")) snprintf(p, sizeof p, "/nvme"); else snprintf(p, sizeof p, "/media/%s", fe[i]); } else snprintf(p, sizeof p, "%s/%s", fpath, fe[i]); snprintf(fpath, sizeof fpath, "%s", p); fold_scan(); }
static void fold_up(void) { if (!fpath[0]) return; char was[256]; char *s = strrchr(fpath, '/'); snprintf(was, sizeof was, "%s", s ? s + 1 : ""); if (!strcmp(fpath, "/nvme")) { fpath[0] = 0; snprintf(was, sizeof was, "Internal drive"); } else if (s) { *s = 0; if (!strcmp(fpath, "/media") || !fpath[0]) fpath[0] = 0; } fold_scan(); for (int i = 0; i < nfe; i++) if (!strcmp(fe[i], was)) fcur = i; ftop = fcur > 3 ? fcur - 3 : 0; }
static void fold_use(void) { if (!fpath[0]) { say("Open a drive first, then pick a folder"); return; } snprintf(smpdir, sizeof smpdir, "%s", fpath); FILE *f = fopen(cfgp("decks-folders.cfg"), "w"); if (f) { fprintf(f, "samples=%s\n", smpdir); fclose(f); }
    fbr = 0; rescan = 1; ptab = 1; sq[0] = 0; pop_open(pop >= 0 ? pop : sel_deck); say("Music folder saved: %d songs", cn[1]); }
#define FROWS 9
static void fold_keep(void) { if (fcur < 0) fcur = 0; if (fcur >= nfe) fcur = nfe ? nfe - 1 : 0; if (fcur < ftop) ftop = fcur; if (fcur >= ftop + FROWS) ftop = fcur - FROWS + 1; if (ftop > nfe - FROWS) ftop = nfe - FROWS; if (ftop < 0) ftop = 0; }
static void btn(int x, int y, int w, int h, const char *t, int hot) { rect(x, y, w, h, hot ? 0xFF1F5FB0u : 0xFF24262Bu); rect(x, y, w, 1, 0xFF3A3D43u); text(x + w / 2, y + h / 2 + 6, t, 16, hot, 0xFFE8EDF4u, 1, w - 8); }
static void fold_draw(void) { for (int i = 0; i < W * H; i++) px[i] = 0xFF000000u | ((px[i] >> 2) & 0x3F3F3Fu); rect(60, 40, 1160, 730, 0xFF4AA8FFu); rect(62, 42, 1156, 726, 0xFF111215u);
    text(84, 80, "Pick your music folder", 22, 1, 0xFFE8EDF4u, 0, 0); text(84, 112, !fpath[0] ? "Drives" : !strncmp(fpath, "/media/", 7) ? fpath + 7 : !strncmp(fpath, "/nvme", 5) && fpath[5] ? fpath + 6 : "Internal drive", 15, 0, 0xFF4AA8FFu, 0, 700); btn(1086, 54, 116, 44, "Close", 0);
    fold_keep(); for (int r = 0; r < FROWS; r++) { int i = ftop + r, y = 128 + r * 60; if (i >= nfe) break; rect(76, y, 1112, 56, i == fcur ? 0xFF173158u : r & 1 ? 0xFF1A1B1Eu : 0xFF15161Au); rect(96, y + 19, 12, 4, 0xFF4AA8FFu); rect(96, y + 22, 26, 17, 0xFF4AA8FFu); text(140, y + 35, fe[i], 18, 0, 0xFFD7DDE6u, 0, 980); text(1168, y + 35, ">", 18, 1, 0xFF6A7280u, 2, 0); }
    if (!nfe) text(96, 170, "No folders in here", 16, 0, 0xFF8B97A8u, 0, 0); if (nfe > FROWS) { int bh = 536 * FROWS / nfe; if (bh < 24) bh = 24; rect(1196, 128 + (536 - bh) * ftop / (nfe - FROWS), 4, bh, 0xFF4AA8FFu); }
    btn(76, 692, 150, 58, "Up a folder", 0); btn(236, 692, 120, 58, "Drives", 0); btn(868, 692, 320, 58, "USE THIS FOLDER", 1); char b[120]; if (fpath[0]) { snprintf(b, sizeof b, "%d songs and %d folders in here", faud, nfe); text(376, 718, b, 15, 0, 0xFFD7DDE6u, 0, 0); } text(376, 742, "Arrows or wheel move, SELECT opens, SAVE uses it", 13, 0, 0xFF8B97A8u, 0, 0); }
static void fold_touch(int x, int y) { if (in(x, y, 1086, 50, 126, 52)) { fbr = 0; return; } if (in(x, y, 76, 688, 150, 66)) { fold_up(); return; } if (in(x, y, 236, 688, 120, 66)) { fpath[0] = 0; fold_scan(); return; } if (in(x, y, 868, 688, 320, 66)) { fold_use(); return; } }
/* ---- search: keys above the list, the list below shows what matches in both folders */
static const char *KR[4] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
static int key_x(int r) { return r == 2 ? 190 : r == 3 ? 240 : 140; }
static void kbd_draw(void) { rect(120, 60, 1040, 374, 0xFF4AA8FFu); rect(122, 62, 1036, 370, 0xFF111215u); rect(140, 74, 850, 46, 0xFF1A1B1Eu); char b[60]; snprintf(b, sizeof b, "%s%s", sq, now_ms() / 500 & 1 ? "|" : ""); text(156, 105, sq[0] ? b : "Type part of the song or artist", 20, 0, sq[0] ? 0xFFFFFFFFu : 0xFF6A7280u, 0, 0); btn(1004, 74, 136, 46, "Done", 1);
    for (int r = 0; r < 4; r++) for (int k = 0; KR[r][k]; k++) { char t[2] = { KR[r][k], 0 }; btn(key_x(r) + k * 100, 130 + r * 60, 94, 54, t, 0); } btn(940, 310, 200, 54, "Delete", 0); btn(340, 370, 500, 54, "Space", 0); btn(940, 370, 200, 54, "Clear", 0); }
static void sq_set(void) { scan_tab(); tcur = ptop = 0; }
static int kbd_touch(int x, int y) { if (!in(x, y, 120, 60, 1040, 374)) return 0; size_t l = strlen(sq); if (in(x, y, 1004, 70, 140, 54)) { kbd = 0; return 1; }
    if (in(x, y, 940, 308, 204, 58)) { if (l) { sq[l - 1] = 0; sq_set(); } return 1; } if (in(x, y, 940, 368, 204, 60)) { sq[0] = 0; sq_set(); return 1; } if (in(x, y, 340, 368, 500, 60)) { if (l && l < 38 && sq[l - 1] != ' ') { strcat(sq, " "); sq_set(); } return 1; }
    for (int r = 0; r < 4; r++) for (int k = 0; KR[r][k]; k++) if (in(x, y, key_x(r) + k * 100 - 3, 127 + r * 60, 100, 60)) { if (l < 38) { sq[l] = KR[r][k]; sq[l + 1] = 0; sq_set(); } return 1; } return 1; }
static int sq_hit(const char *n) { char q[40]; snprintf(q, sizeof q, "%s", sq); for (char *w = strtok(q, " "); w; w = strtok(NULL, " ")) if (!strcasestr(n, w)) return 0; return 1; }
static volatile int tap_held; static void tap_turn(int d, int s);
static void ui_do(int c) {   /* main loop */
    if (c >= U_WHEEL - 70) { int s = c - U_WHEEL; if (tap_held && ge < 0) { tap_turn(sel_deck, s); return; } if (fbr) { fcur += s; fold_keep(); } else if (pop >= 0) { tcur += s; if (tcur >= ntl) tcur = ntl - 1; if (tcur < 0) tcur = 0; } else if (ge < 0) wheel_wave(sel_deck, s); return; }
    if (c == U_GRID) { if (ge >= 0) ge_close(); else { fbr = 0; pop_close(); ge_open(sel_deck); } return; }
    if (c == U_REC) { rec_toggle(); return; } if (c == U_FOLDER) { if (ge >= 0) return; if (fbr) fbr = 0; else fold_show(); return; }
    if (c == U_BROWSE) { if (ge >= 0) return; if (fbr) fbr = 0; else if (pop >= 0) { pop_close(); return; } pop_open(sel_deck); return; }
    if (!fbr) { if (c == U_SAVE) cues_save(); return; }
    if (c == U_UP) fcur--; if (c == U_DOWN) fcur++; fold_keep(); if (c == U_LEFT) fold_up(); if (c == U_RIGHT || c == U_SEL) fold_in(fcur); if (c == U_SAVE) fold_use(); }
