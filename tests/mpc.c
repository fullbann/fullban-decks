/* a stand-in for the MPC app: draws, reads the surface, sends lights, plays a quiet tone */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <math.h>
#include <dlfcn.h>
#include <sys/ioctl.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
extern int f_drm(void), f_bo(uint32_t, uint32_t), f_in, f_commits; extern uint32_t f_now; extern FILE *f_out; extern void f_grab(const char *);
long snd_rawmidi_read(void *, void *, size_t), snd_rawmidi_write(void *, const void *, size_t), snd_pcm_writei(void *, const void *, unsigned long), snd_pcm_readi(void *, void *, unsigned long);
static void *mid(void *x) { FILE *g = fopen("/tmp/dsim/mpc-got", "wb"); unsigned char b[64]; for (;;) { long n = snd_rawmidi_read((void *)3, b, 64); if (n <= 0) { usleep(1000); continue; } fwrite(b, 1, n, g); fflush(g); } }
static void *aud(void *x) { static int32_t o[128 * 32], i[128 * 28]; long n = 0; FILE *g = fopen("/tmp/dsim/in.raw", "wb"); for (;;) { snd_pcm_readi((void *)2, i, 128); for (int k = 0; k < 128; k++) fwrite(i + k * 28 + 24, 4, 4, g); for (int k = 0; k < 128; k++, n++) { o[k * 32 + 2] = 12345; o[k * 32] = 1000000; } snd_pcm_writei((void *)1, o, 128); } }
int main(void) { f_in = open("/tmp/dsim/midi", O_RDWR); f_out = fopen("/tmp/dsim/midi.out", "wb"); int fd = f_drm(), a = 100 + f_bo(800, 1280); pthread_t t; pthread_create(&t, 0, mid, 0); pthread_create(&t, 0, aud, 0);
  unsigned char ka[] = { 0xF0, 0x47, 0, 0x5A, 0x52, 0, 4, 1, 2, 3, 4, 0xF7 }; snd_rawmidi_write((void *)10, ka, 12); unsigned char c[12] = { 0xF0, 0x47, 0x7F, 0x5A, 0x65, 0, 4, 5, 9, 8, 7, 0xF7 }; snd_rawmidi_write((void *)10, c, 12); unsigned char l[6] = { 0xB0, 0x53, 1, 0xB1, 0x18, 3 }; snd_rawmidi_write((void *)11, l, 6);
  for (int k = 0;; k++) { if (k == 15 && getenv("LATE")) { for (int z = 0; z < 2; z++) { void *q = dlopen(getenv("LATE"), RTLD_NOW | RTLD_LOCAL); printf("late load %s\n", q ? "ok" : dlerror()); } fflush(stdout); } if (k % 12 == 0) { unsigned char w[3] = { 0xB0, 0x35, 7 + k / 12 % 2 }; snd_rawmidi_write((void *)11, w, 3); }
    uint32_t o = 34, n = 1, p = 8; uint64_t v = a; struct drm_mode_atomic r = { .count_objs = 1, .objs_ptr = (uintptr_t)&o, .count_props_ptr = (uintptr_t)&n, .props_ptr = (uintptr_t)&p, .prop_values_ptr = (uintptr_t)&v }; if (k < 200 || k % 3) ioctl(fd, DRM_IOCTL_MODE_ATOMIC, &r); if (v != (uint64_t)a) { puts("VALUE CHANGED"); exit(3); }
    if (k % 20 == 0) { unsigned char q[12] = { 0xF0, 0x47, 0x7F, 0x5A, 0x65, 0, 4, 6, (unsigned char)(k / 20 % 100), 8, 7, 0xF7 }; snd_rawmidi_write((void *)10, q, 12); unsigned char z[15] = { 0xF0, 0x47, 0x7F, 0x5A, 0x0A, 0, 7, 3, 0, 3, 0, 127, 0, 0, 0xF7 }; snd_rawmidi_write((void *)10, z, 15); }
    if (!access("/tmp/dsim/grab", F_OK)) { unlink("/tmp/dsim/grab"); f_grab("/tmp/dsim/screen.ppm"); } FILE *s = fopen("/tmp/dsim/now", "w"); fprintf(s, "%u %d\n", f_now, a); fclose(s); usleep(20000); } }
