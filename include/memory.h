#ifndef N64EMU_MEMORY_H
#define N64EMU_MEMORY_H

#include "types.h"

/* N64 Physical memory map */
#define RDRAM_BASE       0x00000000
#define RDRAM_END        0x03EFFFFF
#define RDRAM_REG_BASE   0x03F00000
#define RDRAM_REG_END    0x03FFFFFF

#define RSP_DMEM_BASE    0x04000000
#define RSP_IMEM_BASE    0x04001000
#define RSP_REG_BASE     0x04040000
#define RSP_REG_END      0x040BFFFF

#define RDP_CMD_BASE     0x04100000
#define RDP_CMD_END      0x041FFFFF
#define RDP_SPAN_BASE    0x04200000
#define RDP_SPAN_END     0x042FFFFF

#define MI_BASE          0x04300000
#define MI_END           0x043FFFFF

#define VI_BASE          0x04400000
#define VI_END           0x044FFFFF

#define AI_BASE          0x04500000
#define AI_END           0x045FFFFF

#define PI_BASE          0x04600000
#define PI_END           0x046FFFFF

#define RI_BASE          0x04700000
#define RI_END           0x047FFFFF

#define SI_BASE          0x04800000
#define SI_END           0x048FFFFF

#define CART_DOM2_BASE   0x05000000
#define CART_DOM1_BASE   0x10000000
#define PIF_ROM_BASE     0x1FC00000
#define PIF_RAM_BASE     0x1FC007C0

typedef struct {
    u8 *rdram;
    u32 rdram_size;

    u8 rsp_dmem[KB(4)];
    u8 rsp_imem[KB(4)];

    u8 pif_rom[KB(2)];
    u8 pif_ram[64];

    u8 *cart_rom;
    u32 cart_rom_size;

    /* Register blocks */
    u32 rdram_regs[10];
    u32 rsp_regs[8];
    u32 rdp_cmd_regs[8];
    u32 rdp_span_regs[8];
    u32 mi_regs[4];
    u32 vi_regs[14];
    u32 ai_regs[6];
    u32 pi_regs[13];
    u32 ri_regs[8];
    u32 si_regs[7];

    bool expansion_pak;
} bus_t;

void bus_init(bus_t *bus, bool expansion_pak);
void bus_destroy(bus_t *bus);

u32  bus_read32(bus_t *bus, u32 paddr);
void bus_write32(bus_t *bus, u32 paddr, u32 value);
u16  bus_read16(bus_t *bus, u32 paddr);
void bus_write16(bus_t *bus, u32 paddr, u16 value);
u8   bus_read8(bus_t *bus, u32 paddr);
void bus_write8(bus_t *bus, u32 paddr, u8 value);

u32  virtual_to_physical(u32 vaddr);

#endif
