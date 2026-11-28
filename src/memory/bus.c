#include "memory.h"
#include "rcp.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern rcp_t g_rcp;

u32 virtual_to_physical(u32 vaddr) {
    /* KSEG0: 0x80000000-0x9FFFFFFF → cached direct map */
    if (vaddr >= 0x80000000 && vaddr <= 0x9FFFFFFF)
        return vaddr - 0x80000000;
    /* KSEG1: 0xA0000000-0xBFFFFFFF → uncached direct map */
    if (vaddr >= 0xA0000000 && vaddr <= 0xBFFFFFFF)
        return vaddr - 0xA0000000;
    /* KUSEG: 0x00000000-0x7FFFFFFF — would need TLB, pass through for now */
    if (vaddr < 0x80000000)
        return vaddr;
    /* KSSEG/KSEG3: TLB mapped — stub */
    return vaddr & 0x1FFFFFFF;
}

void bus_init(bus_t *bus, bool expansion_pak) {
    memset(bus, 0, sizeof(*bus));
    bus->expansion_pak = expansion_pak;
    bus->rdram_size = expansion_pak ? N64_RDRAM_SIZE_EXPANDED : N64_RDRAM_SIZE;
    bus->rdram = (u8 *)calloc(1, bus->rdram_size);
    if (!bus->rdram) {
        fprintf(stderr, "[BUS] Failed to allocate %u bytes for RDRAM\n", bus->rdram_size);
        exit(1);
    }

    /* RI defaults */
    bus->ri_regs[0] = 0x0E;    /* RI_MODE */
    bus->ri_regs[1] = 0x40;    /* RI_CONFIG */
    bus->ri_regs[3] = 0x14;    /* RI_SELECT */

    /* MI version */
    bus->mi_regs[MI_VERSION_REG] = 0x02020102; /* RSP 2.0, RDP 2.0, RAC 1.0, IO 2.0 */

    /* RSP halted by default */
    bus->rsp_regs[RSP_STATUS] = RSP_STATUS_HALT;
}

void bus_destroy(bus_t *bus) {
    free(bus->rdram);
    free(bus->cart_rom);
    bus->rdram = NULL;
    bus->cart_rom = NULL;
}

static u32 read_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static void write_be32(u8 *p, u32 val) {
    p[0] = val >> 24; p[1] = val >> 16; p[2] = val >> 8; p[3] = val;
}

static u16 read_be16(const u8 *p) {
    return ((u16)p[0] << 8) | p[1];
}

static void write_be16(u8 *p, u16 val) {
    p[0] = val >> 8; p[1] = val;
}

u32 bus_read32(bus_t *bus, u32 paddr) {
    paddr &= 0x1FFFFFFF;

    /* RDRAM */
    if (paddr < bus->rdram_size)
        return read_be32(bus->rdram + paddr);

    /* RDRAM registers */
    if (paddr >= RDRAM_REG_BASE && paddr <= RDRAM_REG_END) {
        u32 idx = (paddr - RDRAM_REG_BASE) >> 2;
        if (idx < 10) return bus->rdram_regs[idx];
        return 0;
    }

    /* RSP DMEM/IMEM */
    if (paddr >= RSP_DMEM_BASE && paddr < RSP_DMEM_BASE + KB(4))
        return read_be32(bus->rsp_dmem + (paddr - RSP_DMEM_BASE));
    if (paddr >= RSP_IMEM_BASE && paddr < RSP_IMEM_BASE + KB(4))
        return read_be32(bus->rsp_imem + (paddr - RSP_IMEM_BASE));

    /* RSP registers */
    if (paddr >= RSP_REG_BASE && paddr <= RSP_REG_END) {
        u32 offset = (paddr - RSP_REG_BASE) >> 2;
        return rcp_rsp_read(&g_rcp, offset);
    }

    /* RDP command regs */
    if (paddr >= RDP_CMD_BASE && paddr <= RDP_CMD_END) {
        u32 idx = (paddr - RDP_CMD_BASE) >> 2;
        if (idx < 8) return bus->rdp_cmd_regs[idx];
        return 0;
    }

    /* MI */
    if (paddr >= MI_BASE && paddr <= MI_END)
        return rcp_mi_read(&g_rcp, (paddr - MI_BASE) >> 2);

    /* VI */
    if (paddr >= VI_BASE && paddr <= VI_END)
        return rcp_vi_read(&g_rcp, (paddr - VI_BASE) >> 2);

    /* AI */
    if (paddr >= AI_BASE && paddr <= AI_END)
        return rcp_ai_read(&g_rcp, (paddr - AI_BASE) >> 2);

    /* PI */
    if (paddr >= PI_BASE && paddr <= PI_END)
        return rcp_pi_read(&g_rcp, (paddr - PI_BASE) >> 2);

    /* RI */
    if (paddr >= RI_BASE && paddr <= RI_END) {
        u32 idx = (paddr - RI_BASE) >> 2;
        if (idx < 8) return bus->ri_regs[idx];
        return 0;
    }

    /* SI */
    if (paddr >= SI_BASE && paddr <= SI_END)
        return rcp_si_read(&g_rcp, (paddr - SI_BASE) >> 2);

    /* Cartridge ROM (Domain 1, addr 2) */
    if (paddr >= CART_DOM1_BASE && bus->cart_rom) {
        u32 offset = paddr - CART_DOM1_BASE;
        if (offset < bus->cart_rom_size)
            return read_be32(bus->cart_rom + offset);
        return 0;
    }

    /* PIF ROM */
    if (paddr >= PIF_ROM_BASE && paddr < PIF_RAM_BASE)
        return read_be32(bus->pif_rom + (paddr - PIF_ROM_BASE));

    /* PIF RAM */
    if (paddr >= PIF_RAM_BASE && paddr < PIF_RAM_BASE + 64)
        return read_be32(bus->pif_ram + (paddr - PIF_RAM_BASE));

    return 0;
}

void bus_write32(bus_t *bus, u32 paddr, u32 value) {
    paddr &= 0x1FFFFFFF;

    if (paddr < bus->rdram_size) {
        write_be32(bus->rdram + paddr, value);
        return;
    }

    if (paddr >= RDRAM_REG_BASE && paddr <= RDRAM_REG_END) {
        u32 idx = (paddr - RDRAM_REG_BASE) >> 2;
        if (idx < 10) bus->rdram_regs[idx] = value;
        return;
    }

    if (paddr >= RSP_DMEM_BASE && paddr < RSP_DMEM_BASE + KB(4)) {
        write_be32(bus->rsp_dmem + (paddr - RSP_DMEM_BASE), value);
        return;
    }
    if (paddr >= RSP_IMEM_BASE && paddr < RSP_IMEM_BASE + KB(4)) {
        write_be32(bus->rsp_imem + (paddr - RSP_IMEM_BASE), value);
        return;
    }

    if (paddr >= RSP_REG_BASE && paddr <= RSP_REG_END) {
        rcp_rsp_write(&g_rcp, (paddr - RSP_REG_BASE) >> 2, value);
        return;
    }

    if (paddr >= RDP_CMD_BASE && paddr <= RDP_CMD_END) {
        u32 idx = (paddr - RDP_CMD_BASE) >> 2;
        if (idx < 8) bus->rdp_cmd_regs[idx] = value;
        return;
    }

    if (paddr >= MI_BASE && paddr <= MI_END) {
        rcp_mi_write(&g_rcp, (paddr - MI_BASE) >> 2, value);
        return;
    }
    if (paddr >= VI_BASE && paddr <= VI_END) {
        rcp_vi_write(&g_rcp, (paddr - VI_BASE) >> 2, value);
        return;
    }
    if (paddr >= AI_BASE && paddr <= AI_END) {
        rcp_ai_write(&g_rcp, (paddr - AI_BASE) >> 2, value);
        return;
    }
    if (paddr >= PI_BASE && paddr <= PI_END) {
        rcp_pi_write(&g_rcp, (paddr - PI_BASE) >> 2, value);
        return;
    }
    if (paddr >= RI_BASE && paddr <= RI_END) {
        u32 idx = (paddr - RI_BASE) >> 2;
        if (idx < 8) bus->ri_regs[idx] = value;
        return;
    }
    if (paddr >= SI_BASE && paddr <= SI_END) {
        rcp_si_write(&g_rcp, (paddr - SI_BASE) >> 2, value);
        return;
    }

    if (paddr >= PIF_RAM_BASE && paddr < PIF_RAM_BASE + 64) {
        write_be32(bus->pif_ram + (paddr - PIF_RAM_BASE), value);
        return;
    }
}

u16 bus_read16(bus_t *bus, u32 paddr) {
    paddr &= 0x1FFFFFFF;
    if (paddr < bus->rdram_size)
        return read_be16(bus->rdram + paddr);
    u32 word = bus_read32(bus, paddr & ~3);
    return (paddr & 2) ? (word & 0xFFFF) : (word >> 16);
}

void bus_write16(bus_t *bus, u32 paddr, u16 value) {
    paddr &= 0x1FFFFFFF;
    if (paddr < bus->rdram_size) {
        write_be16(bus->rdram + paddr, value);
        return;
    }
    u32 aligned = paddr & ~3;
    u32 word = bus_read32(bus, aligned);
    if (paddr & 2)
        word = (word & 0xFFFF0000) | value;
    else
        word = (word & 0x0000FFFF) | ((u32)value << 16);
    bus_write32(bus, aligned, word);
}

u8 bus_read8(bus_t *bus, u32 paddr) {
    paddr &= 0x1FFFFFFF;
    if (paddr < bus->rdram_size)
        return bus->rdram[paddr];
    u32 word = bus_read32(bus, paddr & ~3);
    u32 shift = (3 - (paddr & 3)) * 8;
    return (word >> shift) & 0xFF;
}

void bus_write8(bus_t *bus, u32 paddr, u8 value) {
    paddr &= 0x1FFFFFFF;
    if (paddr < bus->rdram_size) {
        bus->rdram[paddr] = value;
        return;
    }
    u32 aligned = paddr & ~3;
    u32 word = bus_read32(bus, aligned);
    u32 shift = (3 - (paddr & 3)) * 8;
    word = (word & ~(0xFF << shift)) | ((u32)value << shift);
    bus_write32(bus, aligned, word);
}
