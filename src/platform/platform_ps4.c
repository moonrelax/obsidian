#include "platform.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if PLATFORM_PS4

#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>

#define DISPLAY_WIDTH  1920
#define DISPLAY_HEIGHT 1080

typedef struct {
    int video_handle;
    int audio_handle;
    int pad_handle;
    void *video_mem;
    int flip_id;
    bool running;
} ps4_data_t;

bool platform_init(platform_t *plat) {
    memset(plat, 0, sizeof(*plat));
    plat->screen_width = DISPLAY_WIDTH;
    plat->screen_height = DISPLAY_HEIGHT;

    ps4_data_t *ps4 = (ps4_data_t *)calloc(1, sizeof(ps4_data_t));
    if (!ps4) return false;
    plat->platform_data = ps4;

    /* Initialize video */
    ps4->video_handle = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (ps4->video_handle < 0) {
        fprintf(stderr, "[PS4] sceVideoOutOpen failed: 0x%08X\n", ps4->video_handle);
        free(ps4);
        return false;
    }

    /* Allocate video memory (double buffered) */
    size_t fb_size = DISPLAY_WIDTH * DISPLAY_HEIGHT * 4 * 2;
    off_t dmem_off;
    sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(),
                                  fb_size, 0x200000, 3, &dmem_off);
    sceKernelMapDirectMemory(&ps4->video_mem, fb_size, 0x33, 0, dmem_off, 0x200000);

    /* Register buffers */
    OrbisVideoOutBufferAttribute attr;
    memset(&attr, 0, sizeof(attr));
    attr.format = ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB;
    attr.tiling_mode = ORBIS_VIDEO_OUT_TILING_MODE_LINEAR;
    attr.aspect_ratio = ORBIS_VIDEO_OUT_ASPECT_RATIO_16_9;
    attr.width = DISPLAY_WIDTH;
    attr.height = DISPLAY_HEIGHT;
    attr.pitchInPixel = DISPLAY_WIDTH;

    void *buffers[2];
    buffers[0] = ps4->video_mem;
    buffers[1] = (u8 *)ps4->video_mem + DISPLAY_WIDTH * DISPLAY_HEIGHT * 4;
    sceVideoOutRegisterBuffers(ps4->video_handle, 0, buffers, 2, &attr);

    plat->framebuffer = (u32 *)calloc(640 * 480, sizeof(u32));

    /* Initialize audio (48 kHz stereo) */
    ps4->audio_handle = sceAudioOutOpen(ORBIS_AUDIO_OUT_MAIN, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN,
                                        0, 256, 48000, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    plat->audio_buffer_size = 48000 * 2;
    plat->audio_buffer = (s16 *)calloc(plat->audio_buffer_size, sizeof(s16));

    /* Initialize controller */
    scePadInit();
    ps4->pad_handle = scePadOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_PAD_PORT_TYPE_STANDARD, 0, NULL);

    ps4->running = true;
    ps4->flip_id = 0;

    fprintf(stderr, "[PS4] Platform initialized\n");
    return true;
}

void platform_shutdown(platform_t *plat) {
    ps4_data_t *ps4 = (ps4_data_t *)plat->platform_data;
    if (!ps4) return;

    if (ps4->pad_handle >= 0) scePadClose(ps4->pad_handle);
    if (ps4->audio_handle >= 0) sceAudioOutClose(ps4->audio_handle);
    if (ps4->video_handle >= 0) sceVideoOutClose(ps4->video_handle);

    free(plat->framebuffer);
    free(plat->audio_buffer);
    free(ps4);
    plat->platform_data = NULL;
}

static void scale_framebuffer(u32 *dst, int dw, int dh, const u32 *src, int sw, int sh) {
    for (int y = 0; y < dh; y++) {
        int sy = y * sh / dh;
        for (int x = 0; x < dw; x++) {
            int sx = x * sw / dw;
            dst[y * dw + x] = src[sy * sw + sx];
        }
    }
}

static u32 rgba5551_to_rgba8888(u16 pixel) {
    u32 r = ((pixel >> 11) & 0x1F) << 3;
    u32 g = ((pixel >> 6)  & 0x1F) << 3;
    u32 b = ((pixel >> 1)  & 0x1F) << 3;
    u32 a = (pixel & 1) ? 0xFF : 0x00;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

void platform_render_frame(platform_t *plat, bus_t *bus, rcp_t *rcp) {
    ps4_data_t *ps4 = (ps4_data_t *)plat->platform_data;

    u32 vi_origin = bus->vi_regs[VI_ORIGIN] & 0x00FFFFFF;
    u32 vi_width  = bus->vi_regs[VI_WIDTH];
    u32 vi_format = bus->vi_regs[VI_STATUS] & 0x3;

    if (vi_format == VI_FORMAT_BLANK || vi_width == 0 || vi_origin == 0) return;

    /* Determine framebuffer dimensions */
    u32 h_start = (bus->vi_regs[VI_H_START] >> 16) & 0x3FF;
    u32 h_end   = bus->vi_regs[VI_H_START] & 0x3FF;
    u32 v_start = (bus->vi_regs[VI_V_START] >> 16) & 0x3FF;
    u32 v_end   = bus->vi_regs[VI_V_START] & 0x3FF;
    int fb_width = vi_width;
    int fb_height = (v_end - v_start) / 2;
    if (fb_height <= 0) fb_height = 240;
    if (fb_width <= 0 || fb_width > 640) fb_width = 320;

    /* Convert N64 framebuffer to RGBA8888 */
    u32 *intermediate = plat->framebuffer;

    if (vi_format == VI_FORMAT_16BIT) {
        for (int y = 0; y < fb_height && y < 480; y++) {
            for (int x = 0; x < fb_width && x < 640; x++) {
                u32 addr = vi_origin + (y * fb_width + x) * 2;
                if (addr + 1 < bus->rdram_size) {
                    u16 pixel = ((u16)bus->rdram[addr] << 8) | bus->rdram[addr + 1];
                    intermediate[y * 640 + x] = rgba5551_to_rgba8888(pixel);
                }
            }
        }
    } else if (vi_format == VI_FORMAT_32BIT) {
        for (int y = 0; y < fb_height && y < 480; y++) {
            for (int x = 0; x < fb_width && x < 640; x++) {
                u32 addr = vi_origin + (y * fb_width + x) * 4;
                if (addr + 3 < bus->rdram_size) {
                    intermediate[y * 640 + x] =
                        ((u32)bus->rdram[addr] << 16) | ((u32)bus->rdram[addr+1] << 8) |
                        bus->rdram[addr+2] | ((u32)bus->rdram[addr+3] << 24);
                }
            }
        }
    }

    /* Scale to display and flip */
    u32 *display_buf = (u32 *)ps4->video_mem +
                       (ps4->flip_id * DISPLAY_WIDTH * DISPLAY_HEIGHT);
    scale_framebuffer(display_buf, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                      intermediate, fb_width, fb_height);

    sceVideoOutSubmitFlip(ps4->video_handle, ps4->flip_id, ORBIS_VIDEO_OUT_FLIP_VSYNC, 0);
    ps4->flip_id ^= 1;
}

void platform_audio_push(platform_t *plat, bus_t *bus, rcp_t *rcp) {
    ps4_data_t *ps4 = (ps4_data_t *)plat->platform_data;

    if (rcp->ai_dma_count == 0 || !bus->ai_regs[AI_CONTROL]) return;

    u32 addr = rcp->ai_dma_addr[0] & 0x00FFFFFF;
    u32 len  = rcp->ai_dma_len[0];

    if (len > 0 && addr + len <= bus->rdram_size && ps4->audio_handle >= 0) {
        sceAudioOutOutput(ps4->audio_handle, bus->rdram + addr);
    }

    /* Advance DMA queue */
    if (rcp->ai_dma_count > 0) {
        rcp->ai_dma_addr[0] = rcp->ai_dma_addr[1];
        rcp->ai_dma_len[0]  = rcp->ai_dma_len[1];
        rcp->ai_dma_count--;
        rcp_raise_interrupt(rcp, MI_INTR_AI);
    }
}

void platform_poll_input(platform_t *plat) {
    ps4_data_t *ps4 = (ps4_data_t *)plat->platform_data;
    OrbisPadData pad_data;

    if (scePadReadState(ps4->pad_handle, &pad_data) != 0) return;

    n64_input_t *ctrl = &plat->controllers[0];
    ctrl->buttons = 0;

    u32 btn = pad_data.buttons;
    /* DS4 → N64 mapping */
    if (btn & ORBIS_PAD_BUTTON_CROSS)    ctrl->buttons |= N64_BTN_A;
    if (btn & ORBIS_PAD_BUTTON_CIRCLE)   ctrl->buttons |= N64_BTN_B;
    if (btn & ORBIS_PAD_BUTTON_L2)       ctrl->buttons |= N64_BTN_Z;
    if (btn & ORBIS_PAD_BUTTON_OPTIONS)  ctrl->buttons |= N64_BTN_START;
    if (btn & ORBIS_PAD_BUTTON_UP)       ctrl->buttons |= N64_BTN_DUP;
    if (btn & ORBIS_PAD_BUTTON_DOWN)     ctrl->buttons |= N64_BTN_DDOWN;
    if (btn & ORBIS_PAD_BUTTON_LEFT)     ctrl->buttons |= N64_BTN_DLEFT;
    if (btn & ORBIS_PAD_BUTTON_RIGHT)    ctrl->buttons |= N64_BTN_DRIGHT;
    if (btn & ORBIS_PAD_BUTTON_L1)       ctrl->buttons |= N64_BTN_L;
    if (btn & ORBIS_PAD_BUTTON_R1)       ctrl->buttons |= N64_BTN_R;
    if (btn & ORBIS_PAD_BUTTON_TRIANGLE) ctrl->buttons |= N64_BTN_CUP;
    if (btn & ORBIS_PAD_BUTTON_SQUARE)   ctrl->buttons |= N64_BTN_CLEFT;
    if (btn & ORBIS_PAD_BUTTON_R2)       ctrl->buttons |= N64_BTN_CDOWN;
    if (btn & ORBIS_PAD_BUTTON_TOUCHPAD) ctrl->buttons |= N64_BTN_CRIGHT;

    /* Left stick → N64 analog (DS4: 0-255, center 128; N64: -128..127) */
    ctrl->stick_x = (s8)(pad_data.leftStick.x - 128);
    ctrl->stick_y = (s8)(-(pad_data.leftStick.y - 128));

    /* Check for quit (L1+R1+OPTIONS) */
    if ((btn & ORBIS_PAD_BUTTON_L1) && (btn & ORBIS_PAD_BUTTON_R1) &&
        (btn & ORBIS_PAD_BUTTON_OPTIONS)) {
        ps4->running = false;
    }
}

bool platform_should_quit(platform_t *plat) {
    ps4_data_t *ps4 = (ps4_data_t *)plat->platform_data;
    return !ps4->running;
}

void platform_frame_sync(platform_t *plat) {
    /* VSync handled by sceVideoOutSubmitFlip with ORBIS_VIDEO_OUT_FLIP_VSYNC */
}

#endif /* PLATFORM_PS4 */

