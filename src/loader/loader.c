#include "loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void byteswap_rom(u8 *rom, u32 size, rom_format_t fmt) {
    if (fmt == ROM_BYTE_SWAPPED) {
        for (u32 i = 0; i < size; i += 2) {
            u8 tmp = rom[i];
            rom[i] = rom[i + 1];
            rom[i + 1] = tmp;
        }
    } else if (fmt == ROM_LITTLE_ENDIAN) {
        for (u32 i = 0; i < size; i += 4) {
            u8 tmp0 = rom[i], tmp1 = rom[i+1];
            rom[i] = rom[i+3];
            rom[i+1] = rom[i+2];
            rom[i+2] = tmp1;
            rom[i+3] = tmp0;
        }
    }
}

bool rom_load(bus_t *bus, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "[ROM] Cannot open: %s\n", path);
        return false;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size < 4096 || size > MB(64)) {
        fprintf(stderr, "[ROM] Invalid size: %ld bytes\n", size);
        fclose(f);
        return false;
    }

    bus->cart_rom = (u8 *)malloc(size);
    if (!bus->cart_rom) {
        fprintf(stderr, "[ROM] malloc failed for %ld bytes\n", size);
        fclose(f);
        return false;
    }

    if (fread(bus->cart_rom, 1, size, f) != (size_t)size) {
        fprintf(stderr, "[ROM] Read error\n");
        free(bus->cart_rom);
        bus->cart_rom = NULL;
        fclose(f);
        return false;
    }
    fclose(f);
    bus->cart_rom_size = (u32)size;

    /* Detect and normalize byte order */
    u32 magic;
    memcpy(&magic, bus->cart_rom, 4);
    magic = BSWAP32(magic); /* read as big-endian on LE host */
    /* Actually compare raw bytes */
    u32 raw_magic = ((u32)bus->cart_rom[0] << 24) | ((u32)bus->cart_rom[1] << 16) |
                    ((u32)bus->cart_rom[2] << 8)  | bus->cart_rom[3];

    if (raw_magic == ROM_BIG_ENDIAN) {
        /* Already big-endian .z64 — good */
    } else if (raw_magic == ROM_BYTE_SWAPPED) {
        byteswap_rom(bus->cart_rom, bus->cart_rom_size, ROM_BYTE_SWAPPED);
    } else if (raw_magic == ROM_LITTLE_ENDIAN) {
        byteswap_rom(bus->cart_rom, bus->cart_rom_size, ROM_LITTLE_ENDIAN);
    } else {
        fprintf(stderr, "[ROM] Unknown format: %08X (trying as big-endian)\n", raw_magic);
    }

    rom_header_t hdr;
    rom_get_header(bus, &hdr);
    fprintf(stderr, "[ROM] Loaded: %.20s (%u KB)\n", hdr.name, bus->cart_rom_size / 1024);

    return true;
}

void rom_get_header(bus_t *bus, rom_header_t *header) {
    if (!bus->cart_rom || bus->cart_rom_size < 64) return;

    memcpy(header->initial_values, bus->cart_rom, 4);
    header->clock_rate = ((u32)bus->cart_rom[4] << 24)  | ((u32)bus->cart_rom[5] << 16) |
                         ((u32)bus->cart_rom[6] << 8)   | bus->cart_rom[7];
    header->pc         = ((u32)bus->cart_rom[8] << 24)  | ((u32)bus->cart_rom[9] << 16) |
                         ((u32)bus->cart_rom[10] << 8)  | bus->cart_rom[11];
    header->release    = ((u32)bus->cart_rom[12] << 24) | ((u32)bus->cart_rom[13] << 16) |
                         ((u32)bus->cart_rom[14] << 8)  | bus->cart_rom[15];
    header->crc1       = ((u32)bus->cart_rom[16] << 24) | ((u32)bus->cart_rom[17] << 16) |
                         ((u32)bus->cart_rom[18] << 8)  | bus->cart_rom[19];
    header->crc2       = ((u32)bus->cart_rom[20] << 24) | ((u32)bus->cart_rom[21] << 16) |
                         ((u32)bus->cart_rom[22] << 8)  | bus->cart_rom[23];
    memcpy(header->name, bus->cart_rom + 32, 20);
    header->country_code = bus->cart_rom[61];
    header->version = bus->cart_rom[63];
}

void rom_hle_pif(cpu_state_t *cpu, bus_t *bus) {
    /*
     * HLE PIF boot: skip the PIF ROM by setting up the initial CPU state
     * as the PIF would after CIC authentication and IPL3 bootstrap.
     * This copies the first 1 MB of ROM to RDRAM and jumps to the entry point.
     */
    rom_header_t hdr;
    rom_get_header(bus, &hdr);

    /* Copy first 1 MB of cart to RDRAM at 0x00000000 */
    u32 copy_size = bus->cart_rom_size < MB(1) ? bus->cart_rom_size : MB(1);
    memcpy(bus->rdram, bus->cart_rom, copy_size);

    /* Set up CPU registers as PIF would */
    cpu->gpr[11] = 0xFFFFFFFFA4000040ULL; /* ISViewer status */
    cpu->gpr[20] = 0x0000000000000001ULL; /* TV system (1 = NTSC) */
    cpu->gpr[22] = 0x000000000000003FULL; /* CIC seed */
    cpu->gpr[29] = 0xFFFFFFFFA4001FF0ULL; /* SP — top of SP DMEM */

    /* Detect CIC chip from IPL3 for proper seed */
    if (bus->cart_rom_size >= 0x1000) {
        u32 ipl3_hash = 0;
        for (u32 i = 0x40; i < 0x1000; i += 4) {
            ipl3_hash += ((u32)bus->cart_rom[i] << 24) | ((u32)bus->cart_rom[i+1] << 16) |
                         ((u32)bus->cart_rom[i+2] << 8) | bus->cart_rom[i+3];
        }
        switch (ipl3_hash) {
        case 0x6170A4A1: cpu->gpr[22] = 0x3F; break; /* CIC-6101 */
        case 0x009E9EA3: cpu->gpr[22] = 0x3F; break; /* CIC-6102 */
        case 0x90BB6CB5: cpu->gpr[22] = 0x78; break; /* CIC-6103 */
        case 0x0B050EE0: cpu->gpr[22] = 0x91; break; /* CIC-6105 */
        case 0x98BC2C86: cpu->gpr[22] = 0x85; break; /* CIC-6106 */
        default: cpu->gpr[22] = 0x3F; break;
        }
    }

    /* Set PI regs from ROM header */
    u8 *pi = bus->cart_rom;
    bus->pi_regs[PI_BSD_DOM1_LAT] = pi[0];
    bus->pi_regs[PI_BSD_DOM1_PWD] = pi[1];
    bus->pi_regs[PI_BSD_DOM1_PGS] = pi[2];
    bus->pi_regs[PI_BSD_DOM1_RLS] = pi[3];

    /* Jump to ROM entry point */
    cpu->pc = hdr.pc;
    cpu->next_pc = cpu->pc + 4;

    fprintf(stderr, "[HLE] PIF boot: entry=%08X, CIC seed=%02llX\n",
            hdr.pc, (unsigned long long)cpu->gpr[22]);
}
