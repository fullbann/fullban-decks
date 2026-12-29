#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
static long n; static __attribute__((destructor)) void e(void) {}
long snd_rawmidi_write(void *h, const void *b, unsigned long l) { static long (*r)(void *, const void *, unsigned long); if (!r) r = dlsym(RTLD_NEXT, "snd_rawmidi_write"); if (++n % 100 == 0) { FILE *f = fopen("/tmp/dsim/other", "w"); fprintf(f, "%ld", n); fclose(f); } return r(h, b, l); }
