# DOS guest runtime

A small runtime for our DOS guest programs, any vendor's: freestanding C under the DOS/32A extender, with no
compiler's C library. It gives a register-level program what it needs: the command line, DOS files, port I/O,
PCI configuration space, physical memory mapped through DPMI, a bump allocator, a printf subset and a log that
also goes to the emulator's debug port E9h (`dos.h`).

| File | What |
| --- | --- |
| `start.asm` | the entry: aligns the stack, hands the PSP's selector to `dos_start` |
| `dos.c` | the command line, DOS files, DPMI mappings, PCI, the arena |
| `text.c` | `mem*`, `str*`, `fmt`, the log |
| `build.sh` | `build.sh OUT.EXE SOURCE.c...`: a program and this runtime, linked |

## Building

`build.sh` compiles with clang for `i386-pc-win32` (COFF objects), assembles `start.asm` with JWasm and links an
LE behind DOS/32A's stub with JWlink. A warning fails the build. It needs:

- clang with the x86 target;
- JWasm and JWlink, from [JWasm](https://github.com/ali-mosavian/JWasm) (9fd1afd1a0) and
  [JWlink](https://github.com/ali-mosavian/JWlink) (4dfdd78963), built with their `GccUnix.mak` (`JWASM`, `JWLINK`);
- DOS/32A's `stub32a.exe` (`DOS32A` names its directory); the program runs with `DOS32A.EXE` beside it.

This product uses DOS/32 Advanced DOS Extender technology (DOS/32A, Narech K.).

The toolchain follows QuickrBasic's DOS build (Ali Mosavian); none of its code is copied.
