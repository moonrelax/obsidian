#include "types.h"
#include "cpu.h"
#include "memory.h"
#include "rcp.h"
#include "loader.h"
#include "platform.h"
#include "menu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Globals */
cpu_state_t g_cpu;
bus_t       g_bus;
rcp_t       g_rcp;
platform_t  g_plat;

#define CYCLES_PER_SCANLINE  (N64_CPU_FREQ / 60 / 262)

static void update_pif_input(platform_t *plat, bus_t *bus) {
    n64_input_t *ctrl = &plat->controllers[0];
    bus->pif_ram[64 - 8] = (ctrl->buttons >> 8) & 0xFF;
    bus->pif_ram[64 - 7] = ctrl->buttons & 0xFF;
    bus->pif_ram[64 - 6] = (u8)ctrl->stick_x;
    bus->pif_ram[64 - 5] = (u8)ctrl->stick_y;
}

int main(int argc, char *argv[]) {
    const char *rom_path = NULL;

    fprintf(stderr, "=== N64 Emulator for PS4 ===\n");

#if PLATFORM_PS4
    rom_path = argc > 1 ? argv[1] : "/data/n64/rom.z64";
#else
    if (argc >= 2) {
        rom_path = argv[1];
    } else {
        static char selected[512];
        menu_t menu;
        if (!menu_init(&menu)) {
            fprintf(stderr, "[MAIN] Failed to init menu\n");
            return 1;
        }
        bool got_rom = menu_run(&menu);
        bool quit = menu_should_quit(&menu);
        if (got_rom) {
            strncpy(selected, menu_get_selected_rom(&menu), sizeof(selected) - 1);
            rom_path = selected;
        }
        menu_shutdown(&menu);
        if (!got_rom || quit) {
            fprintf(stderr, "[MAIN] No ROM selected, exiting\n");
            return 0;
        }
    }
#endif

    /* Initialize subsystems */
    bus_init(&g_bus, true);
    cpu_init(&g_cpu);
    rcp_init(&g_rcp, &g_bus);

    if (!rom_load(&g_bus, rom_path)) {
        fprintf(stderr, "[MAIN] Failed to load ROM\n");
        return 1;
    }

    rom_hle_pif(&g_cpu, &g_bus);

    if (!platform_init(&g_plat)) {
        fprintf(stderr, "[MAIN] Failed to init platform\n");
        return 1;
    }

    fprintf(stderr, "[MAIN] Starting emulation at PC=%08llX\n", (unsigned long long)g_cpu.pc);

    /* Main emulation loop */
    while (!platform_should_quit(&g_plat)) {
        platform_poll_input(&g_plat);
        update_pif_input(&g_plat, &g_bus);

        /* Emulate one frame (262 scanlines × cycles per scanline) */
        for (int line = 0; line < 262; line++) {
            for (u32 cycle = 0; cycle < CYCLES_PER_SCANLINE; cycle++) {
                cpu_step(&g_cpu);
            }
            rcp_vi_tick(&g_rcp);
        }

        /* Render + audio */
        platform_render_frame(&g_plat, &g_bus, &g_rcp);
        platform_audio_push(&g_plat, &g_bus, &g_rcp);
        platform_frame_sync(&g_plat);
    }

    platform_shutdown(&g_plat);
    bus_destroy(&g_bus);
    fprintf(stderr, "[MAIN] Shutdown complete\n");
    return 0;
}
