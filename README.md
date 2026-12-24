# Swashm: Wasm 3.0 runtime, interpreted, stdlib-free C++, C API

Swashm is interpreted, not JIT, and typically runs Wasm programs ~3–11x
slower than native, or ~25x if written in Go. Wasm programs are safely
contained, optionally limited by fuel, and cannot access outside their
linear memory. The runtime is C++ but does not use the C++ standard
library, and it requires only `memcpy`, `memmove`, and `memset` from the
C standard library. Its C API allocates from caller-supplied memory
regions.

Supports the entire Wasm 3.0 specification, garbage collection included.

## Build

Only a C++20 compiler is required, GCC 12 or Clang 17 at least, but
CMake makes it simpler:

    $ cmake -B build
    $ cmake --build build/

Or just compile `src/swashm.cpp` directly. For example in [w64devkit][]:

    $ cc -std=c++20 -shared -nostartfiles -O2 -fno-math-errno \
         -o swashmd.dll src/swashm.cpp

## WASI

A separate program, `swashm-wasi`, runs WASI preview 1 programs, with
directories mounted into an airtight sandbox:

    $ cmake -B build -DSWASHM_WASI=ON
    $ cmake --build build --target swashm-wasi
    $ build/wasi/swashm-wasi -d . prog.wasm arg...

See [doc/wasi.md](doc/wasi.md). It's off by default: the library is the
point.

## Notes

At least up to LLVM 23 defaults to pre-standard Wasm exceptions. If your
Wasm program uses exceptions then you must opt into Wasm 3.0 exceptions
when building it with LLVM:

    -fwasm-exceptions -mllvm -wasm-use-legacy-eh=false

Otherwise you will get a "malformed module" error on load.


[w64devkit]: https://github.com/skeeto/w64devkit
