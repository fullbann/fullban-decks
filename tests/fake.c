/* a stand-in for what is under the MPC: ALSA, raw MIDI and the DRM screen. Preloaded after the add-in in tests */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
static size_t end, off[16]; uint32_t f_now; int f_commits; static struct { int fd; uint32_t w, h, p; } bo[16]; static int nbo = 1; static int dfd = -1;
int f_drm(void) { if (dfd < 0) dfd = syscall(SYS_memfd_create, "drm", 0); return dfd; }
int f_bo(uint32_t w, uint32_t h) { int i = nbo++; bo[i].w = w; bo[i].h = h; bo[i].p = w * 4 + 64; return i; }
int ioctl(int fd, unsigned long q, ...) { va_list v; va_start(v, q); void *a = va_arg(v, void *); va_end(v); if (fd != dfd) return syscall(SYS_ioctl, fd, q, a);

  if (q == DRM_IOCTL_MODE_GETPLANERESOURCES) { struct drm_mode_get_plane_res *r = a; if (r->plane_id_ptr) { uint32_t *p = (void *)r->plane_id_ptr; p[0] = 31; p[1] = 34; } r->count_planes = 2; return 0; }
  if (q == DRM_IOCTL_MODE_OBJ_GETPROPERTIES) { struct drm_mode_obj_get_properties *r = a; if (r->props_ptr) { uint32_t *p = (void *)r->props_ptr; uint64_t *w = (void *)r->prop_values_ptr; p[0] = 7; p[1] = 8; p[2] = 9; w[0] = r->obj_id == 34; w[1] = f_now; w[2] = 0; } r->count_props = 3; return 0; }
  if (q == DRM_IOCTL_MODE_GETPROPERTY) { struct drm_mode_get_property *g = a; strcpy(g->name, g->prop_id == 7 ? "type" : g->prop_id == 8 ? "FB_ID" : "FB_DAMAGE_CLIPS"); return 0; }
  if (q == DRM_IOCTL_MODE_GETFB) { struct drm_mode_fb_cmd *g = a; g->width = bo[g->fb_id - 100].w; g->height = bo[g->fb_id - 100].h; g->bpp = 32; return 0; }
  if (q == DRM_IOCTL_MODE_CREATE_DUMB) { struct drm_mode_create_dumb *c = a; int i = f_bo(c->width, c->height); c->handle = i; c->pitch = bo[i].p; c->size = (size_t)c->pitch * c->height; off[i] = end; end += (c->size + 4095) & ~4095ul; return ftruncate(dfd, end); }
  if (q == DRM_IOCTL_MODE_ADDFB2) { struct drm_mode_fb_cmd2 *c = a; c->fb_id = 100 + c->handles[0]; return 0; }
  if (q == DRM_IOCTL_MODE_MAP_DUMB) { struct drm_mode_map_dumb *m = a; m->offset = off[m->handle]; return 0; }
  if (q == DRM_IOCTL_MODE_ATOMIC) { struct drm_mode_atomic *x = a; uint32_t *o = (void *)x->objs_ptr, *c = (void *)x->count_props_ptr, *p = (void *)x->props_ptr; uint64_t *w = (void *)x->prop_values_ptr; int at = 0; for (unsigned i = 0; i < x->count_objs; i++) { for (unsigned k = 0; k < c[i]; k++) if (o[i] == 34 && p[at + k] == 8) f_now = w[at + k]; at += c[i]; } f_commits++; usleep(8000); return 0; }
  errno = EINVAL; return -1; }
void f_grab(const char *file) { int i = f_now - 100; if (i < 2 || i > 15) return; uint8_t *m = mmap(0, (size_t)bo[i].p * bo[i].h, PROT_READ, MAP_SHARED, dfd, off[i]); FILE *f = fopen(file, "wb"); fprintf(f, "P6\n1280 800\n255\n"); for (int y = 0; y < 800; y++) for (int x = 0; x < 1280; x++) { uint32_t c = *(uint32_t *)(m + (size_t)x * bo[i].p + (799 - y) * 4); fputc(c >> 16 & 255, f); fputc(c >> 8 & 255, f); fputc(c & 255, f); } fclose(f); munmap(m, (size_t)bo[i].p * bo[i].h); }
int f_in = -1; FILE *f_out;
long snd_rawmidi_read(void *h, void *b, size_t n) { (void)h; return read(f_in, b, n); }
long snd_rawmidi_write(void *h, const void *b, size_t n) { uint32_t w[2] = { (uint32_t)(uintptr_t)h, n }; if (f_out) { flockfile(f_out); fwrite(w, 4, 2, f_out); fwrite(b, 1, n, f_out); fflush(f_out); funlockfile(f_out); } return n; }
size_t snd_pcm_hw_params_sizeof(void) { return 64; } int snd_pcm_hw_params_current(void *h, void *p) { *(void **)p = h; return 0; } int snd_pcm_hw_params_get_format(const void *p, int *f) { *f = 10; return 0; }
int snd_pcm_hw_params_get_channels(const void *p, unsigned *c) { *c = *(void **)p == (void *)1 ? 32 : 28; return 0; } int snd_pcm_hw_params_get_rate(const void *p, unsigned *r, int *d) { *r = 44100; *d = 0; return 0; }
static FILE *w1, *w2; long snd_pcm_writei(void *h, const void *b, unsigned long n) { static struct timespec t; if (!t.tv_sec) clock_gettime(CLOCK_MONOTONIC, &t); if (!w1) w1 = fopen("/tmp/dsim/out.raw", "wb"); for (unsigned long i = 0; i < n; i++) fwrite((int32_t *)b + i * 32, 4, 3, w1); t.tv_nsec += n * 1000000000ll / 44100; while (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; } clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, 0); return n; }
long snd_pcm_readi(void *h, void *b, unsigned long n) { memset(b, 0, n * 28 * 4); return n; }
