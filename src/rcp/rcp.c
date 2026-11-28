#include "rcp.h"
#include "cpu.h"
#include <string.h>
#include <stdio.h>

extern cpu_state_t g_cpu;

void rcp_init(rcp_t *rcp, bus_t *bus) {
    memset(rcp, 0, sizeof(*rcp));
    rcp->bus = bus;
    rcp->rsp_halted = true;
    rcp->mi_intr = 0;
    rcp->mi_mask = 0;
}

/* Interrupt management */
void rcp_raise_interrupt(rcp_t *rcp, u32 flag) {
    rcp->mi_intr |= flag;
    rcp_check_interrupts(rcp);
}

void rcp_lower_interrupt(rcp_t *rcp, u32 flag) {
    rcp->mi_intr &= ~flag;
    rcp_check_interrupts(rcp);
}

void rcp_check_interrupts(rcp_t *rcp) {
    if (rcp->mi_intr & rcp->mi_mask) {
        g_cpu.cp0[CP0_CAUSE] |= (1 << 10); /* IP2 — RCP interrupt */
    } else {
        g_cpu.cp0[CP0_CAUSE] &= ~(1 << 10);
    }
}

/* MI — MIPS Interface */
u32 rcp_mi_read(rcp_t *rcp, u32 offset) {
    switch (offset) {
    case MI_MODE_REG:      return rcp->bus->mi_regs[0];
    case MI_VERSION_REG:   return rcp->bus->mi_regs[1];
    case MI_INTERRUPT_REG: return rcp->mi_intr;
    case MI_MASK_REG:      return rcp->mi_mask;
    default: return 0;
    }
}

void rcp_mi_write(rcp_t *rcp, u32 offset, u32 value) {
    switch (offset) {
    case MI_MODE_REG:
        rcp->bus->mi_regs[0] = value & 0x3FF;
        if (value & (1 << 11)) rcp_lower_interrupt(rcp, MI_INTR_DP);
        break;
    case MI_MASK_REG:
        if (value & (1 << 0))  rcp->mi_mask &= ~MI_INTR_SP;
        if (value & (1 << 1))  rcp->mi_mask |= MI_INTR_SP;
        if (value & (1 << 2))  rcp->mi_mask &= ~MI_INTR_SI;
        if (value & (1 << 3))  rcp->mi_mask |= MI_INTR_SI;
        if (value & (1 << 4))  rcp->mi_mask &= ~MI_INTR_AI;
        if (value & (1 << 5))  rcp->mi_mask |= MI_INTR_AI;
        if (value & (1 << 6))  rcp->mi_mask &= ~MI_INTR_VI;
        if (value & (1 << 7))  rcp->mi_mask |= MI_INTR_VI;
        if (value & (1 << 8))  rcp->mi_mask &= ~MI_INTR_PI;
        if (value & (1 << 9))  rcp->mi_mask |= MI_INTR_PI;
        if (value & (1 << 10)) rcp->mi_mask &= ~MI_INTR_DP;
        if (value & (1 << 11)) rcp->mi_mask |= MI_INTR_DP;
        rcp_check_interrupts(rcp);
        break;
    default: break;
    }
}

/* VI — Video Interface */
u32 rcp_vi_read(rcp_t *rcp, u32 offset) {
    if (offset < 14) {
        if (offset == VI_V_CURRENT)
            return rcp->vi_current_line | (rcp->vi_field << 0);
        return rcp->bus->vi_regs[offset];
    }
    return 0;
}

void rcp_vi_write(rcp_t *rcp, u32 offset, u32 value) {
    if (offset < 14)
        rcp->bus->vi_regs[offset] = value;
    if (offset == VI_V_CURRENT)
        rcp_lower_interrupt(rcp, MI_INTR_VI);
}

void rcp_vi_tick(rcp_t *rcp) {
    rcp->vi_current_line++;
    u32 num_lines = rcp->bus->vi_regs[VI_V_SYNC];
    if (num_lines == 0) num_lines = 262; /* NTSC default */

    if (rcp->vi_current_line >= num_lines) {
        rcp->vi_current_line = 0;
        rcp->vi_field ^= 1;
    }

    u32 intr_line = rcp->bus->vi_regs[VI_V_INTR] & 0x3FF;
    if (rcp->vi_current_line == intr_line) {
        rcp_raise_interrupt(rcp, MI_INTR_VI);
    }
}

/* AI — Audio Interface */
u32 rcp_ai_read(rcp_t *rcp, u32 offset) {
    switch (offset) {
    case AI_STATUS:
        return (rcp->ai_dma_count > 1) ? 0x80000001 : 0x00000000;
    case AI_LEN:
        return rcp->ai_dma_len[0];
    default:
        if (offset < 6) return rcp->bus->ai_regs[offset];
        return 0;
    }
}

void rcp_ai_write(rcp_t *rcp, u32 offset, u32 value) {
    switch (offset) {
    case AI_DRAM_ADDR:
        rcp->bus->ai_regs[AI_DRAM_ADDR] = value & 0x00FFFFFF;
        break;
    case AI_LEN:
        rcp->bus->ai_regs[AI_LEN] = value & 0x0003FFF8;
        if (rcp->ai_dma_count < 2) {
            rcp->ai_dma_addr[rcp->ai_dma_count] = rcp->bus->ai_regs[AI_DRAM_ADDR];
            rcp->ai_dma_len[rcp->ai_dma_count] = value & 0x0003FFF8;
            rcp->ai_dma_count++;
        }
        break;
    case AI_CONTROL:
        rcp->bus->ai_regs[AI_CONTROL] = value & 1;
        break;
    case AI_STATUS:
        rcp_lower_interrupt(rcp, MI_INTR_AI);
        break;
    case AI_DACRATE:
        rcp->bus->ai_regs[AI_DACRATE] = value & 0x3FFF;
        break;
    case AI_BITRATE:
        rcp->bus->ai_regs[AI_BITRATE] = value & 0xF;
        break;
    default: break;
    }
}

/* PI — Peripheral Interface */
u32 rcp_pi_read(rcp_t *rcp, u32 offset) {
    if (offset == PI_STATUS)
        return rcp->pi_dma_busy ? 1 : 0;
    if (offset < 13) return rcp->bus->pi_regs[offset];
    return 0;
}

void rcp_pi_write(rcp_t *rcp, u32 offset, u32 value) {
    if (offset < 13)
        rcp->bus->pi_regs[offset] = value;

    switch (offset) {
    case PI_WR_LEN: /* Cart → RDRAM DMA */
        rcp->bus->pi_regs[PI_WR_LEN] = value;
        rcp_pi_dma(rcp);
        break;
    case PI_RD_LEN: /* RDRAM → Cart DMA (save to SRAM/Flash) */
        rcp->bus->pi_regs[PI_RD_LEN] = value;
        break;
    case PI_STATUS:
        if (value & 2) rcp_lower_interrupt(rcp, MI_INTR_PI);
        break;
    default: break;
    }
}

void rcp_pi_dma(rcp_t *rcp) {
    u32 cart_addr = rcp->bus->pi_regs[PI_CART_ADDR] & 0xFFFFFFFF;
    u32 dram_addr = rcp->bus->pi_regs[PI_DRAM_ADDR] & 0x00FFFFFF;
    u32 length = (rcp->bus->pi_regs[PI_WR_LEN] & 0x00FFFFFF) + 1;

    rcp->pi_dma_busy = true;

    if (cart_addr >= CART_DOM1_BASE && rcp->bus->cart_rom) {
        u32 rom_offset = cart_addr - CART_DOM1_BASE;
        for (u32 i = 0; i < length; i++) {
            if (rom_offset + i < rcp->bus->cart_rom_size && dram_addr + i < rcp->bus->rdram_size) {
                rcp->bus->rdram[dram_addr + i] = rcp->bus->cart_rom[rom_offset + i];
            }
        }
    }

    rcp->pi_dma_busy = false;
    rcp_raise_interrupt(rcp, MI_INTR_PI);
}

/* SI — Serial Interface */
u32 rcp_si_read(rcp_t *rcp, u32 offset) {
    if (offset == SI_STATUS) return 0; /* no interrupt, not busy */
    if (offset < 7) return rcp->bus->si_regs[offset];
    return 0;
}

void rcp_si_write(rcp_t *rcp, u32 offset, u32 value) {
    if (offset < 7)
        rcp->bus->si_regs[offset] = value;

    switch (offset) {
    case SI_PIF_AD_RD64B:
        rcp_si_dma_read(rcp);
        break;
    case SI_PIF_AD_WR64B:
        rcp_si_dma_write(rcp);
        break;
    case SI_STATUS:
        rcp_lower_interrupt(rcp, MI_INTR_SI);
        break;
    default: break;
    }
}

void rcp_si_dma_read(rcp_t *rcp) {
    u32 dram_addr = rcp->bus->si_regs[SI_DRAM_ADDR] & 0x00FFFFFF;
    for (int i = 0; i < 64 && (dram_addr + i) < rcp->bus->rdram_size; i++) {
        rcp->bus->rdram[dram_addr + i] = rcp->bus->pif_ram[i];
    }
    rcp_raise_interrupt(rcp, MI_INTR_SI);
}

void rcp_si_dma_write(rcp_t *rcp) {
    u32 dram_addr = rcp->bus->si_regs[SI_DRAM_ADDR] & 0x00FFFFFF;
    for (int i = 0; i < 64 && (dram_addr + i) < rcp->bus->rdram_size; i++) {
        rcp->bus->pif_ram[i] = rcp->bus->rdram[dram_addr + i];
    }
    /* Process PIF commands (controller polling) */
    /* Last byte of PIF RAM is the status byte */
    if (rcp->bus->pif_ram[63] == 1) {
        /* Process JoyBus commands */
        for (int i = 0; i < 64;) {
            u8 tx_len = rcp->bus->pif_ram[i++];
            if (tx_len == 0xFE) break;
            if (tx_len == 0x00 || tx_len == 0xFF) continue;
            u8 rx_len = rcp->bus->pif_ram[i++];
            if (i + tx_len + rx_len > 64) break;

            u8 cmd = rcp->bus->pif_ram[i];
            switch (cmd) {
            case 0x00: /* Controller status */
            case 0xFF: /* Reset */
                rcp->bus->pif_ram[i + tx_len + 0] = 0x05; /* Type: standard controller */
                rcp->bus->pif_ram[i + tx_len + 1] = 0x00;
                rcp->bus->pif_ram[i + tx_len + 2] = 0x01; /* Pak present */
                break;
            case 0x01: /* Controller read */
                /* Return no buttons pressed, centered sticks */
                rcp->bus->pif_ram[i + tx_len + 0] = 0x00;
                rcp->bus->pif_ram[i + tx_len + 1] = 0x00;
                rcp->bus->pif_ram[i + tx_len + 2] = 0x00; /* analog X */
                rcp->bus->pif_ram[i + tx_len + 3] = 0x00; /* analog Y */
                break;
            default:
                rcp->bus->pif_ram[i + tx_len] |= 0x80; /* Device not present */
                break;
            }
            i += tx_len + rx_len;
        }
        rcp->bus->pif_ram[63] = 0;
    }
    rcp_raise_interrupt(rcp, MI_INTR_SI);
}

/* RSP registers */
u32 rcp_rsp_read(rcp_t *rcp, u32 offset) {
    switch (offset) {
    case RSP_STATUS:    return rcp->bus->rsp_regs[RSP_STATUS];
    case RSP_DMA_FULL:  return 0;
    case RSP_DMA_BUSY:  return 0;
    case RSP_SEMAPHORE: {
        u32 val = rcp->bus->rsp_regs[RSP_SEMAPHORE];
        rcp->bus->rsp_regs[RSP_SEMAPHORE] = 1;
        return val;
    }
    default:
        if (offset < 8) return rcp->bus->rsp_regs[offset];
        /* RSP PC (0x04080000) */
        if (offset >= 16 && offset < 24) return rcp->rsp_pc;
        return 0;
    }
}

void rcp_rsp_write(rcp_t *rcp, u32 offset, u32 value) {
    switch (offset) {
    case RSP_STATUS: {
        u32 *status = &rcp->bus->rsp_regs[RSP_STATUS];
        if (value & (1 << 0)) *status &= ~RSP_STATUS_HALT;   /* clear halt */
        if (value & (1 << 1)) *status |= RSP_STATUS_HALT;    /* set halt */
        if (value & (1 << 2)) *status &= ~RSP_STATUS_BROKE;  /* clear broke */
        if (value & (1 << 3)) rcp_lower_interrupt(rcp, MI_INTR_SP);
        if (value & (1 << 4)) rcp_raise_interrupt(rcp, MI_INTR_SP);

        /* Signal bits (clear/set pairs from bit 5 onward) */
        for (int i = 0; i < 8; i++) {
            if (value & (1 << (5 + i*2)))     *status &= ~(1 << (7 + i));
            if (value & (1 << (5 + i*2 + 1))) *status |= (1 << (7 + i));
        }

        rcp->rsp_halted = (*status & RSP_STATUS_HALT) != 0;
        break;
    }
    case RSP_SEMAPHORE:
        rcp->bus->rsp_regs[RSP_SEMAPHORE] = 0;
        break;
    case RSP_MEM_ADDR:
    case RSP_DRAM_ADDR:
        if (offset < 8) rcp->bus->rsp_regs[offset] = value;
        break;
    case RSP_RD_LEN: /* RSP DMA: DMEM/IMEM ← RDRAM */
    case RSP_WR_LEN: { /* RSP DMA: RDRAM ← DMEM/IMEM */
        rcp->bus->rsp_regs[offset] = value;
        u32 mem_addr = rcp->bus->rsp_regs[RSP_MEM_ADDR] & 0x1FFF;
        u32 dram_addr = rcp->bus->rsp_regs[RSP_DRAM_ADDR] & 0x00FFFFFF;
        u32 length = (value & 0xFFF) + 1;
        bool is_imem = (mem_addr & 0x1000) != 0;
        u8 *spmem = is_imem ? rcp->bus->rsp_imem : rcp->bus->rsp_dmem;
        mem_addr &= 0xFFF;

        if (offset == RSP_RD_LEN) {
            for (u32 i = 0; i < length; i++)
                if (dram_addr + i < rcp->bus->rdram_size)
                    spmem[(mem_addr + i) & 0xFFF] = rcp->bus->rdram[dram_addr + i];
        } else {
            for (u32 i = 0; i < length; i++)
                if (dram_addr + i < rcp->bus->rdram_size)
                    rcp->bus->rdram[dram_addr + i] = spmem[(mem_addr + i) & 0xFFF];
        }
        break;
    }
    default:
        if (offset >= 16 && offset < 24) rcp->rsp_pc = value & 0xFFF;
        break;
    }
}
