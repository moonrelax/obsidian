#ifndef N64EMU_RCP_H
#define N64EMU_RCP_H

#include "types.h"
#include "memory.h"

/* MI — MIPS Interface registers */
enum {
    MI_MODE_REG      = 0, MI_VERSION_REG  = 1,
    MI_INTERRUPT_REG = 2, MI_MASK_REG     = 3,
};

/* MI interrupt bits */
enum {
    MI_INTR_SP = 0x01, MI_INTR_SI = 0x02,
    MI_INTR_AI = 0x04, MI_INTR_VI = 0x08,
    MI_INTR_PI = 0x10, MI_INTR_DP = 0x20,
};

/* VI registers */
enum {
    VI_CTRL     = 0,  VI_ORIGIN   = 1,  VI_WIDTH    = 2,
    VI_V_INTR   = 3,  VI_V_CURRENT = 4, VI_BURST    = 5,
    VI_V_SYNC   = 6,  VI_H_SYNC   = 7,  VI_H_SYNC_LEAP = 8,
    VI_H_START  = 9,  VI_V_START  = 10, VI_V_BURST  = 11,
    VI_X_SCALE  = 12, VI_Y_SCALE  = 13,
};

/* RSP registers */
enum {
    RSP_MEM_ADDR  = 0, RSP_DRAM_ADDR = 1,
    RSP_RD_LEN    = 2, RSP_WR_LEN    = 3,
    RSP_STATUS    = 4, RSP_DMA_FULL  = 5,
    RSP_DMA_BUSY  = 6, RSP_SEMAPHORE = 7,
};

/* RSP Status bits */
#define RSP_STATUS_HALT     (1 << 0)
#define RSP_STATUS_BROKE    (1 << 1)
#define RSP_STATUS_SIGNAL0  (1 << 7)
#define RSP_STATUS_SIGNAL2  (1 << 9)

/* PI registers */
enum {
    PI_DRAM_ADDR = 0, PI_CART_ADDR = 1,
    PI_RD_LEN    = 2, PI_WR_LEN   = 3,
    PI_STATUS    = 4, PI_BSD_DOM1_LAT = 5,
    PI_BSD_DOM1_PWD = 6, PI_BSD_DOM1_PGS = 7,
    PI_BSD_DOM1_RLS = 8, PI_BSD_DOM2_LAT = 9,
    PI_BSD_DOM2_PWD = 10, PI_BSD_DOM2_PGS = 11,
    PI_BSD_DOM2_RLS = 12,
};

/* SI registers */
enum {
    SI_DRAM_ADDR      = 0, SI_PIF_AD_RD64B = 1,
    SI_PIF_AD_WR4B    = 2, SI_PIF_AD_WR64B = 3,
    SI_PIF_AD_RD4B    = 4, SI_STATUS        = 5,
    SI_STATUS_UNKNOWN = 6,
};

/* AI registers */
enum {
    AI_DRAM_ADDR = 0, AI_LEN       = 1,
    AI_CONTROL   = 2, AI_STATUS    = 3,
    AI_DACRATE   = 4, AI_BITRATE   = 5,
};

typedef struct {
    bus_t *bus;

    /* RSP state */
    u32 rsp_pc;
    bool rsp_halted;

    /* VI state */
    u32 vi_field;
    u32 vi_current_line;

    /* AI state */
    u32 ai_dma_count;
    u32 ai_dma_addr[2];
    u32 ai_dma_len[2];

    /* PI DMA state */
    bool pi_dma_busy;

    /* Interrupt state */
    u32 mi_intr;
    u32 mi_mask;
} rcp_t;

void rcp_init(rcp_t *rcp, bus_t *bus);

/* Register access handlers */
u32  rcp_mi_read(rcp_t *rcp, u32 offset);
void rcp_mi_write(rcp_t *rcp, u32 offset, u32 value);
u32  rcp_vi_read(rcp_t *rcp, u32 offset);
void rcp_vi_write(rcp_t *rcp, u32 offset, u32 value);
u32  rcp_ai_read(rcp_t *rcp, u32 offset);
void rcp_ai_write(rcp_t *rcp, u32 offset, u32 value);
u32  rcp_pi_read(rcp_t *rcp, u32 offset);
void rcp_pi_write(rcp_t *rcp, u32 offset, u32 value);
u32  rcp_si_read(rcp_t *rcp, u32 offset);
void rcp_si_write(rcp_t *rcp, u32 offset, u32 value);
u32  rcp_rsp_read(rcp_t *rcp, u32 offset);
void rcp_rsp_write(rcp_t *rcp, u32 offset, u32 value);

void rcp_pi_dma(rcp_t *rcp);
void rcp_si_dma_read(rcp_t *rcp);
void rcp_si_dma_write(rcp_t *rcp);
void rcp_vi_tick(rcp_t *rcp);
void rcp_check_interrupts(rcp_t *rcp);
void rcp_raise_interrupt(rcp_t *rcp, u32 flag);
void rcp_lower_interrupt(rcp_t *rcp, u32 flag);

#endif
