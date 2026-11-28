# obsidian

An experimental Nintendo 64 research emulator written in C, targeting jailbroken PS4 via OpenOrbis homebrew SDK.

obsidian is a from-scratch LLE emulator covering the N64's VR4300 CPU (MIPS III),
Reality Coprocessor (RSP + RDP), 4 MB RDRAM and PIF/controller interface. A PC
backend (SDL2 + libcurl) provides a ROM browser that fetches and downloads titles
from an online catalog. It is a learning and reverse-engineering project, not a
playable emulator.

## Status

| area | state |
| --- | --- |
| VR4300 CPU interpreter (MIPS III integer + FPU) | working, unit-tested |
| Memory / bus (RDRAM, MMIO, ROM mapping) | working |
| ROM loader (.z64 / .v64 / .n64, byte-swap) | working |
| PIF HLE (CIC boot, controller polling) | working |
| RSP (vector unit, task dispatch) | partial |
| RDP (rasterizer, texture, blending) | partial |
| VI (video output, framebuffer scan-out) | working |
| AI / audio interface | stub |
| PI / SI (cartridge DMA, PIF DMA) | working |
| SDL2 platform (video, input, audio) | working |
| PS4 / OpenOrbis platform | stub, compiles |
| ROM catalog & downloader (libcurl) | working |

## Build

Requires a C compiler (gcc or clang), Make, SDL2 and libcurl.

```bash
make                         # builds build/n64emu (PC / SDL2)
```

For PS4 (requires OpenOrbis SDK with `$OO_PS4_TOOLCHAIN` set):

```bash
make -f Makefile PLATFORM=ps4
```

## Usage

```bash
n64emu <rom.z64>             # run a ROM directly
n64emu                       # open the ROM browser / catalog
```

The ROM browser lets you search an online catalog, download titles and launch
them from a local library.

## Layout

```
src/cpu          VR4300 interpreter, COP0/COP1, TLB
src/memory       bus, RDRAM, MMIO routing
src/rcp          RSP, RDP, VI, AI, PI, SI
src/loader       ROM loader, byte-swap, PIF HLE boot
src/platform     SDL2 backend (PC) / OpenOrbis backend (PS4)
src/menu         ROM browser, catalog fetcher, download manager
src/peripheral   controller / input mapping
include          shared headers
```

## Legal

obsidian contains no Nintendo code, firmware, keys or game data. You need your
own legally obtained ROM files. Nintendo 64 is a trademark of Nintendo; this
project is not affiliated with it.

## License

Source-available — view and study only. See [LICENSE](LICENSE).
