# Embedding swashm

This guide is for hosts: programs that load WebAssembly modules with
swashm and run them. `swashm.h` is the reference for every function;
this guide shows how the pieces fit, with code to copy. For the reasons
behind the design, see `doc/design.md`.

`tools/swashm-run.cpp` is a complete host built on the public API alone:
loading with sized arenas, both memory hooks, host functions, a linker,
fuel, Ctrl-C interrupts and backtraces. Read it beside this guide.

Every C block in this guide compiles. The `doc-embedding` CTest extracts
them into one file and builds it with `-Wall -Wextra -pedantic -Werror`:
blocks headed `// POSIX` on POSIX hosts, blocks headed `// Win32` with a
MinGW cross compiler when one is found, the rest on both. The blocks
share these headers:

```c
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swashm.h"
```

Contents:
1. Building
2. Objects and lifetimes
3. Arenas and sizing
4. The memory hook
5. Fuel and slices
6. Interrupts
7. Host functions and reentrancy
8. Traps and backtraces
9. Threading rules
10. Debugging


## 1. Building

swashm is one C++20 translation unit, `src/swashm.cpp`, with a C
interface, `swashm.h`. The host can be C or C++. The library uses no C++
runtime, so a C project links it with the C driver.

With CMake, through FetchContent or `add_subdirectory`:

```cmake
include(FetchContent)
FetchContent_Declare(swashm
  GIT_REPOSITORY https://example.com/swashm.git   # or URL, or SOURCE_DIR
  GIT_TAG        v0.6.0)
FetchContent_MakeAvailable(swashm)

add_executable(app main.c)
target_link_libraries(app PRIVATE swashm::swashm)
```

The project that fetches swashm needs a C++20 compiler (GCC 12 or Clang
17) even when it is written in C. Under FetchContent swashm configures
no tests or tools, and its warnings are not errors, even if the project
compiles everything with `-Wpedantic -Werror`. The target is always
a static library, `swashm` with the alias `swashm::swashm`. To link it
into a shared library of the project's own on Linux, or another system
with ELF, set `CMAKE_POSITION_INDEPENDENT_CODE` before adding swashm.
Without it, x86-64's linker may refuse and ask for `-fPIC`, but Arm's
links without a word, and the library then has text relocations. The
CTest `cconsumer` (`tests/cconsumer/`) is a C-only project built this
way.

Without CMake, compile the unity file with the flags it requires, then
link the object into the host:

    c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -fno-threadsafe-statics \
        -fno-stack-protector -ffp-contract=off -fno-math-errno \
        -c src/swashm.cpp

On i686 add `-msse2 -mfpmath=sse`, and for a shared library on ELF
systems `-fPIC`. Never use `-ffast-math`, not even for the program
around it: on Linux, GCC then links code that turns on flush to zero.

For Windows on x86-64, some GCC builds, such as Homebrew's MinGW, make
programs that crash if compiled for AVX, as with `-march=x86-64-v3`: they
store 32 bytes at once on a stack aligned to 16 (GCC's bug 54412).
swashm avoids it for itself, unless `-mmove-max` is given, but not for
the host's own code. For that add `-mprefer-vector-width=128`. The GCC in
w64devkit is patched, and doesn't need it.

A host in the house style can include `src/swashm.cpp` into its own unity
build (`doc/design.md` §1.3). Either way, only `swashm.h`'s names are
global: everything else is in `namespace swashm_internal`. A host that
links swashm may have its own types named like swashm's (an `Arena`, a
`Code`): they never meet, including under LTO. A host that includes
`src/swashm.cpp` may not, but for the base types it shares with swashm
under `SWASHM_HOSTBASE`: a global `Arena` makes swashm's public function
bodies ambiguous, so such a host links swashm instead.

The calling thread must be in the default floating point mode: round to
nearest even, no flush to zero, no FP exception traps. Host functions
must return normally: no C++ exception or `longjmp` may cross swashm.


## 2. Objects and lifetimes

| Object | Lives in | Valid until |
|---|---|---|
| module | the host's perm arena | the host discards perm |
| store, and everything in it | the store region | the host discards the region |
| hooked memories | the hook's blocks | `swashm_release` |
| `swashm_membytes` data | the region, or the hook | Wasm next runs or the memory grows; with a hook, the store's life |
| `swashm_Result.message` | static, or the exec | a host's trap text: the exec runs again |
| backtrace frames | the exec | the exec runs again |
| an exnref word (3.0) | the store's exception heap | see §7, Exceptions |

A module is immutable once loaded and may be instantiated in any number
of stores, on any threads; it must outlive them all. A store owns its
instances, functions, memories, tables, globals, linkers and execs, and
frees nothing individually: the host discards the whole region at once.
An exec is an execution context, a value stack and call frames with its
own fuel, and runs one call at a time.

The life of a host, in brief:

```c
// Load a module, instantiate it in a fresh store, call one export.
// Returns the status: OK, a load status, BADCALL, TRAP, a stop...
int runonce(swashm_Arena *perm, swashm_Arena scratch, swashm_Str wasm,
            swashm_Arena *region, char const *name, int arg)
{
    swashm_Load ld = swashm_load(perm, scratch, wasm, 0);
    if (!ld.module) {
        fprintf(stderr, "load: %.*s at byte %ld\n", (int)ld.message.len,
                (char *)ld.message.data, (long)ld.offset);
        return ld.status;
    }

    swashm_Store *s = swashm_newstore(region, 0);   // takes all of region
    swashm_Exec  *x = s ? swashm_newexec(s, 0) : 0;
    if (!x) {
        return SWASHM_OOM;
    }

    swashm_Result r = swashm_instantiate(x, ld.module, 0, 0);
    if (r.status) {
        return r.status;                // e.g. BADCALL: it has imports
    }

    swashm_Str    sname = {(unsigned char *)name, (swashm_Size)strlen(name)};
    swashm_Extern e     = swashm_export(r.instance, sname);
    if (e.kind != SWASHM_EXTERN_FUNC) {
        return SWASHM_BADCALL;
    }
    swashm_Val a = {SWASHM_I32, {0}};
    swashm_Val v;
    a.as.i32 = arg;
    r = swashm_call(x, e.as.func, &a, 1, &v, 1);    // types are checked
    if (r.status == SWASHM_OK) {
        printf("%d\n", v.as.i32);
    }
    return r.status;
}
```


### Several memories, memory64 and table64 (3.0)

With `SWASHM_F_MULTIMEMORY` an instance has any number of memories, and
with `SWASHM_F_MEMORY64` any memory or table may take 64-bit addresses.
The API is the same for all of them:

- `swashm_memoryof(inst, i)` is memory `i` in the module's index space,
  imports first, and 0 past the last; a host function reaches its
  caller's other memories this way. One memory may appear at several
  indexes, imported twice.
- `swashm_externtype` sets `SWASHM_ADDR64` in `flags` for an i64 memory
  or table. Sizes are pages or elements as `unsigned long long` either
  way, and `swashm_membytes`'s length is the size in bytes, which on an
  i64 memory may pass 4 GiB on a 64-bit host.
- `swashm_newmemory` and `swashm_newtable` take `SWASHM_ADDR64` in the
  type's flags, so a host can make either kind to import. Linking checks
  the address type: an i64 memory never satisfies an i32 import, nor
  the reverse (`LINKERR`).
- An i64 memory's limit is 2^48 pages, but the store's `mempages`
  caps every memory, 16 GiB by default (1 GiB on 32-bit hosts), and an
  i64 table, like any table, stops at `tableelems`, below 2^32
  elements. A table type whose minimum is 2^32 or more can't be made.
- `memory.grow` on an i64 memory returns an i64, -1 when refused, as
  `swashm_memgrow` does for any memory. Growing memory 0 or any other
  memory from a host function is safe: run() reloads its registers for
  memory 0 after every host call and every `memory.grow`.
- Speed: accesses to memory 0 with i32 addresses run at 2.0's speed.
  An access to an i64 memory 0 or to any other memory runs out of line,
  about 1.5x-1.7x slower on an access-bound loop (1.2 to 1.7 ns more
  per access on an Apple M4). Put the hot data in an i32 memory 0.

```c
// The total size in bytes of an instance's memories, counting a memory
// imported at two indexes twice, as a host function would see them.
unsigned long long allmembytes(swashm_Instance *inst)
{
    unsigned long long total = 0;
    for (int i = 0;; i++) {
        swashm_Memory *m = swashm_memoryof(inst, i);
        if (!m) {
            return total;
        }
        total += (unsigned long long)swashm_membytes(m).len;
    }
}

// An i64 memory of one page that may grow to 2^20 pages (64 GiB) if the
// store's mempages allows, for an import declared (memory i64 1 ...).
swashm_Memory *newmem64(swashm_Store *s)
{
    swashm_ExternType t = {0};
    t.kind  = SWASHM_EXTERN_MEMORY;
    t.flags = SWASHM_HASMAX | SWASHM_ADDR64;
    t.min   = 1;
    t.max   = 1ull << 20;
    return swashm_newmemory(s, &t);
}
```

## 3. Arenas and sizing

swashm never allocates on its own. It takes memory from arenas the host
lends, `{beg, end}` pairs, and either succeeds or leaves them as they
were with `SWASHM_OOM`. Three kinds of memory are involved.

**Perm**, for modules. `swashm_load` allocates the module, its
translated code and its strings from the front of `*perm`, and moves
`perm->beg` past them. Many modules can share one perm arena.

**Scratch**, for loading. Temporary work comes from the end of the
scratch arena, which is free again when `swashm_load` returns. An empty
scratch arena (`{0, 0}`) makes it borrow from the end of perm instead.

Both are bounded by the input, with the constants in `swashm.h`:

    perm    <= SWASHM_LOAD_PERM_FIXED + PERM_PER_BYTE * input bytes
    scratch <= SWASHM_LOAD_SCRATCH_FIXED
               + SCRATCH_PER_BYTE * bytes of the largest function body

So a host can size both arenas before it reads a module, and a load
can't fail with `OOM` when they are that large. A load for debugging
(§10) takes more of each, at the `_DEBUG` per-byte rates. Custom
sections other than `name`, such as DWARF's, take at most
`SWASHM_LOAD_PERM_PER_CUSTOM_BYTE` per byte, ids and sizes included,
so a host that has scanned the sections may size perm closer; the
bound above holds for any input. The input length bounds the largest
function body:

```c
typedef struct {
    swashm_Module *module;
    char          *mem;         // perm, to free with the module
} Loaded;

// Load a module into exactly the memory its bounds need, with the name
// section kept for backtraces. The scratch half is free afterwards.
Loaded loadsized(swashm_Str wasm)
{
    Loaded       r    = {0, 0};
    swashm_Size  per  = SWASHM_LOAD_PERM_PER_BYTE +
                        SWASHM_LOAD_SCRATCH_PER_BYTE;
    swashm_Size  fix  = SWASHM_LOAD_PERM_FIXED + SWASHM_LOAD_SCRATCH_FIXED;
    if (wasm.len<0 || wasm.len>(PTRDIFF_MAX - fix)/per) {
        return r;                       // too large to size
    }
    swashm_Size permlen    = SWASHM_LOAD_PERM_FIXED +
                             SWASHM_LOAD_PERM_PER_BYTE*wasm.len;
    swashm_Size scratchlen = SWASHM_LOAD_SCRATCH_FIXED +
                             SWASHM_LOAD_SCRATCH_PER_BYTE*wasm.len;
    char *mem = malloc((size_t)(permlen + scratchlen));
    if (!mem) {
        return r;
    }

    swashm_Arena      perm    = {mem, mem + permlen};
    swashm_Arena      scratch = {mem + permlen, mem + permlen + scratchlen};
    swashm_LoadConfig conf    = {0, SWASHM_LOAD_NAMES};
    swashm_Load       ld      = swashm_load(&perm, scratch, wasm, &conf);
    if (!ld.module) {
        fprintf(stderr, "load: %.*s (byte %ld)\n", (int)ld.message.len,
                (char *)ld.message.data, (long)ld.offset);
        free(mem);
        return r;
    }
    r.module = ld.module;
    r.mem    = mem;
    return r;
}
```

The bounds are worst cases; a typical module uses a fraction of perm.
A host that loads many modules can load into a large shared arena
instead, with scratch from a buffer it reuses.

By default the module copies its data segments, names and custom
sections. `SWASHM_LOAD_BORROW` points into the input bytes instead,
which saves perm, but then the input must outlive the module, and
changes to it show in those borrowed bytes. Everything else, such as
the code and the constant expressions of globals and segments, is
always the module's own.

The first field of `swashm_LoadConfig`, zero above, is the feature mask.
Zero enables every implemented feature, which includes the Wasm 3.0
features listed in `swashm.h` (`SWASHM_F_*`, such as tail calls and
extended constants), so a module using them loads. A host that must
accept exactly what a 2.0 engine accepts passes `SWASHM_F_V2`: a module
using a feature outside the mask then gets the 2.0 verdict, usually
`SWASHM_MALFORMED`. Under a mask that leaves out only GC, a module that
uses it is `SWASHM_LIMIT`, "unsupported feature: gc".

**The store region**, for everything at run time. `swashm_newstore`
takes all of the region it is given and leaves `*region` empty. Out of
it come:

- each exec: its value stack (1 MiB by default), its frame records
  (16384 of 24 bytes, 12 on 32-bit hosts) and room for `reentry` nested
  runs: about 1.4 MiB with the defaults, or less with a smaller
  `swashm_ExecConfig`. A new exec zeroes its stack, so a host that makes
  many, such as one per request, does better with small ones: with a 64
  KiB stack and 1,024 frames one takes about 4 µs, with the defaults 60;
- each instance: its functions, globals and tables, in proportion to
  what the module declares;
- tables, which grow by doubling and abandon their old storage;
- memories, unless a hook provides them (§4). A memory in the region
  grows geometrically and abandons its old blocks, so it uses up to 3
  times its final size of region. The last memory that an instance
  defines comes last in it, and grows in place, taking just its size,
  until something else takes region: another instance, a table that
  grows, a first exception, a module's first `swashm_storetype` or
  `swashm_importtype` call, even for a type that the store has. So make
  that call before you instantiate, or use `swashm_instancetype` after.

Running out of region is never unsafe: instantiation, growth or a host
constructor fails with `OOM`, and `memory.grow` or `table.grow`
returns -1. Size the region as the sum of the execs, the instances, and
3 times the memory the modules may use, cap memories and tables in
`swashm_Config` to match, and let the caps refuse the rest:

```c
typedef struct {
    char         *mem;          // the region, for the host to free
    swashm_Store *store;
} Sandbox;

// A store with its memories and tables capped, in a region from malloc.
Sandbox newsandbox(swashm_Size regionlen, unsigned long long mempages)
{
    Sandbox       sb   = {0, 0};
    swashm_Config conf;
    memset(&conf, 0, sizeof(conf));
    conf.mempages   = mempages;         // e.g. 1024 pages, 64 MiB
    conf.tableelems = 1<<20;

    sb.mem = malloc((size_t)regionlen);
    if (sb.mem) {
        swashm_Arena region = {sb.mem, sb.mem + regionlen};
        sb.store = swashm_newstore(&region, &conf);
        if (!sb.store) {
            free(sb.mem);               // too small for the store itself
            sb.mem = 0;
        }
    }
    return sb;
}

void freesandbox(Sandbox *sb)
{
    swashm_release(sb->store);          // hooked memories, if any
    free(sb->mem);                      // everything else at once
    sb->mem   = 0;
    sb->store = 0;
}
```

Discarding a region discards the store and everything in it. Nothing in
swashm keeps a pointer to a store elsewhere, so this is the whole
teardown, plus `swashm_release` when there is a hook.

**Sizing a store exactly.** A store that lives long, such as one per
document, can be sized before it exists, and then never runs out. The
sizing functions in `swashm.h` are upper bounds, computed from
configurations and modules alone without allocating:

| Function | For |
|---|---|
| `swashm_storebytes()` | the store itself |
| `swashm_execbytes(xc, conf)` | each exec |
| `swashm_instancebytes(m, conf)` | each instantiation that returns an instance, its memories at their min size unless hooked |
| `swashm_externbytes(type, conf)` | each extern the host makes (`swashm_newfunc` with its `swashm_newfunctype`, `swashm_newtable`, `swashm_newglobal`, `swashm_newmemory`, `swashm_newtag`), at its type |
| `swashm_linkerbytes(entries, namebytes)` | each linker, by the names it defines |
| `swashm_exnbytes(live, slots, roots)` | the exception heap (3.0), from the most exception bytes reachable at once, the largest payload and the exnref words a collection scans |
| `swashm_gcbytes(live, young, roots)` | the GC heap (`SWASHM_F_GC`), from the most object bytes reachable at once, the config's `gcyoung` (0 for its default) and the GC words a collection scans, your roots among them |

Their sum, with one config, holds all of these made in any order, and
calls add nothing beyond the exception and GC heaps' bounds, whatever
their outcome. So a region of exactly that size never fails with `OOM`
except where the program asks for more: `memory.grow` or `table.grow`
(which then return -1, so cap them with `mempages` and `tableelems`),
the same from your host functions (`swashm_tablegrow`, `swashm_memgrow`
without a hook, constructors), or more live exceptions than `live`
said (or more live GC objects, which a `gcmax` below the bound turns
into `OOM` sooner). Count as live the exceptions your host makes with
`swashm_newexn` while no Wasm runs in between: in one host function call
(with what you make while it is suspended), or between two calls. A
sizing function returns -1 for what the constructor or
`swashm_instantiate` would refuse whatever the store holds, such as a
bad value type, or a module whose memory or table starts above
`mempages` or `tableelems`. The bounds hold summed, not one by one, and
they are generous: the store's shared lists are charged ahead for their
doublings.

```c
typedef struct {
    char            *mem;       // the region, for the host to free
    swashm_Store    *store;
    swashm_Exec     *exec;
    swashm_Instance *inst;
    swashm_Result    init;      // the instantiation's outcome
} SizedStore;

// A store for one instance of m, which imports nothing, in a region of
// exactly the bounds' sum: the store, an exec with a 64 KiB stack, the
// instance, and an exception heap for up to live bytes of exceptions
// reachable at once, of at most 16 payload slots each (32 + 16 per
// slot bytes apiece). Calls never need more region, however long the
// store lives, unless the module grows a memory or a table, or makes GC
// objects, whose heap swashm_gcbytes bounds.
SizedStore sizedstore(swashm_Module *m, swashm_Size live)
{
    SizedStore        r;
    swashm_Config     conf;
    swashm_ExecConfig xc;
    memset(&r, 0, sizeof(r));
    memset(&conf, 0, sizeof(conf));
    memset(&xc, 0, sizeof(xc));
    conf.mempages = 1024;               // 64 MiB at most per memory
    xc.stack      = 1<<16;
    xc.frames     = 1024;

    swashm_Size parts[] = {
        swashm_storebytes(),
        swashm_execbytes(&xc, &conf),
        swashm_instancebytes(m, &conf),
        swashm_exnbytes(live, 16, 64),  // 64 exnref words in roots
    };
    swashm_Size len = 0;
    for (int i = 0; i < (int)(sizeof(parts)/sizeof(*parts)); i++) {
        if (parts[i]<0 || parts[i]>PTRDIFF_MAX-len) {
            return r;                   // refused, or too large
        }
        len += parts[i];
    }
    r.mem = malloc((size_t)len);
    if (!r.mem) {
        return r;
    }
    swashm_Arena region = {r.mem, r.mem + len};
    r.store = swashm_newstore(&region, &conf);
    r.exec  = swashm_newexec(r.store, &xc);    // these fit: no OOM
    r.init  = swashm_instantiate(r.exec, m, 0, 0);
    r.inst  = r.init.status==SWASHM_OK ? r.init.instance : 0;
    return r;
}
```

A host that makes host functions or other externs adds
`swashm_externbytes` for each, at the type it makes it with, and
`swashm_linkerbytes` for a linker. With a memory hook, pass the config
with the hook: memories then count only their records. A GC host counts
all of a module's `swashm_storetype` and `swashm_importtype` calls,
however many, as one more `swashm_instancebytes` of it, and with a cage
hook the GC heap takes no region but 32 bytes for each root that you
hold at once (§7, "Garbage collection").

`swashm-run` uses one fixed-size region (`-R`, in MiB), takes the store
from it, and reports a store region too small for its setup.


## 4. The memory hook

Without a hook, linear memories live in the store region and move when
they grow, which also means `swashm_membytes` pointers go stale. A
`swashm_Alloc` hook in `swashm_Config` gives each memory a block of its
own that never moves. The contract:

| Call | Meaning | Return |
|---|---|---|
| `alloc(ctx, 0, 0, size, max)` | reserve room for `max` bytes, commit the first `size` | the block, or null to refuse |
| `alloc(ctx, ptr, old, size, max)`, `size > old` | commit `[old, size)` in place | `ptr`, or null to refuse |
| `alloc(ctx, ptr, size, 0, max)` | release the block (from `swashm_release`) | ignored |

- `max` is the memory's declared maximum, capped by the type's limit
  (65536 pages for an i32 memory, 2^48 for an i64 one) and by
  `mempages`, in bytes, and never more than the largest multiple of
  64 KiB that fits a `swashm_Size`; the same `max` comes with every
  call for one block, so a hook can recompute its reservation instead
  of storing it. `old` and `size` are never negative or above `max`.
- Committed bytes must read as zero.
- Growth must not move the block. Returning any pointer but `ptr`
  breaks the contract, and swashm stops the program.
- Refusing is always allowed: the memory then can't be created
  (`OOM`), or `memory.grow` returns -1.
- The hook must not call into its store.
- Sizes are multiples of 64 KiB. `max` may be zero.

`max` can be large: a memory with no declared maximum gets the type's
limit, 4 GiB for an i32 memory, or `mempages` × 64 KiB if that is less
(1 GiB by default on 32-bit hosts). Reserving address space is cheap on
64-bit hosts, but a host may still reserve less and refuse growth
beyond it. On 32-bit hosts it must: 1 GiB is more than a process can
reserve more than once. The recipes below reserve `min(max, 256 MiB)`
on 32-bit hosts, and `min(max, 8 GiB)` on 64-bit ones, a cap that
matters only for memory64 (3.0), whose limit is `mempages`, 16 GiB by
default:

```c
// The address space a hook reserves for a block with this max. A
// memory never grows beyond it, so it is part of the sandbox's limits.
size_t hookreserve(swashm_Size max)
{
    size_t cap = sizeof(void *)==8 ? (size_t)1<<33 : (size_t)1<<28;
    size_t r   = (size_t)max<cap ? (size_t)max : cap;
    return r ? r : 1;                   // a max of 0 still needs a block
}
```

### POSIX: mmap and mprotect

Reserve with `PROT_NONE`, then make pages accessible as they are
committed. Fresh anonymous pages read as zero. `MAP_NORESERVE` keeps
Linux from counting the reservation against overcommit limits.

```c
// POSIX
#include <sys/mman.h>

void *mmaphook(void *ctx, void *ptr, swashm_Size old, swashm_Size size,
               swashm_Size max)
{
    size_t reserve = hookreserve(max);
    (void)ctx;
    if (!ptr) {
        if ((size_t)size > reserve) {
            return 0;
        }
        int flags = MAP_PRIVATE | MAP_ANON;
        #ifdef MAP_NORESERVE
        flags |= MAP_NORESERVE;
        #endif
        void *p = mmap(0, reserve, PROT_NONE, flags, -1, 0);
        if (p == MAP_FAILED) {
            return 0;
        }
        if (size && mprotect(p, (size_t)size, PROT_READ|PROT_WRITE)) {
            munmap(p, reserve);
            return 0;
        }
        return p;

    } else if (!size) {
        munmap(ptr, reserve);
        return 0;
    }

    if ((size_t)size > reserve ||
        mprotect((char *)ptr+old, (size_t)(size-old), PROT_READ|PROT_WRITE)) {
        return 0;
    }
    return ptr;
}
```

### Win32: VirtualAlloc reserve and commit

`MEM_RESERVE` takes address space, `MEM_COMMIT` backs it with zeroed
pages that count against the commit limit. Release frees the whole
reservation at once.

```c
// Win32
#include <windows.h>

void *virtualhook(void *ctx, void *ptr, swashm_Size old, swashm_Size size,
                  swashm_Size max)
{
    size_t reserve = hookreserve(max);
    (void)ctx;
    if (!ptr) {
        if ((size_t)size > reserve) {
            return 0;
        }
        char *p = VirtualAlloc(0, reserve, MEM_RESERVE, PAGE_NOACCESS);
        if (p && size && !VirtualAlloc(p, (size_t)size, MEM_COMMIT,
                                       PAGE_READWRITE)) {
            VirtualFree(p, 0, MEM_RELEASE);
            return 0;
        }
        return p;

    } else if (!size) {
        VirtualFree(ptr, 0, MEM_RELEASE);
        return 0;
    }

    if ((size_t)size > reserve ||
        !VirtualAlloc((char *)ptr+old, (size_t)(size-old), MEM_COMMIT,
                      PAGE_READWRITE)) {
        return 0;
    }
    return ptr;
}
```

### Fixed buffers

Without virtual memory, or to put a hard number on everything, give
each memory a buffer from a fixed pool. Buffers are reused, so the hook
zeroes what it commits.

```c
// One fixed buffer per memory, from a pool the host sets up
typedef struct {
    char        *bufs;          // count buffers of bufsize bytes, aligned
    unsigned char *used;        // count flags
    int          count;
    swashm_Size  bufsize;       // a multiple of 65536
} BufferPool;

void *poolhook(void *ctx, void *ptr, swashm_Size old, swashm_Size size,
               swashm_Size max)
{
    BufferPool *p = ctx;
    (void)max;
    if (!ptr) {
        for (int i = 0; size<=p->bufsize && i<p->count; i++) {
            if (!p->used[i]) {
                p->used[i] = 1;
                char *b = p->bufs + i*p->bufsize;
                memset(b, 0, (size_t)size);
                return b;
            }
        }
        return 0;                       // out of buffers, or too large

    } else if (!size) {
        p->used[((char *)ptr - p->bufs)/p->bufsize] = 0;
        return 0;
    }

    if (size > p->bufsize) {
        return 0;                       // memory.grow returns -1
    }
    memset((char *)ptr+old, 0, (size_t)(size-old));
    return ptr;
}

// A store whose memories come from the pool
swashm_Store *newpoolstore(swashm_Arena *region, BufferPool *pool)
{
    swashm_Config conf;
    memset(&conf, 0, sizeof(conf));
    conf.alloc    = poolhook;
    conf.allocctx = pool;
    return swashm_newstore(region, &conf);
}
```

A store with a hook must be released, `swashm_release(store)`, before
its region is discarded, or the blocks leak. The same hook shape serves
the GC heap, `swashm_Config.gcalloc`, which commits from its block's
end instead (§7, "Garbage collection"). `swashm-run` uses the
reserve-and-commit hook by default on 64-bit hosts (`-H`) and the
region on 32-bit hosts (`-r`); its tests run both.


## 5. Fuel and slices

Every exec has fuel, which Wasm spends at about one unit per
instruction, and per 32 bytes that one moves, by a fixed schedule
(`SWASHM_FUELVERSION`). A new exec has `SWASHM_FUELMAX`, 2^62, which is
unlimited in practice.

The same calls, made in the same order in a new store, spend the same fuel
on every host if these are the same, too:

- The module, and the features it is loaded with.
- The `swashm_Config` and `swashm_ExecConfig`, with `mempages` set. Its
  default is smaller on 32-bit hosts, 16,384 pages and not 262,144, and a
  `memory.grow` that it refuses isn't charged for its pages. So a host that
  wants equal fuel everywhere sets `mempages` itself.
- The region's size, with room to spare. A heap that has no more room to
  grow, for its region or `gcmax`, is collected more often, which costs
  more, and `memory.grow` and `table.grow` fail. When a region gets that
  full depends on the host's pointer size, and on whether a module is
  loaded for debugging, since its instances take `swashm_debuginfo`'s
  `nsites` bytes more each. With a `gcalloc` hook 32-bit hosts cap `gcmax`
  at 1 GiB.
- The byte order, if the module throws exceptions and holds exnrefs and
  `v128`s in the same function: a `v128` made to look like an exnref can
  keep a dead exception alive on hosts of one byte order and not the other.

One call made twice may still differ, if the module throws exceptions or
makes GC objects: whichever allocation starts a collection pays for it.
How often that is depends on the store's `gcyoung`.

When the fuel can't pay for the next step, the call stops with
`SWASHM_OUTOFFUEL` before that step, and `need` says how much the exec has
to have to get past it: what the step costs and, if a host function
stopped, what that must pay again (see below). Nothing else is lost: if
the stop is `resumable`, the exec is suspended, and the host adds fuel and
continues with `swashm_resume`, or gives up with `swashm_abandon`. While
an exec is suspended, `swashm_call`, `swashm_callraw` and
`swashm_instantiate` on it are `BADCALL`; `swashm_setfuel`, `swashm_fuel`,
`swashm_interrupt` and `swashm_backtrace` still work.

Some steps need a collection first (GC and exceptions, §7), and what one
costs, its work / 8, is known only once it is done. It is then paid for
at once, as far as the fuel goes. If the rest of the step can't be paid,
the call stops, and `need` is what is still missing. So a bulk op that
stores references into an old array (`array.fill`, `array.copy`,
`array.init_elem`) may stop twice, or more often if others allocate in the
store in between (see below): for its own cost, then for the young objects
it had to collect before it could start. The heap has changed then, but no
word the host holds through a root, global or table is lost. A call that
stops again after a grant of its `need` may still be where it was, though
it has spent some of that, if others allocated in between. Nor is one that
has spent nothing at a standstill: a host function, say, may have found no
room for its array when it ran again, and gone on without it.

So whatever its fuel, a call may first run the collections of one
allocation or throw to the end. A host that keeps calls short by giving
them little fuel should therefore set `gcmax` as well (§6 has times): with
8,000,000 live structs, calls of 1,000 units that each needed a collection
took 114 ms on an Apple M4 Max.

Where a host function returns, a collection of the exceptions that it
made (§7) is paid for in the same way. The function has done its work and
isn't called again for that. What the fuel doesn't cover then is a part of
the `need` of the call's next stop. That comes before the Wasm calls
another host function, at the latest: none is called while the exec owes
for a collection. The call stops at that instruction, and as the function
hasn't run, `call->resumed` is 0 when it does. A call that ends before it
has to pay for another step or to call a host function doesn't stop just
for this: the rest is dropped, so in small grants such a call may cost less
than in one. A function that stops itself, though, makes its exceptions
again in each run, and pays for their collection each time. So does one
that passes on the stop of a nested call that made them. `need` covers
that, but a host that adds a small fixed amount at each stop instead may
never get the call past it.

A call that fails has paid for its collections as well. When an
allocation or a throw finds no room even after one, and the fuel doesn't
cover that, the call stops like any other, resumable, with no fuel left.
A resume that brings its `need` then ends it, with `SWASHM_OOM`.

A throw (3.0, §7) may stop more often. It pays for the search for its
handler as it goes, a frame at a time, so a stop in the search has spent
the fuel there was, and `need` is what the search owes so far. The rest
is then one step, paid whole or not at all, but for a collection. A
resume goes on from where the throw stopped, also if a host function threw
the exception, which isn't called again: the total is the same however the
fuel is cut up, unless others allocate in the store in between (see
below).

A stop inside a host function (§7), at a charge of its own, at an array or
in a nested call, does lose something: the resume runs the function again
from its start, so it pays again for all that it does before that step.
(Only its throw is another matter, see above: it has returned by then.)
`need` includes what that took: its charges, arrays and nested calls, with
their collections. So a grant of `need` gets the function past the step if
it does the same again. If it does less, since it kept what it had done,
or needs no collection this time, it has fuel left, and might have got on
with less than `need`. If it does more, it may stop before that step, with
a larger `need`. A stop with `need` 0 is the function's own, and fuel may
not help: it returned `SWASHM_OUTOFFUEL` with nothing to pay on this exec,
such as for a call on another exec.

A host function that sets the exec's fuel itself does that again, too, and
`need` counts on it. It is still enough if the function sets a budget for
a part of its work and then puts its own fuel back, all of it or less what
that work took, and if it adds some or takes some off. If it takes off
more than there is, `need` is too small, but it grows with each resume
until it is enough. No grant helps a function whose budget is too small
for the work. If it puts its own fuel back before it returns the status,
`need` is 0 once that is enough for the step. If it leaves the budget's
rest in place, `need` is never 0, but more than the last grant each time,
even if that was `SWASHM_FUELMAX`. So a host whose functions may do that
needs a limit on what it grants in all, as below.

With just its `need` each time, a nested call gets on by one step for each
resume, and pays for all the steps before it again. So give it more where
you can: with twice its `need`, all resumes together cost a few times what
one would.

What a nested call spent is gone, however it ended, and its collections
are a part of that. If the fuel couldn't cover one, none is left, and the
exec owes the rest: whatever fuel it gets next, from a resume, the host
function or a debug hook, goes there first, and `need` includes it. So a
host function may swallow such a status, and Wasm go on, but not without
paying, however small the quanta. Only what is still owed when the
outermost call ends or is abandoned is forgotten.

Wasm calls no host function while the exec owes, so what a function finds
there is its own to use: a budget that it sets for a nested call doesn't
pay for what others did before. In turn, a nested call that owes and gets
to a host function ends there, with `SWASHM_OUTOFFUEL`. A host function
that gives each of several nested calls a budget of its own should set the
exec's own fuel back after each one. What that call still owes is then paid
from that, and not from the next call's budget, if there is enough. If
there isn't, `swashm_fuel` is 0 and the exec may still owe the rest, which
the next budget would pay. So charge a unit before you set that, and return
the status if it fails, as below. `swashm_charge` of 0 always succeeds. Or
give the nested calls an exec of their own.

```c
// env.pair(): call "a" and then "b", each on a budget of its own. A resume
// runs both again.
int hostpair(swashm_Call *call)
{
    swashm_Str names[] = {swashm_str("a"), swashm_str("b")};
    for (int i = 0; i < 2; i++) {
        swashm_Extern f = swashm_export(call->caller, names[i]);
        if (f.kind != SWASHM_EXTERN_FUNC) {
            return swashm_trap(call, swashm_str("pair: no such export"));
        }
        int status = swashm_charge(call, 1);    // fails if anything is owed
        if (status) {
            return status;
        }
        long long own = swashm_fuel(call->exec);
        swashm_setfuel(call->exec, 100000);
        swashm_call(call->exec, f.as.func, 0, 0, 0, 0);     // may fail
        swashm_setfuel(call->exec, own);
    }
    return SWASHM_OK;
}
```

That makes cooperative scheduling straightforward: run each guest for a
quantum of fuel, then switch. A step may need more than a quantum (a
bulk memory operation needs fuel in proportion to its length, and a host
function that runs again all that it had spent), so the budget counts the
fuel actually granted:

```c
// Run a call in turns of a quantum of fuel, granting at most budget in all.
// Between turns a scheduler could run other work. So that this can't keep
// the call where it is, each turn ends with a second grant, of just what
// the call needs by then (see below). A call that needs more than a quantum
// gets twice that for its turn, since that may be a host function's nested
// work, which starts over (see above). Returns the final status; a call
// that has used up the budget is abandoned.
int runquanta(swashm_Exec *x, swashm_Func *f, swashm_Val *args, int nargs,
              swashm_Val *results, int nresults, long long quantum,
              long long budget)
{
    long long fuel   = quantum<budget ? quantum : budget;
    long long left   = budget - fuel;
    int       second = 0;               // was the last grant a turn's second?
    swashm_setfuel(x, fuel);
    swashm_Result r = swashm_call(x, f, args, nargs, results, nresults);
    while (r.status==SWASHM_OUTOFFUEL && r.resumable) {
        second = !second && r.need;     // at once, before other work
        if (second) {
            fuel = r.need;
        } else {
            // ... other work ...
            fuel = quantum;
            if (r.need > quantum) {
                fuel = r.need<left/2 ? 2*r.need : left;
            }
        }
        fuel = fuel<left ? fuel : left;
        if (!fuel) {                    // or no quantum, and need is 0
            swashm_abandon(x);          // the exec is idle again
            break;
        }
        left -= fuel;
        swashm_setfuel(x, fuel);        // replaces the last grant's rest
        r = swashm_resume(x);           // results are filled on success
    }
    return r.status;
}
```

The last grant may be less than `need`, but the call may still get on: a
host function that goes on from where it was doesn't pay again for what it
has done, while its `need` has all that its last run took. For the same
reason the turns of such a function double, far past the quantum if its
work is long. Where that matters, let the guest call it for a part of the
work at a time.

The execs of a store share its heaps. If another one, or the host,
allocates while a call is stopped, the room that a collection made for the
call may be gone by its resume, and the grant goes to the next collection.
A call can pay for one after the other like that and never get on. So end
each turn with a second grant, of just the call's new `need`, before
anything else runs in the store. The room is still there then, so every
turn gets on, whatever the quantum and the size of the heaps, even if the
code means harm. Do that after every turn: nothing tells whether a call is
where it was, and one that owes nothing pays only for its next step. Turns
that `swashm_interrupt` ends (§6) need it as well, however much fuel there
is: resume the call once more at once.

Without the second grant, a quantum has to cover a collection together
with the step that needs it. A unit for every 4 bytes that the store may
take does.

A host function pays for its own work with `swashm_charge`, which takes
fuel or returns `SWASHM_OUTOFFUEL` for the host function to return at
once (§7).

Fuel is prepaid per basic block and not refunded: a trap or stop
forfeits what was paid for the code it skipped. A stop lands at the
instruction that could not be paid for, which the backtrace shows (§8).

**Slices.** The fuel counter the interpreter decrements is not the
exec's whole balance: it takes the fuel in slices
(`swashm_ExecConfig.slice`, 2^20 by default) and refills between them.
The refill is where interrupts are checked (§6), so the slice bounds
the interrupt latency, at a small cost per refill. Slices don't change
the fuel spent or where a stop lands; `swashm_fuel` reports the exact
balance at any time.


## 6. Interrupts

`swashm_interrupt(exec)` asks a running exec to stop. The request is
one atomic store, so it may come from any thread, or from a signal
handler, at any time while the store's region exists. The exec checks
it at the next slice refill and stops with `SWASHM_INTERRUPTED`, within
about one slice of instructions.

An instruction that has begun is finished first. That matters most for
one that collects (GC and exceptions, §7): a collection takes longer the
more is alive in the store, which `swashm_Config.gcmax` and the region
bound. An Apple M4 Max goes through 100 MiB of small objects in about 0.2
s if most lie close to what they refer to, in 1.5 s if they are lists in
random order, and in 5 s in the worst case found so far; 256 MiB of that
take 13 s. (With a `swashm_Config.gcyoung` as large as `gcmax` those are 6
and 17 s.) Fuel doesn't show it: the last costs two and a half times the
first's. So if a call must stop within a certain time, whatever its module
does, choose a `gcmax` whose worst takes less.

An interrupt is a stop like running out of fuel: when `resumable`, the
exec is suspended and `swashm_resume` continues it as if nothing had
happened, spending exactly the fuel an uninterrupted run would, unless
others allocated in the store in between (§5). The interrupt stop clears
the request; no other stop does. A request still pending when the exec
stops for another reason (a yield, or out of fuel) or returns, or made
while the exec is idle, stays pending and stops the next resume or call at
its first refill, so a host that interrupts by timer, and can't be sure
the call is still running, should expect a stale request and resume
through it:

```c
// POSIX
#include <pthread.h>
#include <time.h>

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t  cond;
    swashm_Exec    *exec;
    struct timespec deadline;
    int             done;       // the call returned: stand down
    int             fired;      // the deadline passed: interrupted
} Watchdog;

static void *watchdog(void *arg)
{
    Watchdog *w = arg;
    pthread_mutex_lock(&w->lock);
    while (!w->done && !w->fired) {
        if (pthread_cond_timedwait(&w->cond, &w->lock, &w->deadline)) {
            w->fired = 1;               // timed out
            swashm_interrupt(w->exec);
        }
    }
    pthread_mutex_unlock(&w->lock);
    return 0;
}

static int fired(Watchdog *w)
{
    pthread_mutex_lock(&w->lock);
    int r = w->fired;
    pthread_mutex_unlock(&w->lock);
    return r;
}

// Call with a wall-clock limit. A stop from an earlier call's watchdog
// is resumed through; this call's own interrupt abandons it.
swashm_Result calltimed(swashm_Exec *x, swashm_Func *f,
                        swashm_Val *args, int nargs,
                        swashm_Val *results, int nresults, int seconds)
{
    Watchdog w;
    memset(&w, 0, sizeof(w));
    pthread_mutex_init(&w.lock, 0);
    pthread_cond_init(&w.cond, 0);
    w.exec = x;
    clock_gettime(CLOCK_REALTIME, &w.deadline);
    w.deadline.tv_sec += seconds;

    pthread_t thread;
    int       started = !pthread_create(&thread, 0, watchdog, &w);
    swashm_Result r = swashm_call(x, f, args, nargs, results, nresults);
    while (r.status==SWASHM_INTERRUPTED && r.resumable && !fired(&w)) {
        r = swashm_resume(x);           // a stale request
    }
    if (r.status==SWASHM_INTERRUPTED && r.resumable) {
        swashm_abandon(x);              // out of time
    }

    if (started) {
        pthread_mutex_lock(&w.lock);
        w.done = 1;
        pthread_cond_signal(&w.cond);
        pthread_mutex_unlock(&w.lock);
        pthread_join(thread, 0);
    }
    pthread_cond_destroy(&w.cond);
    pthread_mutex_destroy(&w.lock);
    return r;
}
```

For a deadline in Wasm work rather than wall time, use fuel: it is
deterministic and needs no thread.

Ctrl-C is the other common source. On POSIX, from a signal handler:

```c
// POSIX
#include <signal.h>

static swashm_Exec *volatile sigexec;

static void onsigint(int sig)
{
    (void)sig;
    swashm_interrupt(sigexec);          // async-signal-safe
}

void interruptonsigint(swashm_Exec *x)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = onsigint;
    sa.sa_flags   = SA_RESETHAND;       // a second Ctrl-C kills
    sigexec = x;
    sigaction(SIGINT, &sa, 0);
}
```

On Windows the console runs its control handler on a thread of its own,
which is also fine:

```c
// Win32
static swashm_Exec *volatile ctrlexec;

static BOOL WINAPI onctrl(DWORD type)
{
    if (type==CTRL_C_EVENT && ctrlexec) {
        swashm_interrupt(ctrlexec);
        return TRUE;
    }
    return FALSE;
}

void interruptonctrlc(swashm_Exec *x)
{
    ctrlexec = x;
    SetConsoleCtrlHandler(onctrl, TRUE);
}
```

`swashm_interrupt(0)` does nothing, as does a pointer to anything but
an exec. A host function that interrupts its own exec stops it at the
exec's next refill: the first fuel check after the host function
returns, or where it throws, unless the host function first makes a
nested call on the exec, which then stops with `SWASHM_INTERRUPTED`, not
resumable (§7).


## 7. Host functions and reentrancy

A host function receives a `swashm_Call` and works in place on the
value stack: arguments arrive in `slots`, one 64-bit slot per value (two
for a v128), and results go back in the same slots. The encoding is in
`swashm.h` at `swashm_Call`: i32 and f32 in the low 32 bits, i64 and
f64 in all 64, functions as pointers, externrefs as
`swashm_externref` words.

Treat an externref's payload as an untrusted handle, such as an index
into a table of yours that you check, not as a pointer to follow. Wasm
can keep one past the life of what it named, or pass it where you expect
another kind. And should a bug in swashm ever let a module make up a
word, a checked handle limits the damage to what that module may use
anyway. (Through 0.5.0 a module could: two faults in the garbage
collector.)

A host function reaches its caller's memory through the caller's
instance. Treat every address from Wasm as untrusted, and check it
against the memory's current size:

```c
// env.print(ptr: i32, len: i32): write caller memory to stdout
int hostprint(swashm_Call *call)
{
    unsigned long long ptr = (unsigned)call->slots[0];
    unsigned long long len = (unsigned)call->slots[1];
    swashm_Str mem = swashm_membytes(swashm_memoryof(call->caller, 0));
    if (ptr>(unsigned long long)mem.len ||
        len>(unsigned long long)mem.len-ptr) {
        return swashm_trap(call, swashm_str("print: out of bounds"));
    }

    // Pay before any effect: on OUTOFFUEL the call is retried later
    int status = swashm_charge(call, 1 + (long long)len/16);
    if (status) {
        return status;
    }
    fwrite(mem.data+ptr, 1, (size_t)len, stdout);
    return SWASHM_OK;
}
```

A host function returns `SWASHM_OK`, a trap from `swashm_trap` (its
message is copied, up to 255 bytes), or a stop: `SWASHM_YIELDED`,
`SWASHM_OUTOFFUEL` or `SWASHM_INTERRUPTED`. A stop suspends the exec
*before* the host call. On `swashm_resume` the host function runs again
from the start, with `call->resumed` set, so it must not repeat effects
it already had. Its arguments are still in the slots then, unless it
wrote over them: results go in the same slots, so write them only once
nothing can stop the function any more. It may also pass on any status
from a nested call (see below), such as `SWASHM_EXHAUSTED` or
`SWASHM_OOM`, which ends the outer call with that status; in a start
function, one instantiation can't report becomes a trap. A value that is
not a status becomes a trap.

Host functions are made per store and provided as imports, in module
order to `swashm_instantiate`, or by name through a linker:

```c
// Define env.print in a linker, then instantiate a module with it
swashm_Result instantiatewithprint(swashm_Exec *x, swashm_Store *s,
                                   swashm_Module *m, swashm_Extern *imports,
                                   swashm_Size cap)
{
    swashm_Result    r;
    swashm_Type      params[2] = {SWASHM_I32, SWASHM_I32};
    swashm_FuncType *type      = swashm_newfunctype(s, params, 2, 0, 0);
    swashm_Func     *print     = type ? swashm_newfunc(s, type, hostprint, 0)
                                      : 0;
    swashm_Linker   *l         = print ? swashm_newlinker(s) : 0;
    memset(&r, 0, sizeof(r));
    r.import = -1;
    r.status = SWASHM_OOM;
    if (!l) {
        return r;
    }

    swashm_Extern e;
    e.kind    = SWASHM_EXTERN_FUNC;
    e.as.func = print;
    r.status  = swashm_define(l, swashm_str("env"), swashm_str("print"), e);
    if (r.status) {
        return r;
    }
    r = swashm_resolve(l, m, imports, cap);   // LINKERR names the import
    if (r.status) {
        return r;
    }
    return swashm_instantiate(x, m, imports, swashm_importcount(m));
}
```

`user` in `swashm_newfunc` is passed back as `call->user`, for host
state. Without a hook, the pointer from `swashm_membytes` is valid only
until Wasm runs again or the memory grows; fetch it again after a
reentrant call.

**Reentrancy.** A host function may call Wasm: on `call->exec`, which
nests the call inside the current one, or on any other exec of the same
store. Nesting is limited by `swashm_Config.reentry` (32 runs, counting
the outermost) and by the exec's stack and frames; beyond them a call
fails with `SWASHM_EXHAUSTED`. Each nested run also takes native stack:
about 600 bytes of swashm's at `-O2` (up to 4 KiB at `-O0`), plus the
host function's own frames. Nothing checks it, so size `reentry` to
the stack of the thread that makes the calls; the default needs well
under 200 KiB.

A stop inside a nested call can't be resumed there: the nested call
returns the stop with `resumable` 0 and its frames are gone. (A call on
another, idle exec is that exec's outermost: its stop suspends it as
usual, `resumable` 1, until resumed or abandoned.) The host
function decides what that means. Returning the same status stops the
outer call before the host call, resumably, and resuming runs the host
function again with `resumed` set:

```c
// env.foreach(n: i32): call the caller's export "visit" for 0..n-1.
// A stop or trap in a visit passes through; after a resume the loop
// starts over, so visits must be idempotent (or progress kept in user
// state), and those made again are paid for again. The stop's need counts
// all that were made (§5).
int hostforeach(swashm_Call *call)
{
    swashm_Extern visit = swashm_export(call->caller, swashm_str("visit"));
    if (visit.kind != SWASHM_EXTERN_FUNC) {
        return swashm_trap(call, swashm_str("foreach: no visit export"));
    }
    int n = (int)(unsigned)call->slots[0];
    for (int i = 0; i < n; i++) {
        swashm_Val    arg = {SWASHM_I32, {0}};
        arg.as.i32 = i;
        swashm_Result r = swashm_call(call->exec, visit.as.func, &arg, 1, 0, 0);
        if (r.status) {
            return r.status;            // trap, exhaustion, or a stop
        }
    }
    return SWASHM_OK;
}
```

While a host function runs, its exec is running: `swashm_resume` and
`swashm_abandon` on it are `BADCALL` and no-ops, and the memory hook may
not call into the store at all.


### Typed function references (3.0)

With `SWASHM_F_FUNCREFS` a module may use `(ref $t)` and `(ref null $t)`,
references to functions of a type `$t`, and declare function types as
subtypes of others (`sub`, `sub final`, `rec`). At the API:

- **Concrete types are store-relative.** `swashm_reftype(ft, nullable)`
  makes `(ref $t)`, or `(ref null $t)`, for a function type of the
  store; build them only this way, or from a module's type index with
  `swashm_storetype` (3.0). `ft` may come from
  `swashm_newfunctype` or, for a type only a module defines (a `sub`
  type, a recursive one), from `swashm_functypeof` on one of its
  functions. Host function types, `swashm_newtable` and
  `swashm_newglobal` take them, and `swashm_externtype`,
  `swashm_signature`, `swashm_globalget` and `swashm_tableget` report
  them so. `(ref func)` is `SWASHM_FUNCREF | SWASHM_NONNULL`.
- **Module introspection is module-relative.** `swashm_importinfo`,
  `swashm_exportinfo` and `swashm_modulesig` give a concrete type's
  index in the module's type section (`type >> 32`), the same type in
  another module or store being another index. `swashm_modulesig`
  reads that type's own signature, module-relative too.
- **Values have exactly their slot's type.** A `swashm_Val` for a
  `(ref null $t)` parameter has that type, not `funcref` nor a
  subtype's, and its `as.func` is null or a function of this store whose
  type is `$t` or a declared subtype of it; null needs a nullable type.
  Anything else is `BADCALL` (`swashm_call`, `swashm_callraw`,
  `swashm_globalset`, `swashm_tableset`), -1 (`swashm_tablegrow`) or 0
  (`swashm_newtable`, `swashm_newglobal`). In slots a concrete
  reference is a `swashm_Func` pointer, as a funcref is.
- **Host results are checked.** A host function returning a null or a
  function of the wrong type for a `(ref $t)` result traps, "host
  function returned an invalid reference".
- **Imports match by subtyping where 3.0 does:** a function whose type
  is the import's or a declared subtype of it, an immutable global of a
  subtype of its type; a mutable global's type and a table's element
  type must be equal. Types made by `swashm_newfunctype` are final and
  have no supertypes, so a host function matches an import of exactly
  its signature, written as a plain `(func ...)`; for a `sub` type, make
  the host function with that type, from `swashm_functypeof`, or before
  any instance exists from `swashm_importtype` (3.0, "Garbage
  collection" below), which also serves a type declared in a rec group.
- **Non-nullable tables** start with every element set: a module's by
  its initializer, a host's by `swashm_newtable`'s `init`, which must
  then be non-null, as must `swashm_tablegrow`'s.

```c
// env.apply(f: (ref null $t)) -> i32, where $t is the type of a
// module's (func (result i32)) passed as proto: call f, trapping on null
int hostapply(swashm_Call *call)
{
    swashm_Func *f = (swashm_Func *)(uintptr_t)call->slots[0];
    if (!f) {
        return swashm_trap(call, swashm_str("apply: null function"));
    }
    swashm_Val    v;                    // $t or a subtype: one result
    swashm_Result r = swashm_call(call->exec, f, 0, 0, &v, 1);
    if (r.status) {
        return r.status;
    }
    call->slots[0] = (unsigned)v.as.i32;
    return SWASHM_OK;
}

// The host function for an import (func (param (ref null $t)) (result
// i32)), $t being proto's type; 0 on OOM or a bad proto
swashm_Func *newapply(swashm_Store *s, swashm_Func *proto)
{
    swashm_Type      param  = swashm_reftype(swashm_functypeof(proto), 1);
    swashm_Type      result = SWASHM_I32;
    swashm_FuncType *type   = param ? swashm_newfunctype(s, &param, 1,
                                                         &result, 1) : 0;
    return type ? swashm_newfunc(s, type, hostapply, 0) : 0;
}
```


### Exceptions (3.0)

With `SWASHM_F_EXCEPTIONS` (which brings `SWASHM_F_FUNCREFS`) a module
may declare, import and export tags, and throw and catch exceptions
(`throw`, `throw_ref`, `try_table`). At the API:

- **Tags are objects.** `swashm_newtag(s, type)` makes a tag of a
  function type with no results, its parameters the exception's
  arguments. Each call makes a distinct tag, and a module makes one per
  `tag` it defines in each instance: a tag is its own identity, which
  imports and exports share, and `catch` compares. A tag import takes a
  tag of the identical type (`LINKERR` "incompatible import type"
  otherwise). `swashm_externtype` and module introspection report a
  tag's type in `sig`, kind `SWASHM_EXTERN_TAG`.
- **Exceptions are words.** An exnref, type `SWASHM_EXNREF` (or with
  `SWASHM_NONNULL`, `(ref exn)`), is a handle into the store's
  exception heap, 0 for null. The heap collects exceptions nothing can
  reach, so every word the host passes in is checked first: a stale or
  forged word is refused (`BADCALL`, 0 or -1, as each function says),
  never followed, and can never name a later exception. A word means
  something only in the store that made it: passing it to another
  store is a misuse, still never followed, but it may name an
  unrelated exception there.
  `swashm_exntag` and `swashm_exnargs` read one.
- **How long a word stays valid.** As long as Wasm can reach its
  exception (a global, a table, a frame, an exception in flight), and
  otherwise: `swashm_Result.exn` until its exec runs again (a call, a
  resume or a start function), or a host function on it returns
  `SWASHM_OK`, or throws and Wasm catches it, but not when that function
  only gives `swashm_throw` another exception; one that `swashm_newexn`
  made inside a host function of the same store, while that store runs
  it, until that function returns; any other until Wasm next runs in the
  store. Copy out what you need before then, or store the word in an
  exnref global or table, which keeps it alive.
- **Uncaught** exceptions end a call with `SWASHM_EXCEPTION` and the
  exception in `swashm_Result.exn`. Like a trap, it discards the call's
  frames and is never resumable; a trap is never caught.
- **Throwing from a host function.** `swashm_newexn(s, tag, args, n)`
  makes an exception, its arguments checked against the tag's type
  (it never collects, so it invalidates no word you hold), and
  `return swashm_throw(call, exn)` throws it at the call site, where
  Wasm may catch it. A stale word makes `swashm_throw` return
  `BADCALL`, which traps if returned. A nested call on the same exec
  that ends with `SWASHM_EXCEPTION` may be passed on by returning its
  status: the exception is rethrown at the call, as it is. One on
  another exec must go through `swashm_throw(call, r.exn)`. Returning
  `SWASHM_EXCEPTION` with nothing pending traps.
- **Host results** of type exnref are checked like references: a stale
  word, or null for `(ref exn)`, traps "host function returned an
  invalid reference".
- **Fuel.** A throw pays a unit for every frame it unwinds, every catch
  clause it examines, and every `try_table` it comes across that has no
  clauses or has already ended, plus the landing's cost, with a unit for
  every 4 slots of values that the catch's label takes; making an
  exception object costs its size / 32 (an object is made only for
  `catch_ref`, `catch_all_ref` or an uncaught `throw`), and the
  collections the throw needed their work / 8. It pays for the search
  as it goes, so a throw the fuel can't pay spends what it can on the
  search and on its collections, changes nothing else, and stops with
  `SWASHM_OUTOFFUEL`, resumable, perhaps several times (§5). An
  interrupt stops it in the search too. That is so for what a host
  function throws as well: a resume goes on with the throw, and doesn't
  call the function again. Only in a nested call, which can't resume,
  does an interrupt let such a throw go on to its catch, for about a slice
  of searches at most.
- **Region.** The heap takes 16 KiB blocks from the store region and
  reuses them, so its use is a high-water mark within
  `swashm_exnbytes(live, slots, roots)` (§3, "Sizing a store exactly").
  Exceptions you make with `swashm_newexn` and drop are collected, past a
  threshold, by a later throw, when a host function called from Wasm
  returns, or, free of fuel, when the next outermost call of a Wasm
  function starts. In the first two the Wasm pays, as for a collection of
  its own (§5): one goes through the whole GC heap too, if a struct or
  array type of the store has an exnref field. What it can't pay as your
  function returns it owes, and it stops for that at its next step or
  before the next host function it calls. A throw that finds no room even
  after collecting ends the call with `SWASHM_OOM`, not resumable, once it
  has paid for that (§5); the exec is idle and the store usable.

```c
typedef struct {
    swashm_Store *store;
    swashm_Tag   *tag;              // (param i32)
} FailTag;

// env.fail(code: i32): throw an exception of the tag in user, a
// FailTag, with code as its argument, for Wasm to catch
int hostfail(swashm_Call *call)
{
    FailTag   *ft  = (FailTag *)call->user;
    swashm_Val arg = {SWASHM_I32, {0}};
    arg.as.i32 = (int)(unsigned)call->slots[0];
    unsigned long long exn = swashm_newexn(ft->store, ft->tag, &arg, 1);
    if (!exn) {
        return swashm_trap(call, swashm_str("fail: out of memory"));
    }
    return swashm_throw(call, exn);
}

// Call f; if it ends with an uncaught exception of tag, return its i32
// argument in *code, and SWASHM_EXCEPTION
int callcatching(swashm_Exec *x, swashm_Func *f, swashm_Tag *tag,
                 swashm_Store *s, int *code)
{
    swashm_Result r = swashm_call(x, f, 0, 0, 0, 0);
    if (r.status==SWASHM_EXCEPTION && swashm_exntag(s, r.exn)==tag) {
        swashm_Val arg;
        if (swashm_exnargs(s, r.exn, &arg, 1) == 1) {
            *code = arg.as.i32;     // copied out: r.exn dies on the next call
        }
    }
    return r.status;
}
```


### Garbage collection (3.0)

With `SWASHM_F_GC` a module may define struct and array types and
allocate objects of them (`struct.new`, `array.new` and their kin,
also in constant expressions), and use `i31ref`, `anyref`, `eqref`,
`structref`, `arrayref` and the conversions between `anyref` and
`externref`. The objects live in the store's GC heap, at the back of
the store region or in a block from a hook (below), which a compacting
collector tidies when Wasm allocates.
At the API:

- **One kind of module per store.** A store takes modules loaded with
  `SWASHM_F_GC` (features 0 includes it) that use GC, with a struct or
  array type or a GC instruction, or modules loaded without the bit,
  not both: the first such instantiation decides, and instantiating
  the other kind is `SWASHM_BADCALL`, changing nothing. Keep separate
  stores for the two kinds. A module loaded with `SWASHM_F_GC` that
  uses no GC, such as any 2.0 module loaded with features 0, goes in
  either kind of store and decides nothing, so a host that mixes
  features 0 with an explicit mask like `SWASHM_F_V2` keeps working.
- **GC values are words** in `swashm_Val.as.ref`, of the GC type codes
  (`SWASHM_ANYREF`, `SWASHM_EQREF`, `SWASHM_I31REF`,
  `SWASHM_STRUCTREF`, `SWASHM_ARRAYREF`, `SWASHM_NULLREF`, a module's
  concrete struct or array types) or, externalized, of an externref
  type: 0 is null, an i31 is `swashm_i31(v)`, read back with
  `swashm_i31value(word, issigned)`, and a struct or array is an object
  of the store's heap. The host reads and writes the elements of
  numeric arrays and makes arrays (below); for structs and arrays of
  references, export Wasm functions that do the work.
  `swashm_gckind(s, word)` says which a word is, or -1 for a word that
  is no GC value of the store.
- **Checked at the boundary.** Every word the host passes in (call
  arguments, globals, tables, host function results) is checked
  against the heap and the type: a word outside the heap, misaligned,
  without an object header, or of an object not of the type is refused
  with `BADCALL`, or traps "host function returned an invalid
  reference" as a result. A stale word that still looks like an object
  of the right type is not caught: it may name another object of the
  store, which is memory safe but meaningless.
- **How long a word stays valid.** Objects move when the heap
  collects, which happens only while Wasm runs, at an allocation. So a
  word you get (a call's results, a global or table read, a host
  function's arguments) stays valid until Wasm next runs in its store.
  An array view (below) lasts exactly as long as its word.
  Keep a word longer with `swashm_root(s, word)`, which returns a root,
  then read the current word with `swashm_rootget(s, root)` and drop
  the root with `swashm_unroot(s, root)`; or store the word in a GC
  global or table, which Wasm keeps current. Any GC word may be rooted,
  null and i31 included.
- **Constant expressions** allocate at instantiation: global
  initializers, table initializers (once per table), and the items of
  element segments of GC types, which are all evaluated once, before
  any active segment is applied, so `array.new_elem` and `table.init`
  see the same objects every time. A GC allocation that finds no room
  there ends the instantiation with `SWASHM_TRAP`, `SWASHM_TRAP_HOST`
  "out of memory in an initializer", and a failed instance, like a
  trap in an active segment.
- **Region and limits.** The heap starts with 64 KiB (about 87 KB of
  region with the collector's reserve) when the store first needs it:
  at the instantiation of a module with a struct or array type, else
  at the first allocation. Wasm's first allocation then claims room
  for the young generation too, about 400 KB with the defaults, or
  all the region has left if that is less: later instantiations,
  `memory.grow` and host objects then find no room and are
  `SWASHM_OOM`. Size the region with the sizing functions below,
  which count it, or set a smaller `gcyoung` or `gcmax`. A store whose
  modules have no such type and allocate nothing, such as every 1.0 or
  2.0 module loaded with the default features, takes no region for it.
  The heap grows from the back of the region, up to
  `swashm_Config.gcmax` bytes (0: the region's room, at most 4 GiB), or
  with a cage hook (below) in the hook's block, taking no region. An
  allocation that finds no room even after a collection ends the call
  with `SWASHM_OOM`, not resumable, once it has paid for that (§5); the
  exec is idle and the store usable. `swashm_gcbytes(live, young, roots)`
  bounds the heap's region over the store's life (§3, "Sizing a store
  exactly"): pass the store's `swashm_Config.gcyoung` as `young`, 0 for
  the default.
- **Generations.** The collector is generational. Objects made since
  the last collection are young; each time Wasm has allocated about
  `swashm_Config.gcyoung` bytes (0: 256 KiB) a minor collection marks
  and moves only the young objects, and every survivor becomes old.
  The whole heap is collected, a major collection, only when the old
  objects outgrow twice what the last major one kept (at least 64 KiB
  more, and 8 bytes per root word). Most objects die young, so minor
  collections are short. A larger `gcyoung` collects less often and
  takes about that many more bytes of region; a smaller one fits a tight
  region but collects more often, and each collection costs fuel.
  Nothing changes for the host: a word is valid until Wasm next runs,
  a root keeps one for good, and a GC global or table keeps its words
  current, however you store them (`swashm_globalset`,
  `swashm_tableset`, `swashm_tablegrow`, the constructors' initial
  values): swashm notes every young word put there, so no word the host
  stores is lost to a minor collection.
- **Fuel.** An allocation pays its object's bytes / 32, and the
  collections it causes their work / 8, even if they make no room. A bulk
  op on an old array that collects first may stop more than once (§5).
- **A module's types, for checking.** `swashm_moduletype(m, typeidx)`
  says what a type of the module is: `SWASHM_DEF_FUNC`,
  `SWASHM_DEF_STRUCT` with its `nfields`, or `SWASHM_DEF_ARRAY` with
  `mut` and `elem`, the element's storage type: a value type (a
  concrete one module-relative, as from `swashm_modulesig`), or
  `SWASHM_I8` or `SWASHM_I16` for packed elements, which are never
  value types. Every type also says whether it is `final`, how many
  types its rec group holds (`ngroup`) and its declared supertype's
  index (`super`, -1 for none). `kind` is 0 for an index out of range.
  `swashm_Port.typeidx` gives an import's or export's type index, for
  a function or a tag (-1 otherwise). Check an import's or export's
  types with it before relying on an array's layout.
- **Types for host signatures.** A concrete struct or array type is
  store-relative, like a function type, and `swashm_storetype(s, m,
  typeidx, nullable)` makes it from the module's type index: `(ref
  $t)`, or `(ref null $t)`, for `swashm_newfunctype`,
  `swashm_newglobal` and `swashm_newtable` wherever the module's values
  pass. It registers the type's rec group in the store, and every group
  before it, as instantiating the module would, so it is the very type
  the module's instance uses, whether you call it before instantiating
  or after. It returns 0 on OOM, for an index out of range, for a
  module the store can't take (one kind per store, above, or a memory
  or table over the config's limits), and for LIMIT's "module too
  complex". Any of a module's types decides the store's kind, as
  instantiating the module would.
- **Imports declared in rec groups.** `swashm_newfunctype` makes a
  final type alone in its rec group, which matches an import only of a
  plain `(func ...)` type. Compilers often put a function type in a
  rec group with struct types, or declare it as a `sub` type; such a
  type is a different one, and a host function made with
  `swashm_newfunctype` fails to link. Take the type from the module
  instead: `swashm_importtype(s, m, i)` returns the type of function or
  tag import `i`, registered as by `swashm_storetype`, for
  `swashm_newfunc` or `swashm_newtag`; it matches the import exactly
  (for a plain type it is the type `swashm_newfunctype` makes). 0 for
  an import that is no function or tag, or as above. To call it only
  where it's needed, test the import's type: when
  `swashm_moduletype(m, port.typeidx)` is `final`, with `ngroup` 1 and
  `super` -1, `swashm_newfunctype` makes the same type, given the
  signature with each concrete type translated by `swashm_storetype`
  (its index from the type's high 32 bits, nullable when
  `SWASHM_NONNULL` is clear), as for any host signature.
- **Sizing those.** Count all of a module's `swashm_storetype` and
  `swashm_importtype` calls, however many, as one more
  `swashm_instancebytes(m, conf)` of it (§3): each type is registered
  once per store, and each call checks only what it adds. The store
  remembers how far it has come with each module, so a call per import
  costs no more in all than a call for the last type.
- **Numeric arrays, in place.** `swashm_arrayview(s, word)` returns
  `{data, len, size, mut}` for an array of i8, i16, i32, i64, f32, f64
  or v128 elements: `len` elements, contiguous and `size` bytes apart
  (1, 2, 4, 8, 16), in the host's byte order (a v128 as its 16-byte
  little-endian image), aligned only to 4 bytes, so copy wider elements
  with `memcpy`. Write them only when `mut`. `data` is null for null, a
  struct, an array of references, or a word that names no array of the
  store. Objects move only while Wasm runs, so the view is good until
  Wasm next runs in the store: any call or resume, a nested call from
  a host function included. Take a fresh view after that, through a
  root if you keep the array.
- **Making arrays.** `swashm_newarray(call, type, len)` makes an array
  of a concrete array type from `swashm_storetype`, its elements zero
  (null for references), and returns `{word, status}`. From a host
  function pass its `swashm_Call`; between calls, a `swashm_Call` with
  only `exec` set. It never collects, so the words and views you hold
  stay valid: the heap grows instead, up to `gcmax`, and Wasm's next
  allocation may collect. The new word lasts until Wasm next runs in
  the store, like any other: return it, pass it, store it in a GC
  global or table, or root it. The exec pays the array's bytes / 32 in
  fuel; with too little, nothing is made and the status is
  `SWASHM_OUTOFFUEL`. A host function returns that status to stop the
  call, and the exec calls it again on resume (`call->resumed` set). It
  then pays for its arrays again (§5), and makes them again, while the
  first ones stay in the heap until Wasm next collects. So charge for
  other work first, then make the arrays, and do what must not happen
  twice last. Between calls, add fuel and retry. `SWASHM_OOM` past
  `gcmax` or the heap's room, or when the cage hook refuses;
  `SWASHM_BADCALL` in a store not yet of the GC kind, for a type that is
  no array type of the store, for a negative `len`, or for an array of
  non-nullable references with `len` above 0, which has no zero element.
  For `swashm_gcbytes`, count as `live`, besides the reachable objects,
  what you make between two allocations by Wasm, those of a host function
  that ran again included: 8 bytes per array plus its elements, rounded up
  to 4.
- **The cage hook.** By default the heap takes the back of the store
  region, which a store that lives long may rather keep for instances
  and memories. `swashm_Config.gcalloc`, with `gcallocctx`, puts it in
  a block of its own from a hook of the memory hook's shape (§4), with
  three differences:
  - **One block, reserved once**, when a module with struct or array
    types first instantiates in the store or the host first makes an
    object: `max` is `gcmax`, plus about 1/13 of it and 16 KiB for the
    collector, plus 8. With `gcmax` 0 the cap is 4 GiB, and 1 GiB on
    32-bit hosts (where a larger `gcmax` is cut to 1 GiB), so the hook
    reserves that much address space; set `gcmax` to reserve less. `max` is no multiple of 64 KiB or of the
    page size.
  - **Committed from the end**: the heap grows down from the block's
    end, so `alloc(ctx, ptr, old, size, max)` commits the block's
    *last* `size` bytes, `[ptr + max - size, ptr + max - old)`, and the
    first call `alloc(ctx, 0, 0, size, max)` commits the last `size`.
    `size` grows in 64 KiB steps (the last step may end at `max`) and
    never shrinks; committed bytes must read as zero.
  - **Refusals cost collections, not correctness**: a refused
    reservation makes the instantiation (nothing created) or the
    allocation `SWASHM_OOM`; a refused commit makes the heap collect
    within what is committed, and an allocation that still finds no
    room is `SWASHM_OOM`.

  As for memories, the block never moves, the hook must not call into
  its store, and `swashm_release` frees the block, `alloc(ctx, ptr,
  old, 0, max)`, before the region is discarded. `swashm_gcbytes` then
  bounds the hook's committed bytes, not region, of which the heap takes
  only the list of your roots (`swashm_root`): 32 bytes for each that
  you hold at once.

```c
// Make a point through the module's exported make(x, y) -> (ref $point),
// and keep it across later calls with a root. Returns the root, or 0.
int makepoint(swashm_Exec *x, swashm_Store *s, swashm_Func *make,
              int px, int py)
{
    swashm_Val args[2];
    swashm_Val out;
    memset(args, 0, sizeof(args));
    args[0].type   = SWASHM_I32;
    args[0].as.i32 = px;
    args[1].type   = SWASHM_I32;
    args[1].as.i32 = py;
    swashm_Result r = swashm_call(x, make, args, 2, &out, 1);
    if (r.status != SWASHM_OK) {
        return 0;
    }
    // out.as.ref is valid only until Wasm next runs: root it now
    return swashm_root(s, out.as.ref);
}

// Call getx(p: (ref $point)) -> i32 on a rooted point. The parameter's
// type comes from the function: a concrete type is module-relative.
int pointx(swashm_Exec *x, swashm_Store *s, swashm_Func *getx, int root,
           int *px)
{
    swashm_Val arg;
    swashm_Val out;
    swashm_Signature sig = swashm_signature(swashm_functypeof(getx));
    memset(&arg, 0, sizeof(arg));
    arg.type   = sig.params[0];
    arg.as.ref = swashm_rootget(s, root);   // current, wherever it moved
    if (swashm_gckind(s, arg.as.ref) != SWASHM_GC_STRUCT) {
        return SWASHM_BADCALL;
    }
    swashm_Result r = swashm_call(x, getx, &arg, 1, &out, 1);
    if (r.status == SWASHM_OK) {
        *px = out.as.i32;
    }
    return r.status;
}

// An anyref global set from the host: i31 words need no heap object
int setcounter(swashm_Global *g, int v)
{
    swashm_Val val;
    memset(&val, 0, sizeof(val));
    val.type   = SWASHM_ANYREF;
    val.as.ref = swashm_i31(v);
    return swashm_globalset(g, val);
}
```

Bytes in and out of `(array (mut i8))`, with host functions typed from
the module. The store is in the function's user context, since views
need it:

```c
typedef struct {
    swashm_Store  *store;
    unsigned char *data;
    swashm_Size    len;
} Blob;

// env.read() -> (ref $bytes): a new array holding the blob's bytes. The
// result type is the function's own, made by newread below.
int hostread(swashm_Call *call)
{
    Blob         *b    = call->user;
    swashm_Type   type = swashm_signature(call->type).results[0];
    swashm_Object o    = swashm_newarray(call, type, b->len);
    if (o.status) {
        return o.status;                // OUTOFFUEL: rerun on resume
    }
    swashm_ArrayView v = swashm_arrayview(b->store, o.word);
    if (b->len) {
        memcpy(v.data, b->data, (size_t)b->len);
    }
    call->slots[0] = o.word;            // valid until Wasm runs: return it
    return SWASHM_OK;
}

// env.write(a: (ref null $bytes)) -> i32: copy the array's bytes into
// the blob, as many as fit, and return how many
int hostwrite(swashm_Call *call)
{
    Blob            *b = call->user;
    swashm_ArrayView v = swashm_arrayview(b->store, call->slots[0]);
    if (!v.data) {
        return swashm_trap(call, swashm_str("write: null array"));
    }
    swashm_Size n = v.len<b->len ? v.len : b->len;
    memcpy(b->data, v.data, (size_t)n);
    call->slots[0] = (unsigned)n;
    return SWASHM_OK;
}

// The host function for an import (func (result (ref $bytes))), $bytes
// being m's type t, which must be an array of mutable i8; 0 on OOM or
// another type
swashm_Func *newread(swashm_Store *s, swashm_Module *m, swashm_Size t,
                     Blob *b)
{
    swashm_TypeInfo info = swashm_moduletype(m, t);
    if (info.kind!=SWASHM_DEF_ARRAY || info.elem!=SWASHM_I8 || !info.mut) {
        return 0;
    }
    swashm_Type      result = swashm_storetype(s, m, t, 0);
    swashm_FuncType *type   = result ? swashm_newfunctype(s, 0, 0,
                                                          &result, 1) : 0;
    return type ? swashm_newfunc(s, type, hostread, b) : 0;
}

// The host function for m's function import i, typed as the module
// declares it, rec group and all: newimport(s, m, i, hostwrite, blob)
swashm_Func *newimport(swashm_Store *s, swashm_Module *m, swashm_Size i,
                       swashm_HostFunc fn, void *user)
{
    swashm_FuncType *type = swashm_importtype(s, m, i);
    return type ? swashm_newfunc(s, type, fn, user) : 0;
}

// Between calls: a rooted array of n i32s, of ints, a mutable i32 array
// type from swashm_storetype, holding 0, 1, 2, ...; the root, or 0 with
// *status
int newints(swashm_Exec *x, swashm_Store *s, swashm_Type ints,
            swashm_Size n, int *status)
{
    swashm_Call call;
    memset(&call, 0, sizeof(call));
    call.exec = x;                      // only the exec
    swashm_Object o = swashm_newarray(&call, ints, n);
    *status = o.status;
    if (o.status) {
        return 0;
    }
    swashm_ArrayView v = swashm_arrayview(s, o.word);
    for (swashm_Size i = 0; i < v.len; i++) {
        int e = (int)i;                 // aligned to 4: memcpy wider ones
        memcpy((char *)v.data + i*v.size, &e, sizeof(e));
    }
    return swashm_root(s, o.word);
}
```

A cage hook reserves the whole block and commits from its end. The
block's length is no multiple of the page size, so on POSIX the start
of each commit is rounded down to a page (64 KiB is a multiple of
every common page size), and Win32's `VirtualAlloc` rounds by itself:

```c
// POSIX
void *mmapgchook(void *ctx, void *ptr, swashm_Size old, swashm_Size size,
                 swashm_Size max)
{
    (void)ctx;
    if (!ptr) {
        int flags = MAP_PRIVATE | MAP_ANON;
        #ifdef MAP_NORESERVE
        flags |= MAP_NORESERVE;
        #endif
        ptr = mmap(0, (size_t)max, PROT_NONE, flags, -1, 0);
        if (ptr == MAP_FAILED) {
            return 0;
        }
    } else if (!size) {
        munmap(ptr, (size_t)max);
        return 0;
    }

    // Commit the last size bytes: from ptr+max-size, rounded down
    char     *beg  = ptr;
    uintptr_t from = (uintptr_t)(beg + (max - size)) & ~(uintptr_t)0xffff;
    char     *lo   = from<(uintptr_t)beg ? beg : (char *)from;
    if (mprotect(lo, (size_t)(beg + max - lo), PROT_READ|PROT_WRITE)) {
        if (!old) {
            munmap(ptr, (size_t)max);   // the reservation's own commit
        }
        return 0;
    }
    return ptr;
}
```

```c
// Win32
void *virtualgchook(void *ctx, void *ptr, swashm_Size old,
                    swashm_Size size, swashm_Size max)
{
    (void)ctx;
    if (!ptr) {
        ptr = VirtualAlloc(0, (size_t)max, MEM_RESERVE, PAGE_NOACCESS);
        if (!ptr) {
            return 0;
        }
    } else if (!size) {
        VirtualFree(ptr, 0, MEM_RELEASE);
        return 0;
    }

    // Commit the last size bytes: those from end-size to end-old
    char *end = (char *)ptr + max;
    if (!VirtualAlloc(end-size, (size_t)(size-old), MEM_COMMIT,
                      PAGE_READWRITE)) {
        if (!old) {
            VirtualFree(ptr, 0, MEM_RELEASE);
        }
        return 0;
    }
    return ptr;
}
```

```c
// A store whose GC heap lives in its own reservation of 256 MiB and a
// little more, outside the region; release it with swashm_release
swashm_Store *newgcstore(swashm_Arena *region)
{
    swashm_Config conf;
    memset(&conf, 0, sizeof(conf));
    conf.gcmax = 256u << 20;
    #ifdef _WIN32
    conf.gcalloc = virtualgchook;
    #else
    conf.gcalloc = mmapgchook;
    #endif
    return swashm_newstore(region, &conf);
}
```


## 8. Traps and backtraces

Every call, resume and instantiation returns a `swashm_Result`.
`status` is `SWASHM_OK` or what went wrong; `swashm_statusname` gives
its text. For a trap, `trap` holds the code (`SWASHM_TRAP_*`) and
`message` the reference interpreter's wording ("integer divide by
zero"), or a host function's text. A trap, `EXHAUSTED` or `OOM` ends
the call and leaves the exec idle, except that `swashm_resume` refused
for the reentry cap returns `EXHAUSTED` and leaves it suspended. A
trapping start function leaves its instance `SWASHM_FAILED`, with no
exports; earlier segment writes stay, as the specification requires.

`swashm_backtrace` describes where the exec's last trap, exception or
stop happened, innermost first, valid until the exec runs again. Each
frame has the function, its instance and index in the module, the byte
offset in the module's binary of the instruction, and its name, when
the module was loaded with `SWASHM_LOAD_NAMES` and has a name section.
Host functions appear as frames with instance 0 and index -1, so a
trap in Wasm called back from a host function shows both levels:

```c
// Report a failed call on stderr, with its backtrace. A stop's message
// is its status name, so it isn't repeated.
void report(swashm_Exec *x, swashm_Result r)
{
    swashm_Str s = swashm_statusname(r.status);
    fprintf(stderr, "%.*s", (int)s.len, (char *)s.data);
    if (r.message.len && (r.message.len!=s.len ||
                          memcmp(r.message.data, s.data, (size_t)s.len))) {
        fprintf(stderr, ": %.*s", (int)r.message.len, (char *)r.message.data);
    }
    if (r.status == SWASHM_OUTOFFUEL) {
        fprintf(stderr, " (the next step needs %lld)", r.need);
    }
    fputc('\n', stderr);

    swashm_Frame frames[16];
    swashm_Size  n = swashm_backtrace(x, frames, 16);
    for (swashm_Size i = 0; i < n && i < 16; i++) {
        swashm_Frame *f = frames + i;
        if (!f->instance) {
            fprintf(stderr, "  #%ld host function\n", (long)i);
            continue;
        }
        fprintf(stderr, "  #%ld func %d", (long)i, f->funcidx);
        if (f->name.len) {
            fprintf(stderr, " \"%.*s\"", (int)f->name.len,
                    (char *)f->name.data);
        }
        if (f->offset >= 0) {
            fprintf(stderr, " at offset 0x%lx", (unsigned long)f->offset);
        }
        fputc('\n', stderr);
    }
    if (n > 16) {
        fprintf(stderr, "  ... %ld more\n", (long)(n - 16));
    }
}
```

Offsets match `wasm-objdump -d`, so a frame maps straight back to the
disassembly. A guest decides how deep it recurses, and `cap` how much of
that costs you: at most two or three microseconds for each frame that is
described, however long its function. One that is only counted takes a few
nanoseconds, or some tens in a recursion through very many functions. The
innermost frame of a trap is the trapping instruction; outer frames are
their call instructions. After a stop the innermost frame is where the
resume goes on: the instruction that runs next, or a host function that
stopped, which runs again. A stop before the called function's first
instruction (its entry can't be paid for, or an interrupt request was
pending) shows that function with offset -1.

A host function that returns the status of its last nested call or
instantiation, which failed, passing it on, keeps that call's frames
above its own, the stack the failure came from, and a trap's code and
message, or the message of an instantiation's `LINKERR` or `LIMIT` (but
not its `import`). So does one that throws the call's exception on with
`swashm_throw`. A host function that fails any other way is itself the
innermost frame, also after swallowing a nested failure of the same
status: with `swashm_trap`, by throwing another exception, or by
returning the status it got from `swashm_charge`, `swashm_newarray`, or
a call or instantiation that failed before it ran anything. Any other
status, one it makes up or a misused call's `BADCALL`, counts as passed
on if the last nested call or instantiation ended with the same;
otherwise a made-up `SWASHM_TRAP` is `SWASHM_TRAP_HOST`, "host function
trapped".

A successful call or instantiation, or a trapping segment, leaves an
empty backtrace, and so does a call or instantiation that fails before
it runs anything, with `EXHAUSTED`, `OOM`, `LINKERR` or `LIMIT`. Misuse,
`BADCALL`, leaves the previous one as it was, and a refused
`swashm_resume` that of the stop.

A tail call (`return_call`, `return_call_indirect`) replaces its
caller's frame, so that frame is gone from the backtrace: a Wasm callee
shows in its place, in the callee's instance, and the next frame out is
the original caller at its `call`. Deep tail recursion shows as one
frame. A host function reached by a tail call is the exception: it
shows above the tail-caller, which stays at its `return_call` or
`return_call_indirect` while the host function runs. A stop at a tail
call, which checks and charges before anything moves, shows the
tail-caller at that instruction.

`swashm-run` prints exactly this for a failed export:

    $ swashm-run tools/swashm-run-test.wasm callsdiv 0
    swashm-run: trap: integer divide by zero
      #0 func 7 "div" at offset 0x...
      #1 func 8 "callsdiv" at offset 0x...

**Misuse.** A call with the wrong store, state, count or type returns
`SWASHM_BADCALL` (or 0, or -1, as each function documents) and changes
nothing: a null object, an extern or function of another store, a type
that doesn't match, a call while the exec is suspended. Misuse is always
refused, never followed; but objects of a discarded or released store
are not detected and must not be used.


## 9. Threading rules

swashm has no global state and takes no locks. The rules:

- **Modules** are immutable after `swashm_load`. Any number of threads
  may instantiate and introspect one module at once. Its perm arena must
  stay untouched as long as any store uses it.
- **A store and everything in it**, execs, instances, memories, linkers,
  is used by one thread at a time. Host functions and the memory hook
  run on the thread that called into the store. A store may move to
  another thread between calls, or while an exec is suspended, with the
  host's own synchronization at the handoff (a mutex, a queue).
- **Separate stores** are independent: one per thread runs in parallel
  with no coordination. A host function may not reach into another
  store.
- **`swashm_interrupt`** is the one exception: it may be called from
  any thread or a signal handler while the store region exists. It has
  no other effect, and an exec that is not running keeps the request
  for its next call (§6). `swashm_debugpause` (§10) is the same kind
  of call, for a debug module's next site.
- The floating point environment is per thread, so each thread that
  calls into swashm must be in the default mode.

The `interrupt` CTest runs a spinning guest on one thread and
interrupts it from another, in rounds, at random times, and during a
nested call, then pauses a debug module's run the same way;
ThreadSanitizer runs it in the Linux test matrix.


## 10. Debugging

A module loaded with `SWASHM_LOAD_DEBUG` can be debugged at the Wasm
level: breakpoints on instructions, steps into, over and out of calls,
and views of the live stack's frames, locals and operand stacks, from
a hook the exec calls where things happen. Modules loaded without the
flag pay nothing. A debug module runs without optimizations and with a
probe before each instruction, so it is several times slower, on the
same fuel if its region has room to spare (§5); its perm takes up to
`SWASHM_LOAD_PERM_PER_BYTE_DEBUG` bytes per input byte, and its scratch
up to `SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG` per byte of the largest body:

```c
// Load a module for debugging, with its names, sized as loadsized is.
Loaded loaddebug(swashm_Str wasm)
{
    Loaded      r   = {0, 0};
    swashm_Size per = SWASHM_LOAD_PERM_PER_BYTE_DEBUG +
                      SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG;
    swashm_Size fix = SWASHM_LOAD_PERM_FIXED + SWASHM_LOAD_SCRATCH_FIXED;
    if (wasm.len<0 || wasm.len>(PTRDIFF_MAX - fix)/per) {
        return r;
    }
    swashm_Size permlen = SWASHM_LOAD_PERM_FIXED +
                          SWASHM_LOAD_PERM_PER_BYTE_DEBUG*wasm.len;
    swashm_Size len     = fix + per*wasm.len;
    char *mem = malloc((size_t)len);
    if (!mem) {
        return r;
    }
    swashm_Arena      perm    = {mem, mem + permlen};
    swashm_Arena      scratch = {mem + permlen, mem + len};
    swashm_LoadConfig conf    = {0, SWASHM_LOAD_DEBUG|SWASHM_LOAD_NAMES};
    swashm_Load       ld      = swashm_load(&perm, scratch, wasm, &conf);
    if (!ld.module) {
        free(mem);
        return r;
    }
    r.module = ld.module;
    r.mem    = mem;
    return r;
}
```

**Sites and marks.** Each live instruction is a site, named by its
byte offset in the module, the offsets `swashm_backtrace` and
`wasm-objdump -d` use. Every instruction is live but those after an
unconditional transfer (`br`, `br_table`, `return`, `unreachable`, a
throw) up to a label that some branch reaches: dead code has no site.
`swashm_debugsite` finds the first site at or after an offset,
`swashm_debugfunc` describes a function (its name, its body and its
first instruction), and `swashm_debugfuncat` finds the function whose
code entry holds an offset. Each instance has a byte of marks per site:
`SWASHM_MARK_BREAK` stops there, `SWASHM_MARK_STMT` is for a source
layer's statement starts, and the other bits are the host's;
`swashm_debugmark` with marks -1 reads them. `swashm_debuginfo` gives
the module's layout: its function counts, its start function, and
`code`, the offset of the code section's payload, which DWARF's
addresses are relative to, so DWARF address a is module offset
`code + a`. The views read the module's bytes again, so with
`SWASHM_LOAD_BORROW` a debug module's input must not change at all.

The first site at or after an offset may be a later function's, when
the rest of the offset's function is dead. A source layer that puts a
breakpoint on the first site at or after a line's address clamps it to
the function:

```c
// The first site at or after offset in the function holding offset, or
// -1 if the rest of that function has none.
swashm_Size siteinfunc(swashm_Module *m, swashm_Size offset)
{
    swashm_DebugFunc fn   = swashm_debugfuncat(m, offset);
    swashm_Size      site = swashm_debugsite(m, offset);
    if (fn.funcidx<0 || site<0 || site>=fn.body+fn.size) {
        return -1;
    }
    return site;
}
```

**Where a run reaches sites.** A branch lands after its target's site,
at the next one, and a call returns onto the site of the instruction
after it. So:
- a `loop`'s own site is reached once per entry, and its first inner
  instruction's on every iteration: to stop on each iteration, mark
  `swashm_debugsite(m, offset+1)`, offset the loop's;
- the `end` of a `block`, `if` or `try_table` is reached only by
  falling into it, never by a branch out;
- an `else` only as the then arm ends;
- a function's final `end` only by falling into it, not after a
  `return`.

**The hook** (`swashm_debughook`) runs on the exec's thread, inside the
call, with every frame intact, at:
- a site marked `SWASHM_MARK_BREAK` (`SWASHM_EV_BREAK`), the site a
  step asked for (`STEP`), or the first site after `swashm_debugpause`
  (`PAUSE`), which, like `swashm_interrupt`, may come from any thread;
- a trap, stack exhaustion or failed collection in Wasm, before the
  frames are dropped (`FAULT`), once, where it happened;
- an exception thrown or rethrown, before it unwinds (`THROW`), once
  the search for a handler is done, and paid for as far as the fuel
  goes, with whether one awaits it in Wasm (`caught`) and its values
  (`swashm_debugpayload`);
- a charge the fuel can't pay, or a host function that can't be called
  while the exec owes `need` (§5) (`OUTOFFUEL`): fuel the hook adds with
  `swashm_setfuel`, if it covers `need`, pays the charge and the call
  goes on, even in a nested call, where a stop could not resume. A
  throw's search may raise it several times, before the `THROW`. If the
  charge is for a collection that made no room, `FAULT` comes next.

The hook may take as long as it likes: a debugger waits there for its
user, unless the call can suspend (below). Meanwhile the store is
locked for reading: calls into it are misuse, which most refuse with
`SWASHM_BADCALL` or 0, but for the readers `swashm.h` lists: globals,
memory bytes, tables (`swashm_tableof`), exports, functions by index
(`swashm_funcof`, `swashm_funcinfo`), the GC object and exception
readers (`swashm_gckind`, `swashm_gcinfo`, `swashm_gcget`,
`swashm_typefield`, `swashm_moduletypeof`, `swashm_instancetype`,
`swashm_rootget`,
`swashm_arrayview` with `mut` 0, `swashm_exntag`, `swashm_exnargs`),
`swashm_fuel`, `swashm_setfuel` and the debug calls. Nothing in the
store allocates or collects meanwhile. The hook observes: it doesn't
set globals or tables or write memory, a rule of the API rather than a
safety need, so what a debugger changes it changes while the call is
suspended or between calls, as the host. The event and the views are
valid until the hook returns.

**Steps.** `swashm_debugstep` asks for a stop at the next site that has
all of the wanted marks (0: any site) and lies in any frame
(`SWASHM_STEP_INTO`), no deeper than the frame the hook stopped in
(`OVER`: calls made from it run without stopping, nested calls through
host functions too), or above it (`OUT`). Depth counts Wasm frames, so
for `OVER` a frame at the stopped one's depth also qualifies, such as a
host function's next nested call. A stop at a site clears the step;
other events leave it. Outside the hook only `INTO` and `NONE` work,
for the next call or resume, or in a host function for the call that is
running it; on a suspended exec (below) `OVER` and `OUT` do too.

A tracer steps into every site and prints where it is and how deep its
operand stack is. Every call of the stack view validates the function's
body again up to the instruction, some 11 to 15 ms a MB on an M4. Once a
stop, nobody notices that; at every site, as here, it takes time in the
square of a function's length. It works in scratch that the host lends
it, at most
`(SWASHM_LOAD_PERM_PER_BYTE_DEBUG + SWASHM_LOAD_SCRATCH_PER_BYTE)`
bytes per byte of the body, plus `SWASHM_LOAD_SCRATCH_FIXED`:

```c
typedef struct {
    swashm_Arena scratch;       // for swashm_debugstack
    long         sites;         // stops at sites
    long         faults;
    long long    refill;        // fuel added at each OUTOFFUEL, or 0
} Tracer;

// A debug hook: print each site, step into the next, report faults,
// and refill fuel as the tracer says.
int tracehook(void *ctx, swashm_DebugEvent *e)
{
    Tracer           *t = ctx;
    swashm_DebugFrame f;
    swashm_Val        stack[64];
    if (swashm_debugframes(e->exec, &f, 1) < 1) {
        return SWASHM_DEBUG_CONTINUE;
    }
    switch (e->event) {
    case SWASHM_EV_BREAK:
    case SWASHM_EV_STEP:
    case SWASHM_EV_PAUSE:
        t->sites++;
        fprintf(stderr, "func %d at 0x%lx, %ld on the stack\n",
                f.frame.funcidx, (unsigned long)f.frame.offset,
                (long)swashm_debugstack(e->exec, 0, stack, 64, t->scratch));
        break;
    case SWASHM_EV_FAULT:
        t->faults++;
        fprintf(stderr, "fault, status %d, in func %d\n", e->status,
                f.frame.funcidx);
        break;
    case SWASHM_EV_OUTOFFUEL:
        if (t->refill) {
            swashm_setfuel(e->exec, swashm_fuel(e->exec) + t->refill);
        }
        break;
    }
    swashm_debugstep(e->exec, SWASHM_STEP_INTO, 0);
    return SWASHM_DEBUG_CONTINUE;
}
```

Run it by setting the hook and stepping into before the call:

```c
swashm_Result tracecall(swashm_Exec *x, Tracer *t, swashm_Func *f,
                        swashm_Val *args, swashm_Size nargs,
                        swashm_Val *results, swashm_Size nresults)
{
    swashm_debughook(x, tracehook, t);
    swashm_debugstep(x, SWASHM_STEP_INTO, 0);
    swashm_Result r = swashm_call(x, f, args, nargs, results, nresults);
    swashm_debughook(x, 0, 0);
    return r;
}
```

A breakpoint on a function is a mark on its first instruction. The
module's export or name section gives the index:

```c
// Break at function funcidx's first instruction in inst; 0 if it has
// none (an import) or the module isn't for debugging.
int breakat(swashm_Instance *inst, int funcidx)
{
    swashm_DebugFunc fn = swashm_debugfunc(swashm_moduleof(inst), funcidx);
    return fn.funcidx>=0 &&
           swashm_debugmark(inst, fn.start, SWASHM_MARK_BREAK) >= 0;
}
```

**Views.** In the hook, or on a suspended exec (below),
`swashm_debugframes` lists the live stack as `swashm_backtrace` lists a
stop's, innermost first, host functions included; each frame of a debug
module adds its locals (`swashm_debuglocals`) and operand stack
(`swashm_debugstack`). `swashm_globalof` and `swashm_tableof` reach an
instance's globals and tables by index, exported or not,
`swashm_funcof` its functions, imports included, and `swashm_funcinfo` names a function by its defining
instance and index, so a debugger can name a function value or an
import. The two lists differ after one kind of stop: when a host
function passes on a nested call's `OUTOFFUEL` or other stop,
`swashm_backtrace` also lists that call's frames, which have ended,
before the host function's, so take a view's frame number from
`swashm_debugframes`. Frames of modules loaded without the flag show their function
and offset only.

**Ending a call from the hook.** `SWASHM_DEBUG_ABORT` ends the call
with `SWASHM_INTERRUPTED`, not resumable, and once aborted, every
call still running on the exec ends too, out to the outermost, as an
interrupt would end it or at the latest when it returns: a host
function in between can't swallow it.

### Suspending from an event loop

A host that runs its guests a slice at a time on one thread (§5) can't
let the hook wait for the user: every other guest would wait too.
There the hook returns `SWASHM_DEBUG_SUSPEND`, and the call returns
`SWASHM_DEBUGSTOP`, resumable, with the exec stopped at the site, as a
fuel stop leaves it. The loop goes on with its other work, serves the
user, and resumes the exec on the user's command:
- `swashm_resume` runs the site's instruction and on, with no second
  event at the site, and the stop spends no fuel, so results and fuel
  are a `CONTINUE`'s; `swashm_abandon` drops the call.
- SUSPEND is honored at `BREAK`, `STEP` and `PAUSE` in the store's
  only running call: the bottom activation of an outermost call, with
  no other call running in the store. The event's `suspendable` says
  so. Elsewhere (a nested call through a host function, a call another
  exec makes from a host function, `FAULT`, `THROW`, `OUTOFFUEL`)
  SUSPEND acts as `CONTINUE`, so the hook continues, or waits there as
  a blocking debugger would.
- On an exec suspended at any resumable stop (`DEBUGSTOP`, `YIELDED`,
  `OUTOFFUEL` or `INTERRUPTED`) the views work as in the hook, frame 0
  the stopped one: `swashm_debugframes`, `swashm_debuglocals`,
  `swashm_debugstack`, and `swashm_debugstep`'s `OVER` and `OUT`, for
  the resume. `swashm_debugpayload` is the hook's alone. The store is
  not locked: the host may run other execs, and set globals, tables or
  memory.
- Lifetimes: the frames stay as they are until the exec runs again,
  but GC and exnref words in the values the views return last only
  until Wasm next runs anywhere in the store, as any word the host
  holds. After another guest runs, read the views again, or root the
  words (`swashm_root`) to keep them.

```c
// A debugger in an event-loop host: the hook suspends where it may,
// and the loop shows each stop, then takes the user's command.
typedef struct {
    swashm_Exec *exec;
    int          next;          // the user's command: step over, else go
    long         stops;         // DEBUGSTOP results
    long         nested;        // stops it could not suspend
    long         slices;        // fuel stops between them
} Debuggee;

int suspendhook(void *ctx, swashm_DebugEvent *e)
{
    Debuggee *d = ctx;
    switch (e->event) {
    case SWASHM_EV_BREAK:
    case SWASHM_EV_STEP:
    case SWASHM_EV_PAUSE:
        if (e->suspendable) {
            return SWASHM_DEBUG_SUSPEND;
        }
        d->nested++;            // a nested call: go on
        break;
    }
    return SWASHM_DEBUG_CONTINUE;
}

// Print a suspended exec's frames, innermost first, and frame 0's i32
// locals. Returns the frame count, 0 if it isn't suspended.
swashm_Size showstop(swashm_Exec *x)
{
    swashm_DebugFrame frames[8];
    swashm_Val        locals[8];
    swashm_Size       n  = swashm_debugframes(x, frames, 8);
    swashm_Size       nl = swashm_debuglocals(x, 0, locals, 8);
    for (swashm_Size i = 0; i<n && i<8; i++) {
        fprintf(stderr, "  #%ld func %d at 0x%lx\n", (long)i,
                frames[i].frame.funcidx,
                (unsigned long)frames[i].frame.offset);
    }
    for (swashm_Size i = 0; i<nl && i<8; i++) {
        if (locals[i].type == SWASHM_I32) {
            fprintf(stderr, "  local %ld = %d\n", (long)i, locals[i].as.i32);
        }
    }
    return n;
}

// Run a call to its end a slice of fuel at a time, as the loop would
// between its other guests, showing each debug stop and taking the
// user's command there. As in runquanta (§5), a call that needs more than a
// slice gets twice that. If its guests share a store, end each turn with a
// second grant, too, as there.
swashm_Result debugrun(Debuggee *d, swashm_Func *f,
                       swashm_Val *args, int nargs,
                       swashm_Val *results, int nresults, long long slice)
{
    swashm_Exec *x = d->exec;
    swashm_debughook(x, suspendhook, d);
    swashm_setfuel(x, slice);
    swashm_Result r = swashm_call(x, f, args, nargs, results, nresults);
    while (r.resumable) {
        if (r.status == SWASHM_DEBUGSTOP) {
            d->stops++;
            showstop(x);
            swashm_debugstep(x, d->next ? SWASHM_STEP_OVER
                                        : SWASHM_STEP_NONE, 0);
        } else {
            d->slices++;        // the guest's turn is over
        }
        // ... the loop's other guests and the user's input run here
        long long fuel = slice;
        if (r.need > slice) {
            fuel = r.need<SWASHM_FUELMAX/2 ? 2*r.need : SWASHM_FUELMAX;
        }
        swashm_setfuel(x, fuel);
        r = swashm_resume(x);
    }
    swashm_debughook(x, 0, 0);
    return r;
}
```

### Breakpoints in a start function

`swashm_instantiate` runs the start function before it returns the
instance, and marks belong to an instance, so a breakpoint there can't
be set beforehand. Arm a step into before instantiating, and mark the
new instance's sites at the first stop in it: the first stop whose
frame 0 is an instance of the module. Segments and initializers run no
Wasm, so that is the start function's first site, or one of the
module's functions an imported start calls back (through a table).
Stops in other modules' code, an imported start's, step on.

`swashm_debuginfo` tells which kind of start a module has: `startfunc`
is -1 for none (then don't arm), and below `nfuncimports` for an
imported one, which may never reach the module, so cancel the step with
`SWASHM_STEP_NONE` once instantiation returns for good; otherwise it
would stop in the next call. If it only stopped, `resumable`, such as
for fuel, the start function may be yet to run, and the step waits for
the resume. An instantiation is an outermost call, so the hook may also
suspend there: `swashm_instantiate` then returns `SWASHM_DEBUGSTOP` with
`r.instance` set, which the host marks before it resumes.

```c
// The breakpoints to set in a module's new instance, and the instance
// once its code runs.
typedef struct {
    swashm_Module   *module;
    swashm_Size     *offsets;
    int              noffsets;
    swashm_Instance *instance;
} StartBreaks;

int starthook(void *ctx, swashm_DebugEvent *e)
{
    StartBreaks      *sb = ctx;
    swashm_DebugFrame f;
    if (e->event == SWASHM_EV_BREAK) {
        return SWASHM_DEBUG_SUSPEND;            // CONTINUE if it can't
    } else if (e->event!=SWASHM_EV_STEP ||
               swashm_debugframes(e->exec, &f, 1)<1) {
        return SWASHM_DEBUG_CONTINUE;
    }
    swashm_Instance *inst = f.frame.instance;
    if (!inst || swashm_moduleof(inst)!=sb->module) {
        swashm_debugstep(e->exec, SWASHM_STEP_INTO, 0);   // not yet
        return SWASHM_DEBUG_CONTINUE;
    }
    sb->instance = inst;
    for (int i = 0; i < sb->noffsets; i++) {
        swashm_debugmark(inst, sb->offsets[i], SWASHM_MARK_BREAK);
    }
    int here = swashm_debugmark(inst, f.frame.offset, -1);
    return here>=0 && here&SWASHM_MARK_BREAK ? SWASHM_DEBUG_SUSPEND
                                             : SWASHM_DEBUG_CONTINUE;
}

// Instantiate with breakpoints in the start function: a breakpoint
// it reaches suspends it, and swashm_resume finishes the instance.
swashm_Result instantiatebreaking(swashm_Exec *x, StartBreaks *sb,
                                  swashm_Extern *imports, swashm_Size n)
{
    swashm_DebugInfo info = swashm_debuginfo(sb->module);
    swashm_debughook(x, starthook, sb);
    if (info.startfunc >= 0) {
        swashm_debugstep(x, SWASHM_STEP_INTO, 0);
    }
    swashm_Result r = swashm_instantiate(x, sb->module, imports, n);
    if (!r.resumable) {
        swashm_debugstep(x, SWASHM_STEP_NONE, 0);   // if it never got here
    }
    return r;
}
```

### Reading GC objects

A wasm-gc language keeps its values in GC objects, so a debugger reads
struct fields and array elements, and an object's runtime type:
- `swashm_gcinfo` gives a word's kind, as `swashm_gckind` does, and for
  a struct or array its exact type, store-relative and non-null, and
  its count of fields or elements. A host reference, boxed or not, is
  opaque; for an exnref use `swashm_exntag` and `swashm_exnargs`.
- `swashm_gcget` reads field or element i as a `swashm_Val`, a packed
  i8 or i16 zero-extended as an i32, a reference as its word.
- `swashm_typefield` gives a field's storage type and mutability from
  the store type (an array's element is field 0), and
  `swashm_modulefield` the same from a module's type index, before any
  instance. `swashm_moduletypeof` maps a store type back to the
  instance's first type index of it, for the names a source layer
  keeps by index, and `swashm_instancetype` goes the other way: it is
  `swashm_storetype` for a type an instance already has, and only
  reads, so it works in the hook.

They work between calls, on a suspended exec's values, and in the hook,
where `FAULT` and `THROW`, which can't suspend, need them most. The
words are valid until Wasm next runs in the store, so read within one
stop:

```c
int printgc(swashm_Store *, swashm_Instance *, unsigned long long, int);

// Print a value, following GC references depth levels deep, and return
// how many values it printed. inst, the frame's, names concrete types.
int printval(swashm_Store *s, swashm_Instance *inst, swashm_Val v,
             int depth)
{
    swashm_Type t = v.type & ~(swashm_Type)SWASHM_NONNULL;
    switch (t) {
    case SWASHM_I32:
        fprintf(stderr, "%d", v.as.i32);
        return 1;
    case SWASHM_I64:
        fprintf(stderr, "%lld", v.as.i64);
        return 1;
    case SWASHM_F32:
    case SWASHM_F64:
    case SWASHM_V128:
        fputs("<float>", stderr);
        return 1;
    case SWASHM_FUNCREF:
    case SWASHM_NULLFUNCREF:
        fputs(v.as.func ? "<func>" : "null", stderr);
        return 1;
    case SWASHM_EXNREF:
    case SWASHM_NULLEXNREF:
        fputs(swashm_exntag(s, v.as.ref) ? "<exn>" : "null", stderr);
        return 1;
    }
    if (t & SWASHM_CONCRETE) {
        swashm_Size     i  = swashm_moduletypeof(inst, t);
        swashm_TypeInfo ti = swashm_moduletype(swashm_moduleof(inst), i);
        if (ti.kind == SWASHM_DEF_FUNC) {
            fputs(v.as.func ? "<func>" : "null", stderr);
            return 1;
        }
    }
    return printgc(s, inst, v.as.ref, depth);
}

// Print the GC value a word names, as printval does.
int printgc(swashm_Store *s, swashm_Instance *inst,
            unsigned long long word, int depth)
{
    swashm_GcInfo info = swashm_gcinfo(s, word);
    switch (info.kind) {
    case SWASHM_GC_NULL:
        fputs("null", stderr);
        return 1;
    case SWASHM_GC_I31:
        fprintf(stderr, "i31 %d", swashm_i31value(word, 1));
        return 1;
    case SWASHM_GC_STRUCT:
    case SWASHM_GC_ARRAY:
        break;
    default:
        fputs(info.kind==SWASHM_GC_HOST ? "<host>" : "?", stderr);
        return 1;
    }
    int isstruct = info.kind == SWASHM_GC_STRUCT;
    int n        = 1;
    fprintf(stderr, "$%ld%s", (long)swashm_moduletypeof(inst, info.type),
            isstruct ? "{" : "[");
    for (swashm_Size i = 0; i<info.len && i<16 && depth>0; i++) {
        swashm_Field f = swashm_typefield(s, info.type, isstruct ? i : 0);
        fputs(i ? ", " : "", stderr);
        fputs(isstruct && f.mut ? "mut " : "", stderr);
        n += printval(s, inst, swashm_gcget(s, word, i), depth - 1);
    }
    fputs(info.len>16 || (info.len && depth<=0) ? " ...": "", stderr);
    fputs(isstruct ? "}" : "]", stderr);
    return n;
}
```

At a fault in a debug module, the hook prints the faulting frame's
locals, objects and all:

```c
// A hook that prints frame 0's locals at a FAULT; values counts them.
typedef struct {
    swashm_Store *store;
    int           values;
} FaultPrinter;

int faulthook(void *ctx, swashm_DebugEvent *e)
{
    FaultPrinter     *p = ctx;
    swashm_DebugFrame f;
    swashm_Val        locals[16];
    if (e->event!=SWASHM_EV_FAULT || swashm_debugframes(e->exec, &f, 1)<1) {
        return SWASHM_DEBUG_CONTINUE;
    }
    swashm_Size n = swashm_debuglocals(e->exec, 0, locals, 16);
    for (swashm_Size i = 0; i<n && i<16; i++) {
        fprintf(stderr, "local %ld: ", (long)i);
        p->values += printval(p->store, f.frame.instance, locals[i], 4);
        fputs("\n", stderr);
    }
    return SWASHM_DEBUG_CONTINUE;
}
```
