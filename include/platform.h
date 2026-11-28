#ifndef N64EMU_PLATFORM_H
#define N64EMU_PLATFORM_H

#include "types.h"
#include "memory.h"
#include "rcp.h"

/* N64 framebuffer formats */
#define VI_STATUS VI_CTRL  /* alias — VI_CTRL in rcp.h */
#define VI_FORMAT_BLANK  0
#define VI_FORMAT_16BIT  2  /* RGBA 5551 */
#define VI_FORMAT_32BIT  3  /* RGBA 8888 */

/* N64 controller button bits */
#define N64_BTN_A       0x8000
#define N64_BTN_B       0x4000
#define N64_BTN_Z       0x2000
#define N64_BTN_START   0x1000
#define N64_BTN_DUP     0x0800
#define N64_BTN_DDOWN   0x0400
#define N64_BTN_DLEFT   0x0200
#define N64_BTN_DRIGHT  0x0100
#define N64_BTN_L       0x0020
#define N64_BTN_R       0x0010
#define N64_BTN_CUP     0x0008
#define N64_BTN_CDOWN   0x0004
#define N64_BTN_CLEFT   0x0002
#define N64_BTN_CRIGHT  0x0001

typedef struct {
    u16 buttons;
    s8  stick_x;
    s8  stick_y;
} n64_input_t;

typedef struct {
    /* Video */
    u32 *framebuffer;    /* RGBA8888 output buffer (640x480) */
    int  screen_width;
    int  screen_height;

    /* Audio */
    s16 *audio_buffer;
    u32  audio_buffer_size;
    u32  audio_write_pos;

    /* Input */
    n64_input_t controllers[4];

    /* Platform-specific handle */
    void *platform_data;
} platform_t;

bool platform_init(platform_t *plat);
void platform_shutdown(platform_t *plat);

void platform_render_frame(platform_t *plat, bus_t *bus, rcp_t *rcp);
void platform_audio_push(platform_t *plat, bus_t *bus, rcp_t *rcp);
void platform_poll_input(platform_t *plat);
bool platform_should_quit(platform_t *plat);
void platform_frame_sync(platform_t *plat);

#endif
