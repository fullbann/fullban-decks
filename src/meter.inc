
static float mt_pk[6], mt_db[6] = { -99, -99, -99, -99, -99, -99 }; static int mt_mode;   /* main L R, deck A L R, deck B L R; mt_pk = highest since last looked, under mu */
static void mt_next(void) { mt_mode = (mt_mode + 1) % 3; say(mt_mode == 2 ? "Level lights off" : mt_mode ? "Level lights: deck A and deck B" : "Level lights: left and right"); }
static void mt_vu(volatile uint8_t *o, float v) { static const float T[8] = { -50, -30, -20, -12, -6, -3, -1, -0.1f }; int b = 0; for (int i = 0; i < 8; i++) if (v > T[i]) b |= 1 << i; o[0] = b & 15; o[1] = b >> 4; }   /* Akai's own steps */
static volatile uint8_t *mt_out(int k);
static void mt_tick(void) { static long long t0; long long t = now_ms(); if (t - t0 < 40) return; float dt = t - t0 > 500 ? 0.5f : (t - t0) / 1000.0f; t0 = t; float p[6]; pthread_mutex_lock(&mu); memcpy(p, mt_pk, sizeof p); memset(mt_pk, 0, sizeof mt_pk); pthread_mutex_unlock(&mu);
    for (int s = 0; s < 6; s++) { float q = p[s] > 1e-5f ? 20 * log10f(p[s]) : -99; mt_db[s] -= 45 * dt; if (q > mt_db[s]) mt_db[s] = q; if (mt_db[s] < -99) mt_db[s] = -99; volatile uint8_t *o = mt_out(s); if (o) mt_vu(o, mt_db[s]); } }
static int mt_light(int b, unsigned char *c) {   /* strip button b (4-11): both sides climb to the middle. Off / half / full only = little to send */
    static const float ON[4] = { -22, -12.5, -7, -1.5 }; static const unsigned char COL[4][3] = { {0,40,127}, {0,127,127}, {127,127,127}, {127,0,0} }; if (mt_mode == 2 || b < 4 || b > 11) return 0;
    int s = b > 7, k = s ? 11 - b : b - 4; float v = mt_mode ? fmaxf(mt_db[2 + s * 2], mt_db[3 + s * 2]) : mt_db[s]; int lv = v >= ON[k] ? 2 : v >= ON[k] - 4 ? 1 : 0; for (int ch = 0; ch < 3; ch++) c[ch] = lv == 2 ? COL[k][ch] : lv ? COL[k][ch] / 2 : COL[k][ch] / 10; return 1; }
