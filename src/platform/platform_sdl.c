/*
 * SDL2 platform backend — for development/testing on PC.
 * Not compiled on PS4; use platform_ps4.c there.
 */
#include "platform.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if !PLATFORM_PS4

#include <SDL2/SDL.h>

typedef struct {
    SDL_Window   *window;
    SDL_Renderer *renderer;
    SDL_Texture  *texture;
    bool running;
    u64 frame_start;
} sdl_data_t;

bool platform_init(platform_t *plat) {
    memset(plat, 0, sizeof(*plat));
    plat->screen_width = 640;
    plat->screen_height = 480;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) < 0) {
        fprintf(stderr, "[SDL] Init failed: %s\n", SDL_GetError());
        return false;
    }

    sdl_data_t *sdl = (sdl_data_t *)calloc(1, sizeof(sdl_data_t));
    plat->platform_data = sdl;

    sdl->window = SDL_CreateWindow("N64 Emulator",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        640, 480, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    sdl->renderer = SDL_CreateRenderer(sdl->window, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    sdl->texture = SDL_CreateTexture(sdl->renderer,
        SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 640, 480);

    plat->framebuffer = (u32 *)calloc(640 * 480, sizeof(u32));
    sdl->running = true;

    fprintf(stderr, "[SDL] Platform initialized\n");
    return true;
}

void platform_shutdown(platform_t *plat) {
    sdl_data_t *sdl = (sdl_data_t *)plat->platform_data;
    if (!sdl) return;

    SDL_DestroyTexture(sdl->texture);
    SDL_DestroyRenderer(sdl->renderer);
    SDL_DestroyWindow(sdl->window);
    SDL_Quit();

    free(plat->framebuffer);
    free(plat->audio_buffer);
    free(sdl);
    plat->platform_data = NULL;
}

static u32 rgba5551_to_argb8888(u16 pixel) {
    u32 r = ((pixel >> 11) & 0x1F) << 3;
    u32 g = ((pixel >> 6)  & 0x1F) << 3;
    u32 b = ((pixel >> 1)  & 0x1F) << 3;
    u32 a = (pixel & 1) ? 0xFF : 0x00;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

void platform_render_frame(platform_t *plat, bus_t *bus, rcp_t *rcp) {
    sdl_data_t *sdl = (sdl_data_t *)plat->platform_data;

    u32 vi_origin = bus->vi_regs[VI_ORIGIN] & 0x00FFFFFF;
    u32 vi_width  = bus->vi_regs[VI_WIDTH];
    u32 vi_format = bus->vi_regs[VI_STATUS] & 0x3;

    if (vi_format == VI_FORMAT_BLANK || vi_width == 0 || vi_origin == 0) {
        SDL_RenderClear(sdl->renderer);
        SDL_RenderPresent(sdl->renderer);
        return;
    }

    u32 v_start = (bus->vi_regs[VI_V_START] >> 16) & 0x3FF;
    u32 v_end   = bus->vi_regs[VI_V_START] & 0x3FF;
    int fb_width = vi_width;
    int fb_height = (v_end - v_start) / 2;
    if (fb_height <= 0) fb_height = 240;
    if (fb_width <= 0 || fb_width > 640) fb_width = 320;

    u32 *pixels = plat->framebuffer;
    memset(pixels, 0, 640 * 480 * 4);

    if (vi_format == VI_FORMAT_16BIT) {
        for (int y = 0; y < fb_height && y < 480; y++) {
            for (int x = 0; x < fb_width && x < 640; x++) {
                u32 addr = vi_origin + (y * fb_width + x) * 2;
                if (addr + 1 < bus->rdram_size) {
                    u16 pixel = ((u16)bus->rdram[addr] << 8) | bus->rdram[addr + 1];
                    pixels[y * 640 + x] = rgba5551_to_argb8888(pixel);
                }
            }
        }
    } else if (vi_format == VI_FORMAT_32BIT) {
        for (int y = 0; y < fb_height && y < 480; y++) {
            for (int x = 0; x < fb_width && x < 640; x++) {
                u32 addr = vi_origin + (y * fb_width + x) * 4;
                if (addr + 3 < bus->rdram_size) {
                    u32 r = bus->rdram[addr];
                    u32 g = bus->rdram[addr+1];
                    u32 b = bus->rdram[addr+2];
                    u32 a = bus->rdram[addr+3];
                    pixels[y * 640 + x] = (a << 24) | (r << 16) | (g << 8) | b;
                }
            }
        }
    }

    SDL_UpdateTexture(sdl->texture, NULL, pixels, 640 * sizeof(u32));
    SDL_RenderClear(sdl->renderer);
    SDL_RenderCopy(sdl->renderer, sdl->texture, NULL, NULL);
    SDL_RenderPresent(sdl->renderer);
}

void platform_audio_push(platform_t *plat, bus_t *bus, rcp_t *rcp) {
    if (rcp->ai_dma_count > 0) {
        rcp->ai_dma_addr[0] = rcp->ai_dma_addr[1];
        rcp->ai_dma_len[0]  = rcp->ai_dma_len[1];
        rcp->ai_dma_count--;
        rcp_raise_interrupt(rcp, MI_INTR_AI);
    }
}

void platform_poll_input(platform_t *plat) {
    sdl_data_t *sdl = (sdl_data_t *)plat->platform_data;
    SDL_Event ev;

    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) {
            sdl->running = false;
            return;
        }
    }

    const u8 *keys = SDL_GetKeyboardState(NULL);
    n64_input_t *ctrl = &plat->controllers[0];
    ctrl->buttons = 0;

    if (keys[SDL_SCANCODE_X])      ctrl->buttons |= N64_BTN_A;
    if (keys[SDL_SCANCODE_C])      ctrl->buttons |= N64_BTN_B;
    if (keys[SDL_SCANCODE_Z])      ctrl->buttons |= N64_BTN_Z;
    if (keys[SDL_SCANCODE_RETURN]) ctrl->buttons |= N64_BTN_START;
    if (keys[SDL_SCANCODE_UP])     ctrl->buttons |= N64_BTN_DUP;
    if (keys[SDL_SCANCODE_DOWN])   ctrl->buttons |= N64_BTN_DDOWN;
    if (keys[SDL_SCANCODE_LEFT])   ctrl->buttons |= N64_BTN_DLEFT;
    if (keys[SDL_SCANCODE_RIGHT])  ctrl->buttons |= N64_BTN_DRIGHT;
    if (keys[SDL_SCANCODE_A])      ctrl->buttons |= N64_BTN_L;
    if (keys[SDL_SCANCODE_S])      ctrl->buttons |= N64_BTN_R;
    if (keys[SDL_SCANCODE_I])      ctrl->buttons |= N64_BTN_CUP;
    if (keys[SDL_SCANCODE_K])      ctrl->buttons |= N64_BTN_CDOWN;
    if (keys[SDL_SCANCODE_J])      ctrl->buttons |= N64_BTN_CLEFT;
    if (keys[SDL_SCANCODE_L])      ctrl->buttons |= N64_BTN_CRIGHT;

    ctrl->stick_x = 0;
    ctrl->stick_y = 0;
    if (keys[SDL_SCANCODE_W]) ctrl->stick_y =  80;
    if (keys[SDL_SCANCODE_S]) ctrl->stick_y = -80;
    if (keys[SDL_SCANCODE_A]) ctrl->stick_x = -80;
    if (keys[SDL_SCANCODE_D]) ctrl->stick_x =  80;
}

bool platform_should_quit(platform_t *plat) {
    sdl_data_t *sdl = (sdl_data_t *)plat->platform_data;
    return !sdl->running;
}

void platform_frame_sync(platform_t *plat) {
    /* VSync handled by SDL_RENDERER_PRESENTVSYNC */
}

#endif /* !PLATFORM_PS4 */

