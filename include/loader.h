#ifndef N64EMU_LOADER_H
#define N64EMU_LOADER_H

#include "types.h"
#include "memory.h"
#include "rcp.h"
#include "cpu.h"

/* N64 ROM header (first 64 bytes) */
typedef struct {
    u8  initial_values[4];     /* PI BSD Domain 1 settings */
    u32 clock_rate;
    u32 pc;                    /* Entry point */
    u32 release;
    u32 crc1;
    u32 crc2;
    u8  reserved1[8];
    char name[20];
    u8  reserved2[4];
    u32 media_format;
    u16 cart_id;
    u8  country_code;
    u8  version;
} rom_header_t;

typedef enum {
    ROM_BIG_ENDIAN    = 0x80371240, /* .z64 */
    ROM_BYTE_SWAPPED  = 0x37804012, /* .v64 */
    ROM_LITTLE_ENDIAN = 0x40123780, /* .n64 */
} rom_format_t;

bool rom_load(bus_t *bus, const char *path);
void rom_get_header(bus_t *bus, rom_header_t *header);
void rom_hle_pif(cpu_state_t *cpu, bus_t *bus);

#endif
