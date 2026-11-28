#ifndef N64EMU_CPU_H
#define N64EMU_CPU_H

#include "types.h"

/* MIPS VR4300 — 32 GPRs, HI/LO, PC, 32 CP0 regs, 32 CP1 (FPU) regs */

typedef struct {
    u64 gpr[32];
    u64 hi, lo;
    u64 pc;
    u64 next_pc;
    bool delay_slot;
    bool ldi;              /* load-delay interlock */
    u32 ldi_reg;
    u64 ldi_val;

    /* CP0 — System Control */
    u64 cp0[32];

    /* CP1 — FPU */
    union {
        u32 w[32];
        u64 d[16];
        float  s[32];
        double dbl[16];
    } fpr;
    u32 fcr0;
    u32 fcr31;

    u64 cycles;
    bool running;
    bool llbit;            /* load-linked flag */
} cpu_state_t;

/* CP0 register indices */
enum {
    CP0_INDEX    = 0,  CP0_RANDOM   = 1,  CP0_ENTRYLO0 = 2,
    CP0_ENTRYLO1 = 3,  CP0_CONTEXT  = 4,  CP0_PAGEMASK = 5,
    CP0_WIRED    = 6,  CP0_BADVADDR = 8,  CP0_COUNT    = 9,
    CP0_ENTRYHI  = 10, CP0_COMPARE  = 11, CP0_STATUS   = 12,
    CP0_CAUSE    = 13, CP0_EPC      = 14, CP0_PRID     = 15,
    CP0_CONFIG   = 16, CP0_LLADDR   = 17, CP0_WATCHLO  = 18,
    CP0_WATCHHI  = 19, CP0_XCONTEXT = 20, CP0_TAGLO    = 28,
    CP0_TAGHI    = 29, CP0_ERROREPC = 30,
};

/* Exception codes */
enum {
    EXC_INT  = 0,  EXC_MOD   = 1,  EXC_TLBL  = 2,  EXC_TLBS = 3,
    EXC_ADEL = 4,  EXC_ADES  = 5,  EXC_IBE   = 6,  EXC_DBE  = 7,
    EXC_SYS  = 8,  EXC_BP    = 9,  EXC_RI    = 10, EXC_CPU  = 11,
    EXC_OV   = 12, EXC_TR    = 13, EXC_FPE   = 15, EXC_WATCH = 23,
};

void cpu_init(cpu_state_t *cpu);
void cpu_step(cpu_state_t *cpu);
void cpu_run(cpu_state_t *cpu, u32 cycles);
void cpu_exception(cpu_state_t *cpu, u32 code);

#endif
