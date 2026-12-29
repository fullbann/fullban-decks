/* shm.h - what Fullban Decks (the app) and its add-in inside the MPC share. Made by Fullban - built with Claude */
#include <stdint.h>
#define FD_SHM "/dev/shm/fullban-decks-1"
#define FD_RUN "/run/fullban-decks"
#define FD_MAGIC 0x31444246u
#define FD_RING 16384   /* sound frames, 4 floats each: main L R, FX send L R */
#define FD_MIDI 1024
typedef struct {
    volatile uint32_t magic, mpc_pid; volatile int32_t have_screen, have_surface, have_out, have_in, split_ok;   /* add-in -> app */
    volatile int64_t beat; volatile int32_t open;             /* app -> add-in: ms, CLOCK_MONOTONIC */
    volatile uint32_t pic;                                    /* +1 for every new picture */
    volatile uint32_t aw, ar_out, ar_in; volatile int32_t dst; volatile uint32_t late;   /* dst 0 = MPC outputs 1/2, 1 = MPC inputs USB 21/22 */
    volatile uint32_t mw, mr; uint8_t midi[FD_MIDI][4];
    volatile uint32_t lseq; uint8_t pad[48], strip[48], btn[128], oled[16][512];
    float snd[FD_RING * 4];
    volatile uint8_t vu[16];                                  /* the XL's own level meters, CC 0x53-0x62 on channel 2 ([0-15]); in the gap before px, so 1.0 test 2 and 3 fit together */
    volatile uint8_t vum[4];                                  /* its MAIN meter, CC 0x63-0x66 */
    volatile uint8_t padt[48];                                /* colour of each pad's top two lights (pad[] = the bottom two). Same gap: test 6 on, test 5 leaves it alone */
    uint32_t px[1280 * 800] __attribute__((aligned(4096)));
} fd_shm;
