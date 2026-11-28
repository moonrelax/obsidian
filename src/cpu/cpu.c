#include "cpu.h"
#include "memory.h"
#include <string.h>
#include <stdio.h>

/* Forward declarations */
static void exec_special(cpu_state_t *cpu, u32 instr);
static void exec_regimm(cpu_state_t *cpu, u32 instr);
static void exec_cop0(cpu_state_t *cpu, u32 instr);
static void exec_cop1(cpu_state_t *cpu, u32 instr);

extern bus_t g_bus;
extern void rcp_check_interrupts_cpu(cpu_state_t *cpu);

/* Instruction field extraction */
#define OP(i)    ((i) >> 26)
#define RS(i)    (((i) >> 21) & 0x1F)
#define RT(i)    (((i) >> 16) & 0x1F)
#define RD(i)    (((i) >> 11) & 0x1F)
#define SA(i)    (((i) >> 6) & 0x1F)
#define FUNCT(i) ((i) & 0x3F)
#define IMM(i)   ((i) & 0xFFFF)
#define SIMM(i)  ((s16)((i) & 0xFFFF))
#define TARGET(i) ((i) & 0x03FFFFFF)

/* Sign extension helpers */
static inline s64 se32(s32 v) { return (s64)v; }
static inline s64 se16(s16 v) { return (s64)v; }

void cpu_init(cpu_state_t *cpu) {
    memset(cpu, 0, sizeof(*cpu));
    cpu->pc = 0xBFC00000ULL;    /* PIF ROM entry point (KSEG1) */
    cpu->next_pc = cpu->pc + 4;
    cpu->running = true;

    /* CP0 defaults */
    cpu->cp0[CP0_STATUS] = 0x34000000; /* FR=1, CU1=1 */
    cpu->cp0[CP0_CONFIG] = 0x0006E463; /* VR4300 default config */
    cpu->cp0[CP0_PRID]   = 0x00000B22; /* VR4300 rev 2.2 */
    cpu->cp0[CP0_COUNT]  = 0;
    cpu->cp0[CP0_RANDOM] = 31;
    cpu->cp0[CP0_WIRED]  = 0;

    cpu->gpr[0] = 0; /* $zero is always 0 */
}

void cpu_exception(cpu_state_t *cpu, u32 code) {
    u64 status = cpu->cp0[CP0_STATUS];
    bool bev = (status >> 22) & 1;
    u64 base = bev ? 0xBFC00200ULL : 0x80000000ULL;
    u64 vector;

    if (code == EXC_TLBL || code == EXC_TLBS) {
        vector = base + 0x000;
    } else {
        vector = base + 0x180;
    }

    cpu->cp0[CP0_CAUSE] = (cpu->cp0[CP0_CAUSE] & ~0x7C) | ((code & 0x1F) << 2);
    if (cpu->delay_slot) {
        cpu->cp0[CP0_EPC] = cpu->pc - 4;
        cpu->cp0[CP0_CAUSE] |= (1ULL << 31); /* BD bit */
    } else {
        cpu->cp0[CP0_EPC] = cpu->pc;
        cpu->cp0[CP0_CAUSE] &= ~(1ULL << 31);
    }

    /* Push exception level */
    cpu->cp0[CP0_STATUS] = status | 0x2; /* set EXL */
    cpu->pc = vector;
    cpu->next_pc = vector + 4;
    cpu->delay_slot = false;
    cpu->llbit = false;
}

static void branch(cpu_state_t *cpu, bool cond, s64 offset) {
    if (cond) {
        cpu->next_pc = cpu->pc + (offset << 2);
    }
    cpu->delay_slot = true;
}

static void branch_likely(cpu_state_t *cpu, bool cond, s64 offset) {
    if (cond) {
        cpu->next_pc = cpu->pc + (offset << 2);
        cpu->delay_slot = true;
    } else {
        /* Skip delay slot */
        cpu->pc = cpu->next_pc;
        cpu->next_pc = cpu->pc + 4;
    }
}

static void link(cpu_state_t *cpu, u32 reg) {
    cpu->gpr[reg] = cpu->pc + 4; /* address after delay slot */
}

void cpu_step(cpu_state_t *cpu) {
    /* Ensure $zero stays zero */
    cpu->gpr[0] = 0;

    /* Check for pending interrupts */
    u64 status = cpu->cp0[CP0_STATUS];
    u64 cause  = cpu->cp0[CP0_CAUSE];
    bool ie  = status & 1;
    bool exl = (status >> 1) & 1;
    bool erl = (status >> 2) & 1;
    if (ie && !exl && !erl && (status & cause & 0xFF00)) {
        cpu_exception(cpu, EXC_INT);
        return;
    }

    /* Increment COUNT (every other cycle) */
    cpu->cp0[CP0_COUNT] = (u32)(cpu->cp0[CP0_COUNT] + 1);
    if ((u32)cpu->cp0[CP0_COUNT] == (u32)cpu->cp0[CP0_COMPARE]) {
        cpu->cp0[CP0_CAUSE] |= (1 << 15); /* Timer interrupt IP7 */
    }

    /* Fetch instruction */
    u32 paddr = virtual_to_physical((u32)cpu->pc);
    u32 instr = bus_read32(&g_bus, paddr);

    u32 pc_before = cpu->pc;
    cpu->pc = cpu->next_pc;
    cpu->next_pc += 4;

    /* Decode primary opcode */
    switch (OP(instr)) {
    case 0x00: exec_special(cpu, instr); break;
    case 0x01: exec_regimm(cpu, instr); break;

    /* Jumps */
    case 0x02: /* J */
        cpu->next_pc = ((pc_before + 4) & 0xF0000000) | (TARGET(instr) << 2);
        cpu->delay_slot = true;
        break;
    case 0x03: /* JAL */
        link(cpu, 31);
        cpu->next_pc = ((pc_before + 4) & 0xF0000000) | (TARGET(instr) << 2);
        cpu->delay_slot = true;
        break;

    /* Branches */
    case 0x04: /* BEQ */
        branch(cpu, cpu->gpr[RS(instr)] == cpu->gpr[RT(instr)], SIMM(instr));
        break;
    case 0x05: /* BNE */
        branch(cpu, cpu->gpr[RS(instr)] != cpu->gpr[RT(instr)], SIMM(instr));
        break;
    case 0x06: /* BLEZ */
        branch(cpu, (s64)cpu->gpr[RS(instr)] <= 0, SIMM(instr));
        break;
    case 0x07: /* BGTZ */
        branch(cpu, (s64)cpu->gpr[RS(instr)] > 0, SIMM(instr));
        break;

    /* ALU Immediate */
    case 0x08: /* ADDI */
        cpu->gpr[RT(instr)] = se32((s32)cpu->gpr[RS(instr)] + SIMM(instr));
        break;
    case 0x09: /* ADDIU */
        cpu->gpr[RT(instr)] = se32((s32)cpu->gpr[RS(instr)] + SIMM(instr));
        break;
    case 0x0A: /* SLTI */
        cpu->gpr[RT(instr)] = ((s64)cpu->gpr[RS(instr)] < se16(SIMM(instr))) ? 1 : 0;
        break;
    case 0x0B: /* SLTIU */
        cpu->gpr[RT(instr)] = (cpu->gpr[RS(instr)] < (u64)se16(SIMM(instr))) ? 1 : 0;
        break;
    case 0x0C: /* ANDI */
        cpu->gpr[RT(instr)] = cpu->gpr[RS(instr)] & IMM(instr);
        break;
    case 0x0D: /* ORI */
        cpu->gpr[RT(instr)] = cpu->gpr[RS(instr)] | IMM(instr);
        break;
    case 0x0E: /* XORI */
        cpu->gpr[RT(instr)] = cpu->gpr[RS(instr)] ^ IMM(instr);
        break;
    case 0x0F: /* LUI */
        cpu->gpr[RT(instr)] = se32((s32)(IMM(instr) << 16));
        break;

    /* Coprocessors */
    case 0x10: exec_cop0(cpu, instr); break;
    case 0x11: exec_cop1(cpu, instr); break;

    /* Branch likely */
    case 0x14: /* BEQL */
        branch_likely(cpu, cpu->gpr[RS(instr)] == cpu->gpr[RT(instr)], SIMM(instr));
        break;
    case 0x15: /* BNEL */
        branch_likely(cpu, cpu->gpr[RS(instr)] != cpu->gpr[RT(instr)], SIMM(instr));
        break;
    case 0x16: /* BLEZL */
        branch_likely(cpu, (s64)cpu->gpr[RS(instr)] <= 0, SIMM(instr));
        break;
    case 0x17: /* BGTZL */
        branch_likely(cpu, (s64)cpu->gpr[RS(instr)] > 0, SIMM(instr));
        break;

    /* 64-bit ALU Immediate */
    case 0x18: /* DADDI */
        cpu->gpr[RT(instr)] = cpu->gpr[RS(instr)] + (s64)SIMM(instr);
        break;
    case 0x19: /* DADDIU */
        cpu->gpr[RT(instr)] = cpu->gpr[RS(instr)] + (s64)SIMM(instr);
        break;

    /* Loads */
    case 0x20: { /* LB */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->gpr[RT(instr)] = (s64)(s8)bus_read8(&g_bus, virtual_to_physical(addr));
        break;
    }
    case 0x21: { /* LH */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->gpr[RT(instr)] = (s64)(s16)bus_read16(&g_bus, virtual_to_physical(addr));
        break;
    }
    case 0x23: { /* LW */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->gpr[RT(instr)] = se32((s32)bus_read32(&g_bus, virtual_to_physical(addr)));
        break;
    }
    case 0x24: { /* LBU */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->gpr[RT(instr)] = bus_read8(&g_bus, virtual_to_physical(addr));
        break;
    }
    case 0x25: { /* LHU */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->gpr[RT(instr)] = bus_read16(&g_bus, virtual_to_physical(addr));
        break;
    }
    case 0x27: { /* LWU */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->gpr[RT(instr)] = bus_read32(&g_bus, virtual_to_physical(addr));
        break;
    }
    case 0x37: { /* LD */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        u64 hi = (u64)bus_read32(&g_bus, pa) << 32;
        u64 lo = bus_read32(&g_bus, pa + 4);
        cpu->gpr[RT(instr)] = hi | lo;
        break;
    }
    case 0x30: { /* LL */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->gpr[RT(instr)] = se32((s32)bus_read32(&g_bus, virtual_to_physical(addr)));
        cpu->llbit = true;
        break;
    }

    /* Stores */
    case 0x28: { /* SB */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        bus_write8(&g_bus, virtual_to_physical(addr), (u8)cpu->gpr[RT(instr)]);
        break;
    }
    case 0x29: { /* SH */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        bus_write16(&g_bus, virtual_to_physical(addr), (u16)cpu->gpr[RT(instr)]);
        break;
    }
    case 0x2B: { /* SW */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        bus_write32(&g_bus, virtual_to_physical(addr), (u32)cpu->gpr[RT(instr)]);
        break;
    }
    case 0x3F: { /* SD */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        bus_write32(&g_bus, pa, (u32)(cpu->gpr[RT(instr)] >> 32));
        bus_write32(&g_bus, pa + 4, (u32)cpu->gpr[RT(instr)]);
        break;
    }
    case 0x38: { /* SC */
        if (cpu->llbit) {
            u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
            bus_write32(&g_bus, virtual_to_physical(addr), (u32)cpu->gpr[RT(instr)]);
            cpu->gpr[RT(instr)] = 1;
        } else {
            cpu->gpr[RT(instr)] = 0;
        }
        cpu->llbit = false;
        break;
    }

    /* FPU loads/stores */
    case 0x31: { /* LWC1 */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        cpu->fpr.w[RT(instr)] = bus_read32(&g_bus, virtual_to_physical(addr));
        break;
    }
    case 0x35: { /* LDC1 */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        u64 hi = (u64)bus_read32(&g_bus, pa) << 32;
        u64 lo = bus_read32(&g_bus, pa + 4);
        cpu->fpr.d[RT(instr) >> 1] = hi | lo;
        break;
    }
    case 0x39: { /* SWC1 */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        bus_write32(&g_bus, virtual_to_physical(addr), cpu->fpr.w[RT(instr)]);
        break;
    }
    case 0x3D: { /* SDC1 */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        u64 val = cpu->fpr.d[RT(instr) >> 1];
        bus_write32(&g_bus, pa, (u32)(val >> 32));
        bus_write32(&g_bus, pa + 4, (u32)val);
        break;
    }

    /* LWL/LWR — unaligned load */
    case 0x22: { /* LWL */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        u32 shift = (pa & 3) * 8;
        u32 mask = 0xFFFFFFFF << (24 - shift);
        u32 word = bus_read32(&g_bus, pa & ~3);
        u32 old = (u32)cpu->gpr[RT(instr)];
        cpu->gpr[RT(instr)] = se32((s32)((old & ~mask) | (word << (24 - shift))));
        break;
    }
    case 0x26: { /* LWR */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        u32 shift = (pa & 3) * 8;
        u32 mask = 0xFFFFFFFF >> shift;
        u32 word = bus_read32(&g_bus, pa & ~3);
        u32 old = (u32)cpu->gpr[RT(instr)];
        cpu->gpr[RT(instr)] = se32((s32)((old & ~mask) | (word >> shift)));
        break;
    }

    /* SWL/SWR — unaligned store */
    case 0x2A: { /* SWL */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        u32 shift = (pa & 3) * 8;
        u32 word = bus_read32(&g_bus, pa & ~3);
        u32 val = (u32)cpu->gpr[RT(instr)];
        word = (word & (0xFFFFFF00 << shift)) | (val >> (24 - shift));
        bus_write32(&g_bus, pa & ~3, word);
        break;
    }
    case 0x2E: { /* SWR */
        u32 addr = (u32)(cpu->gpr[RS(instr)] + SIMM(instr));
        u32 pa = virtual_to_physical(addr);
        u32 shift = (pa & 3) * 8;
        u32 word = bus_read32(&g_bus, pa & ~3);
        u32 val = (u32)cpu->gpr[RT(instr)];
        word = (word & (0x00FFFFFF >> (24 - shift))) | (val << shift);
        bus_write32(&g_bus, pa & ~3, word);
        break;
    }

    case 0x2F: /* CACHE — NOP for emulation */
        break;

    default:
        fprintf(stderr, "[CPU] Unknown opcode %02X at PC=%08llX\n", OP(instr), (unsigned long long)pc_before);
        cpu_exception(cpu, EXC_RI);
        break;
    }

    cpu->gpr[0] = 0;
    cpu->delay_slot = false;
    cpu->cycles++;
}

/* SPECIAL opcodes (OP=0x00) */
static void exec_special(cpu_state_t *cpu, u32 instr) {
    switch (FUNCT(instr)) {
    case 0x00: /* SLL */
        cpu->gpr[RD(instr)] = se32((s32)((u32)cpu->gpr[RT(instr)] << SA(instr)));
        break;
    case 0x02: /* SRL */
        cpu->gpr[RD(instr)] = se32((s32)((u32)cpu->gpr[RT(instr)] >> SA(instr)));
        break;
    case 0x03: /* SRA */
        cpu->gpr[RD(instr)] = se32((s32)cpu->gpr[RT(instr)] >> SA(instr));
        break;
    case 0x04: /* SLLV */
        cpu->gpr[RD(instr)] = se32((s32)((u32)cpu->gpr[RT(instr)] << (cpu->gpr[RS(instr)] & 0x1F)));
        break;
    case 0x06: /* SRLV */
        cpu->gpr[RD(instr)] = se32((s32)((u32)cpu->gpr[RT(instr)] >> (cpu->gpr[RS(instr)] & 0x1F)));
        break;
    case 0x07: /* SRAV */
        cpu->gpr[RD(instr)] = se32((s32)cpu->gpr[RT(instr)] >> (cpu->gpr[RS(instr)] & 0x1F));
        break;

    case 0x08: /* JR */
        cpu->next_pc = (u32)cpu->gpr[RS(instr)];
        cpu->delay_slot = true;
        break;
    case 0x09: /* JALR */
        link(cpu, RD(instr));
        cpu->next_pc = (u32)cpu->gpr[RS(instr)];
        cpu->delay_slot = true;
        break;

    case 0x0C: /* SYSCALL */
        cpu_exception(cpu, EXC_SYS);
        break;
    case 0x0D: /* BREAK */
        cpu_exception(cpu, EXC_BP);
        break;
    case 0x0F: /* SYNC — NOP in emulation */
        break;

    case 0x10: /* MFHI */
        cpu->gpr[RD(instr)] = cpu->hi;
        break;
    case 0x11: /* MTHI */
        cpu->hi = cpu->gpr[RS(instr)];
        break;
    case 0x12: /* MFLO */
        cpu->gpr[RD(instr)] = cpu->lo;
        break;
    case 0x13: /* MTLO */
        cpu->lo = cpu->gpr[RS(instr)];
        break;

    /* 64-bit shifts */
    case 0x14: /* DSLLV */
        cpu->gpr[RD(instr)] = cpu->gpr[RT(instr)] << (cpu->gpr[RS(instr)] & 0x3F);
        break;
    case 0x16: /* DSRLV */
        cpu->gpr[RD(instr)] = cpu->gpr[RT(instr)] >> (cpu->gpr[RS(instr)] & 0x3F);
        break;
    case 0x17: /* DSRAV */
        cpu->gpr[RD(instr)] = (s64)cpu->gpr[RT(instr)] >> (cpu->gpr[RS(instr)] & 0x3F);
        break;

    /* Multiply/Divide */
    case 0x18: { /* MULT */
        s64 result = (s64)(s32)cpu->gpr[RS(instr)] * (s64)(s32)cpu->gpr[RT(instr)];
        cpu->lo = se32((s32)result);
        cpu->hi = se32((s32)(result >> 32));
        break;
    }
    case 0x19: { /* MULTU */
        u64 result = (u64)(u32)cpu->gpr[RS(instr)] * (u64)(u32)cpu->gpr[RT(instr)];
        cpu->lo = se32((s32)result);
        cpu->hi = se32((s32)(result >> 32));
        break;
    }
    case 0x1A: { /* DIV */
        s32 rs = (s32)cpu->gpr[RS(instr)];
        s32 rt = (s32)cpu->gpr[RT(instr)];
        if (rt != 0) {
            cpu->lo = se32(rs / rt);
            cpu->hi = se32(rs % rt);
        }
        break;
    }
    case 0x1B: { /* DIVU */
        u32 rs = (u32)cpu->gpr[RS(instr)];
        u32 rt = (u32)cpu->gpr[RT(instr)];
        if (rt != 0) {
            cpu->lo = se32((s32)(rs / rt));
            cpu->hi = se32((s32)(rs % rt));
        }
        break;
    }
    case 0x1C: { /* DMULT */
        /* Simplified 64-bit multiply using __int128 */
        __int128 result = (__int128)(s64)cpu->gpr[RS(instr)] * (__int128)(s64)cpu->gpr[RT(instr)];
        cpu->lo = (u64)result;
        cpu->hi = (u64)(result >> 64);
        break;
    }
    case 0x1D: { /* DMULTU */
        unsigned __int128 result = (unsigned __int128)cpu->gpr[RS(instr)] * (unsigned __int128)cpu->gpr[RT(instr)];
        cpu->lo = (u64)result;
        cpu->hi = (u64)(result >> 64);
        break;
    }
    case 0x1E: { /* DDIV */
        s64 rs = (s64)cpu->gpr[RS(instr)];
        s64 rt = (s64)cpu->gpr[RT(instr)];
        if (rt != 0) {
            cpu->lo = rs / rt;
            cpu->hi = rs % rt;
        }
        break;
    }
    case 0x1F: { /* DDIVU */
        u64 rs = cpu->gpr[RS(instr)];
        u64 rt = cpu->gpr[RT(instr)];
        if (rt != 0) {
            cpu->lo = rs / rt;
            cpu->hi = rs % rt;
        }
        break;
    }

    /* ALU */
    case 0x20: /* ADD */
        cpu->gpr[RD(instr)] = se32((s32)cpu->gpr[RS(instr)] + (s32)cpu->gpr[RT(instr)]);
        break;
    case 0x21: /* ADDU */
        cpu->gpr[RD(instr)] = se32((s32)cpu->gpr[RS(instr)] + (s32)cpu->gpr[RT(instr)]);
        break;
    case 0x22: /* SUB */
        cpu->gpr[RD(instr)] = se32((s32)cpu->gpr[RS(instr)] - (s32)cpu->gpr[RT(instr)]);
        break;
    case 0x23: /* SUBU */
        cpu->gpr[RD(instr)] = se32((s32)cpu->gpr[RS(instr)] - (s32)cpu->gpr[RT(instr)]);
        break;
    case 0x24: /* AND */
        cpu->gpr[RD(instr)] = cpu->gpr[RS(instr)] & cpu->gpr[RT(instr)];
        break;
    case 0x25: /* OR */
        cpu->gpr[RD(instr)] = cpu->gpr[RS(instr)] | cpu->gpr[RT(instr)];
        break;
    case 0x26: /* XOR */
        cpu->gpr[RD(instr)] = cpu->gpr[RS(instr)] ^ cpu->gpr[RT(instr)];
        break;
    case 0x27: /* NOR */
        cpu->gpr[RD(instr)] = ~(cpu->gpr[RS(instr)] | cpu->gpr[RT(instr)]);
        break;
    case 0x2A: /* SLT */
        cpu->gpr[RD(instr)] = ((s64)cpu->gpr[RS(instr)] < (s64)cpu->gpr[RT(instr)]) ? 1 : 0;
        break;
    case 0x2B: /* SLTU */
        cpu->gpr[RD(instr)] = (cpu->gpr[RS(instr)] < cpu->gpr[RT(instr)]) ? 1 : 0;
        break;

    /* 64-bit ALU */
    case 0x2C: /* DADD */
        cpu->gpr[RD(instr)] = cpu->gpr[RS(instr)] + cpu->gpr[RT(instr)];
        break;
    case 0x2D: /* DADDU */
        cpu->gpr[RD(instr)] = cpu->gpr[RS(instr)] + cpu->gpr[RT(instr)];
        break;
    case 0x2E: /* DSUB */
        cpu->gpr[RD(instr)] = cpu->gpr[RS(instr)] - cpu->gpr[RT(instr)];
        break;
    case 0x2F: /* DSUBU */
        cpu->gpr[RD(instr)] = cpu->gpr[RS(instr)] - cpu->gpr[RT(instr)];
        break;

    /* 64-bit shifts (immediate) */
    case 0x38: /* DSLL */
        cpu->gpr[RD(instr)] = cpu->gpr[RT(instr)] << SA(instr);
        break;
    case 0x3A: /* DSRL */
        cpu->gpr[RD(instr)] = cpu->gpr[RT(instr)] >> SA(instr);
        break;
    case 0x3B: /* DSRA */
        cpu->gpr[RD(instr)] = (s64)cpu->gpr[RT(instr)] >> SA(instr);
        break;
    case 0x3C: /* DSLL32 */
        cpu->gpr[RD(instr)] = cpu->gpr[RT(instr)] << (SA(instr) + 32);
        break;
    case 0x3E: /* DSRL32 */
        cpu->gpr[RD(instr)] = cpu->gpr[RT(instr)] >> (SA(instr) + 32);
        break;
    case 0x3F: /* DSRA32 */
        cpu->gpr[RD(instr)] = (s64)cpu->gpr[RT(instr)] >> (SA(instr) + 32);
        break;

    /* Traps */
    case 0x34: /* TEQ */
        if (cpu->gpr[RS(instr)] == cpu->gpr[RT(instr)])
            cpu_exception(cpu, EXC_TR);
        break;
    case 0x36: /* TNE */
        if (cpu->gpr[RS(instr)] != cpu->gpr[RT(instr)])
            cpu_exception(cpu, EXC_TR);
        break;

    default:
        fprintf(stderr, "[CPU] Unknown SPECIAL funct %02X at PC=%08llX\n",
                FUNCT(instr), (unsigned long long)(cpu->pc - 4));
        cpu_exception(cpu, EXC_RI);
        break;
    }
}

/* REGIMM opcodes (OP=0x01) */
static void exec_regimm(cpu_state_t *cpu, u32 instr) {
    switch (RT(instr)) {
    case 0x00: /* BLTZ */
        branch(cpu, (s64)cpu->gpr[RS(instr)] < 0, SIMM(instr));
        break;
    case 0x01: /* BGEZ */
        branch(cpu, (s64)cpu->gpr[RS(instr)] >= 0, SIMM(instr));
        break;
    case 0x02: /* BLTZL */
        branch_likely(cpu, (s64)cpu->gpr[RS(instr)] < 0, SIMM(instr));
        break;
    case 0x03: /* BGEZL */
        branch_likely(cpu, (s64)cpu->gpr[RS(instr)] >= 0, SIMM(instr));
        break;
    case 0x10: /* BLTZAL */
        link(cpu, 31);
        branch(cpu, (s64)cpu->gpr[RS(instr)] < 0, SIMM(instr));
        break;
    case 0x11: /* BGEZAL */
        link(cpu, 31);
        branch(cpu, (s64)cpu->gpr[RS(instr)] >= 0, SIMM(instr));
        break;
    case 0x12: /* BLTZALL */
        link(cpu, 31);
        branch_likely(cpu, (s64)cpu->gpr[RS(instr)] < 0, SIMM(instr));
        break;
    case 0x13: /* BGEZALL */
        link(cpu, 31);
        branch_likely(cpu, (s64)cpu->gpr[RS(instr)] >= 0, SIMM(instr));
        break;
    default:
        cpu_exception(cpu, EXC_RI);
        break;
    }
}

/* COP0 — System Control Coprocessor */
static void exec_cop0(cpu_state_t *cpu, u32 instr) {
    switch (RS(instr)) {
    case 0x00: /* MFC0 */
        cpu->gpr[RT(instr)] = se32((s32)cpu->cp0[RD(instr)]);
        break;
    case 0x01: /* DMFC0 */
        cpu->gpr[RT(instr)] = cpu->cp0[RD(instr)];
        break;
    case 0x04: /* MTC0 */
        cpu->cp0[RD(instr)] = se32((s32)cpu->gpr[RT(instr)]);
        if (RD(instr) == CP0_COMPARE) {
            cpu->cp0[CP0_CAUSE] &= ~(1 << 15); /* clear timer interrupt */
        }
        break;
    case 0x05: /* DMTC0 */
        cpu->cp0[RD(instr)] = cpu->gpr[RT(instr)];
        break;
    case 0x10: /* TLB/CO instructions */
        switch (FUNCT(instr)) {
        case 0x01: /* TLBR — stub */ break;
        case 0x02: /* TLBWI — stub */ break;
        case 0x06: /* TLBWR — stub */ break;
        case 0x08: /* TLBP — stub */
            cpu->cp0[CP0_INDEX] |= (1ULL << 31); /* not found */
            break;
        case 0x18: /* ERET */
            if (cpu->cp0[CP0_STATUS] & 0x4) { /* ERL */
                cpu->pc = (u32)cpu->cp0[CP0_ERROREPC];
                cpu->cp0[CP0_STATUS] &= ~0x4;
            } else {
                cpu->pc = (u32)cpu->cp0[CP0_EPC];
                cpu->cp0[CP0_STATUS] &= ~0x2; /* clear EXL */
            }
            cpu->next_pc = cpu->pc + 4;
            cpu->llbit = false;
            break;
        default: break;
        }
        break;
    default: break;
    }
}

/* COP1 — FPU (basic stubs for common ops) */
static void exec_cop1(cpu_state_t *cpu, u32 instr) {
    u32 fmt = RS(instr);

    switch (fmt) {
    case 0x00: /* MFC1 */
        cpu->gpr[RT(instr)] = se32((s32)cpu->fpr.w[RD(instr)]);
        break;
    case 0x01: /* DMFC1 */
        cpu->gpr[RT(instr)] = cpu->fpr.d[RD(instr) >> 1];
        break;
    case 0x02: /* CFC1 */
        if (RD(instr) == 0) cpu->gpr[RT(instr)] = cpu->fcr0;
        else if (RD(instr) == 31) cpu->gpr[RT(instr)] = cpu->fcr31;
        break;
    case 0x04: /* MTC1 */
        cpu->fpr.w[RD(instr)] = (u32)cpu->gpr[RT(instr)];
        break;
    case 0x05: /* DMTC1 */
        cpu->fpr.d[RD(instr) >> 1] = cpu->gpr[RT(instr)];
        break;
    case 0x06: /* CTC1 */
        if (RD(instr) == 31) cpu->fcr31 = (u32)cpu->gpr[RT(instr)];
        break;
    case 0x08: { /* BC1 */
        bool cc = (cpu->fcr31 >> 23) & 1;
        switch (RT(instr) & 3) {
        case 0: branch(cpu, !cc, SIMM(instr)); break;        /* BC1F */
        case 1: branch(cpu, cc, SIMM(instr)); break;         /* BC1T */
        case 2: branch_likely(cpu, !cc, SIMM(instr)); break; /* BC1FL */
        case 3: branch_likely(cpu, cc, SIMM(instr)); break;  /* BC1TL */
        }
        break;
    }
    case 0x10: { /* S (single) */
        u32 ft = RT(instr), fs = RD(instr), fd = SA(instr);
        switch (FUNCT(instr)) {
        case 0x00: cpu->fpr.s[fd] = cpu->fpr.s[fs] + cpu->fpr.s[ft]; break;
        case 0x01: cpu->fpr.s[fd] = cpu->fpr.s[fs] - cpu->fpr.s[ft]; break;
        case 0x02: cpu->fpr.s[fd] = cpu->fpr.s[fs] * cpu->fpr.s[ft]; break;
        case 0x03:
            if (cpu->fpr.s[ft] != 0.0f) cpu->fpr.s[fd] = cpu->fpr.s[fs] / cpu->fpr.s[ft];
            break;
        case 0x05: cpu->fpr.s[fd] = (cpu->fpr.s[fs] < 0) ? -cpu->fpr.s[fs] : cpu->fpr.s[fs]; break;
        case 0x06: cpu->fpr.s[fd] = cpu->fpr.s[fs]; break; /* MOV */
        case 0x07: cpu->fpr.s[fd] = -cpu->fpr.s[fs]; break; /* NEG */
        case 0x0D: /* TRUNC.W.S */
            cpu->fpr.w[fd] = (s32)cpu->fpr.s[fs];
            break;
        case 0x21: /* CVT.D.S */
            cpu->fpr.dbl[fd >> 1] = (double)cpu->fpr.s[fs];
            break;
        case 0x24: /* CVT.W.S */
            cpu->fpr.w[fd] = (s32)cpu->fpr.s[fs];
            break;
        default:
            if ((FUNCT(instr) & 0x30) == 0x30) { /* C.cond.S */
                bool less = cpu->fpr.s[fs] < cpu->fpr.s[ft];
                bool equal = cpu->fpr.s[fs] == cpu->fpr.s[ft];
                u32 cond = FUNCT(instr) & 0xF;
                bool result = ((cond & 4) && less) || ((cond & 2) && equal);
                cpu->fcr31 = (cpu->fcr31 & ~(1 << 23)) | (result << 23);
            }
            break;
        }
        break;
    }
    case 0x11: { /* D (double) */
        u32 ft = RT(instr), fs = RD(instr), fd = SA(instr);
        switch (FUNCT(instr)) {
        case 0x00: cpu->fpr.dbl[fd>>1] = cpu->fpr.dbl[fs>>1] + cpu->fpr.dbl[ft>>1]; break;
        case 0x01: cpu->fpr.dbl[fd>>1] = cpu->fpr.dbl[fs>>1] - cpu->fpr.dbl[ft>>1]; break;
        case 0x02: cpu->fpr.dbl[fd>>1] = cpu->fpr.dbl[fs>>1] * cpu->fpr.dbl[ft>>1]; break;
        case 0x03:
            if (cpu->fpr.dbl[ft>>1] != 0.0) cpu->fpr.dbl[fd>>1] = cpu->fpr.dbl[fs>>1] / cpu->fpr.dbl[ft>>1];
            break;
        case 0x05: cpu->fpr.dbl[fd>>1] = (cpu->fpr.dbl[fs>>1] < 0) ? -cpu->fpr.dbl[fs>>1] : cpu->fpr.dbl[fs>>1]; break;
        case 0x06: cpu->fpr.dbl[fd>>1] = cpu->fpr.dbl[fs>>1]; break;
        case 0x07: cpu->fpr.dbl[fd>>1] = -cpu->fpr.dbl[fs>>1]; break;
        case 0x0D: cpu->fpr.w[fd] = (s32)cpu->fpr.dbl[fs>>1]; break;
        case 0x20: cpu->fpr.s[fd] = (float)cpu->fpr.dbl[fs>>1]; break; /* CVT.S.D */
        case 0x24: cpu->fpr.w[fd] = (s32)cpu->fpr.dbl[fs>>1]; break;
        default:
            if ((FUNCT(instr) & 0x30) == 0x30) {
                bool less = cpu->fpr.dbl[fs>>1] < cpu->fpr.dbl[ft>>1];
                bool equal = cpu->fpr.dbl[fs>>1] == cpu->fpr.dbl[ft>>1];
                u32 cond = FUNCT(instr) & 0xF;
                bool result = ((cond & 4) && less) || ((cond & 2) && equal);
                cpu->fcr31 = (cpu->fcr31 & ~(1 << 23)) | (result << 23);
            }
            break;
        }
        break;
    }
    case 0x14: { /* W (word → float) */
        u32 fs = RD(instr), fd = SA(instr);
        switch (FUNCT(instr)) {
        case 0x20: cpu->fpr.s[fd] = (float)(s32)cpu->fpr.w[fs]; break;
        case 0x21: cpu->fpr.dbl[fd>>1] = (double)(s32)cpu->fpr.w[fs]; break;
        default: break;
        }
        break;
    }
    default: break;
    }
}

void cpu_run(cpu_state_t *cpu, u32 cycles) {
    for (u32 i = 0; i < cycles && cpu->running; i++) {
        cpu_step(cpu);
    }
}
