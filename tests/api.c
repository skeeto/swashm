// api.c: a C test of swashm.h: stores, host objects, linking,
// instantiation, segments, globals, tables, the memory hook, calls,
// v128 through host function slots and raw calls, backtraces (with
// those after 3.0 tail calls, and of a host function's own failure after
// a nested one), what a nested failure leaves for a host function to
// pass on, functions at the frame limit, i64 memories and tables and
// memories by index (3.0, M7), typed function references (3.0, M9),
// exceptions (3.0, M10), region sizing (§3.8), debugging (M14) with
// suspension at debug stops and the GC object readers (M16), the load
// scratch bound (M16), what collections cost a call that fails (debt)
// and one whose room other execs take (starve), what a stop in a host
// function needs (need), where what it calls starts on the stack
// (hosttop), i32s in raw slots (hostslots), and every function's misuse
//
// Built as C with the C driver against the library, through swashm.h
// alone. The modules come from wat2wasm with the 2.0 flags, except
// tailwasm, which uses tail calls (in the default load mask), and
// m7wasm, multi-memory and memory64, and the m9 and m10 modules, from
// wasm-tools, which test_m9 and test_m10 skip until typed references and
// exception handling load. The
// execution tests (test_exec) need the translator, the linker and the
// interpreter; -DSWASHM_API_EXEC=0 leaves them out, for a library whose
// M2 parts have not all landed. -DSWASHM_API_PLAIN=1, linked with the
// SWASHM_TEST library, runs everything with plain translation (§6.12)
// through swashm_test.h: results, fuel and backtraces must not differ.
//
// This is free and unencumbered software released into the public domain.
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swashm.h"

#ifndef SWASHM_API_EXEC
#  define SWASHM_API_EXEC 1
#endif
#ifndef SWASHM_API_PLAIN
#  define SWASHM_API_PLAIN 0
#endif
#if SWASHM_API_PLAIN
#  include "swashm_test.h"
#endif

static unsigned char importswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x30, 0x05, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x66, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x01, 0x70, 0x00,
    0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x01, 0x01, 0x02, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x67, 0x03, 0x7f, 0x00, 0x03, 0x65, 0x6e, 0x76,
    0x02, 0x6d, 0x67, 0x03, 0x7e, 0x01, 0x03, 0x02, 0x01, 0x00, 0x07, 0x19,
    0x05, 0x05, 0x63, 0x61, 0x6c, 0x6c, 0x66, 0x00, 0x01, 0x01, 0x66, 0x00,
    0x00, 0x01, 0x74, 0x01, 0x00, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x67, 0x03,
    0x00, 0x0a, 0x08, 0x01, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b,
};

static unsigned char globalswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x02, 0x0a, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x67,
    0x03, 0x7f, 0x00, 0x03, 0x02, 0x01, 0x00, 0x06, 0x43, 0x08, 0x7f, 0x00,
    0x41, 0x2a, 0x0b, 0x7e, 0x01, 0x42, 0x7f, 0x0b, 0x7d, 0x00, 0x43, 0x00,
    0x00, 0xc0, 0x3f, 0x0b, 0x7c, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0xc0, 0x0b, 0x70, 0x00, 0xd2, 0x00, 0x0b, 0x6f, 0x01, 0xd0,
    0x6f, 0x0b, 0x7f, 0x00, 0x23, 0x00, 0x0b, 0x7b, 0x00, 0xfd, 0x0c, 0x01,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x0b, 0x07, 0x39, 0x09, 0x03, 0x69, 0x33, 0x32, 0x03,
    0x01, 0x03, 0x69, 0x36, 0x34, 0x03, 0x02, 0x03, 0x66, 0x33, 0x32, 0x03,
    0x03, 0x03, 0x66, 0x36, 0x34, 0x03, 0x04, 0x04, 0x66, 0x72, 0x65, 0x66,
    0x03, 0x05, 0x04, 0x65, 0x72, 0x65, 0x66, 0x03, 0x06, 0x04, 0x63, 0x6f,
    0x70, 0x79, 0x03, 0x07, 0x04, 0x76, 0x31, 0x32, 0x38, 0x03, 0x08, 0x01,
    0x68, 0x00, 0x00, 0x0a, 0x06, 0x01, 0x04, 0x00, 0x41, 0x07, 0x0b,
};

static unsigned char segmentswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x03, 0x03, 0x02, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x04, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x04, 0x01, 0x74,
    0x01, 0x00, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x61, 0x00, 0x00, 0x01, 0x62,
    0x00, 0x01, 0x09, 0x10, 0x03, 0x00, 0x41, 0x01, 0x0b, 0x02, 0x00, 0x01,
    0x01, 0x00, 0x01, 0x00, 0x03, 0x00, 0x01, 0x01, 0x0a, 0x0b, 0x02, 0x04,
    0x00, 0x41, 0x01, 0x0b, 0x04, 0x00, 0x41, 0x02, 0x0b, 0x0b, 0x14, 0x02,
    0x00, 0x41, 0x08, 0x0b, 0x05, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x01, 0x07,
    0x70, 0x61, 0x73, 0x73, 0x69, 0x76, 0x65,
};

static unsigned char elemoobwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x14, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x01,
    0x70, 0x00, 0x03, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x00, 0x01,
    0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x00, 0x09,
    0x0e, 0x02, 0x00, 0x41, 0x00, 0x0b, 0x01, 0x00, 0x00, 0x41, 0x02, 0x0b,
    0x02, 0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b, 0x0b, 0x07, 0x01,
    0x00, 0x41, 0x00, 0x0b, 0x01, 0x78,
};

static unsigned char dataoobwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x02, 0x0a, 0x01, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x0b, 0x12, 0x02, 0x00,
    0x41, 0x00, 0x0b, 0x02, 0x61, 0x62, 0x00, 0x41, 0xff, 0xff, 0x03, 0x0b,
    0x03, 0x78, 0x79, 0x7a,
};

static unsigned char addwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00,
    0x00, 0x03, 0x07, 0x06, 0x00, 0x01, 0x02, 0x02, 0x02, 0x01, 0x05, 0x03,
    0x01, 0x00, 0x01, 0x07, 0x2c, 0x07, 0x03, 0x61, 0x64, 0x64, 0x00, 0x00,
    0x03, 0x66, 0x69, 0x62, 0x00, 0x01, 0x04, 0x6c, 0x6f, 0x6f, 0x70, 0x00,
    0x02, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x03, 0x03, 0x72, 0x65, 0x63,
    0x00, 0x04, 0x01, 0x6d, 0x02, 0x00, 0x04, 0x67, 0x72, 0x6f, 0x77, 0x00,
    0x05, 0x0a, 0x3e, 0x06, 0x07, 0x00, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b,
    0x1c, 0x00, 0x20, 0x00, 0x41, 0x02, 0x49, 0x04, 0x7f, 0x20, 0x00, 0x05,
    0x20, 0x00, 0x41, 0x01, 0x6b, 0x10, 0x01, 0x20, 0x00, 0x41, 0x02, 0x6b,
    0x10, 0x01, 0x6a, 0x0b, 0x0b, 0x07, 0x00, 0x03, 0x40, 0x0c, 0x00, 0x0b,
    0x0b, 0x03, 0x00, 0x00, 0x0b, 0x04, 0x00, 0x10, 0x04, 0x0b, 0x06, 0x00,
    0x20, 0x00, 0x40, 0x00, 0x0b,
};

static unsigned char startwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07,
    0x05, 0x01, 0x01, 0x6d, 0x02, 0x00, 0x08, 0x01, 0x00, 0x0a, 0x0c, 0x01,
    0x0a, 0x00, 0x41, 0x03, 0x41, 0xe3, 0x00, 0x3a, 0x00, 0x00, 0x0b,
};

static unsigned char hoststartwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00,
    0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x05, 0x01, 0x01, 0x6d, 0x02,
    0x00, 0x08, 0x01, 0x00,
};

static unsigned char hostwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x03, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x02,
    0x11, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x65,
    0x6e, 0x76, 0x01, 0x79, 0x00, 0x01, 0x03, 0x04, 0x03, 0x00, 0x02, 0x01,
    0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x1c, 0x04, 0x01, 0x6d, 0x02, 0x00,
    0x05, 0x63, 0x61, 0x6c, 0x6c, 0x68, 0x00, 0x02, 0x05, 0x63, 0x61, 0x6c,
    0x6c, 0x79, 0x00, 0x03, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x04, 0x0a,
    0x13, 0x03, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b, 0x06, 0x00, 0x10,
    0x01, 0x41, 0x05, 0x0b, 0x03, 0x00, 0x00, 0x0b,
};

static unsigned char limitswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x05, 0x05, 0x03, 0x01, 0x00, 0x02,
};

static unsigned char reexportwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x07, 0x01, 0x60,
    0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x02, 0x10, 0x02, 0x01, 0x61, 0x03, 0x61,
    0x64, 0x64, 0x00, 0x00, 0x01, 0x61, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x07,
    0x08, 0x01, 0x04, 0x61, 0x64, 0x64, 0x32, 0x00, 0x00,
};

// nestwasm, from wat2wasm with the 2.0 flags:
//   (module
//     (import "env" "f" (func $f (param i32) (result i32)))
//     (import "env" "y" (func $y))
//     (memory (export "m") 1)
//     (table (export "t") 1 funcref)
//     (func $g (export "g") (param i32) (result i32)
//       local.get 0
//       if
//         local.get 0 call $f drop
//       end
//       call $y
//       i32.const 7)
//     (func $t2 (export "t2") (param i32) (result i32)
//       local.get 0 i32.const 0 i32.div_s)
//     (func (export "callf") (param i32) (result i32)
//       local.get 0 call $f)
//     (func $grow (param i32) (result i32)
//       local.get 0 memory.grow)
//     (func (export "deep") (param i32 i32) (result i32)
//       i32.const 1 call $grow drop
//       local.get 0 local.get 1 i32.add))
static unsigned char nestwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60, 0x02, 0x7f, 0x7f, 0x01,
    0x7f, 0x02, 0x11, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x66, 0x00, 0x00,
    0x03, 0x65, 0x6e, 0x76, 0x01, 0x79, 0x00, 0x01, 0x03, 0x06, 0x05, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x04, 0x04, 0x01, 0x70, 0x00, 0x01, 0x05, 0x03,
    0x01, 0x00, 0x01, 0x07, 0x21, 0x06, 0x01, 0x6d, 0x02, 0x00, 0x01, 0x74,
    0x01, 0x00, 0x01, 0x67, 0x00, 0x02, 0x02, 0x74, 0x32, 0x00, 0x03, 0x05,
    0x63, 0x61, 0x6c, 0x6c, 0x66, 0x00, 0x04, 0x04, 0x64, 0x65, 0x65, 0x70,
    0x00, 0x06, 0x0a, 0x35, 0x05, 0x10, 0x00, 0x20, 0x00, 0x04, 0x40, 0x20,
    0x00, 0x10, 0x00, 0x1a, 0x0b, 0x10, 0x01, 0x41, 0x07, 0x0b, 0x07, 0x00,
    0x20, 0x00, 0x41, 0x00, 0x6d, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00,
    0x0b, 0x06, 0x00, 0x20, 0x00, 0x40, 0x00, 0x0b, 0x0c, 0x00, 0x41, 0x01,
    0x10, 0x05, 0x1a, 0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b,
};

// v128wasm, from wat2wasm with the 2.0 flags:
//   (module
//     (import "env" "h" (func $h (param v128 i32 v128) (result i32 v128)))
//     (func (export "f") (param v128 i32 v128) (result v128 i32)
//       (local $r v128) (local $i i32)
//       local.get 0 local.get 1 local.get 2 call $h
//       local.set $r local.set $i
//       local.get $r local.get 0 i32x4.add
//       local.get $i i32.const 1 i32.add)
//     (func (export "g") (param v128 v128) (result v128)
//       local.get 0 local.get 1 i8x16.add))
static unsigned char v128wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x17, 0x03, 0x60,
    0x03, 0x7b, 0x7f, 0x7b, 0x02, 0x7f, 0x7b, 0x60, 0x03, 0x7b, 0x7f, 0x7b,
    0x02, 0x7b, 0x7f, 0x60, 0x02, 0x7b, 0x7b, 0x01, 0x7b, 0x02, 0x09, 0x01,
    0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x03, 0x02, 0x01,
    0x02, 0x07, 0x09, 0x02, 0x01, 0x66, 0x00, 0x01, 0x01, 0x67, 0x00, 0x02,
    0x0a, 0x29, 0x02, 0x1e, 0x02, 0x01, 0x7b, 0x01, 0x7f, 0x20, 0x00, 0x20,
    0x01, 0x20, 0x02, 0x10, 0x00, 0x21, 0x03, 0x21, 0x04, 0x20, 0x03, 0x20,
    0x00, 0xfd, 0xae, 0x01, 0x20, 0x04, 0x41, 0x01, 0x6a, 0x0b, 0x08, 0x00,
    0x20, 0x00, 0x20, 0x01, 0xfd, 0x6e, 0x0b,
};

// btwasm, from wat2wasm --debug-names with the 2.0 flags. The byte
// offsets backtraces must report are wasm-objdump's, in the comments:
//   (module
//     (import "env" "h" (func $h (param i32) (result i32)))
//     (type $ii (func (param i32) (result i32)))
//     (memory 1)
//     (table 2 funcref)
//     (elem (i32.const 0) $leaf $mid)
//     (func $leaf (export "leaf") (param i32) (result i32)
//       local.get 0 i32.eqz
//       if unreachable end                          ;; 0x56
//       local.get 0 i32.const 1 i32.eq
//       if i32.const 1 local.get 0 i32.const 1 i32.sub
//          i32.div_s drop end                       ;; 0x66
//       local.get 0 i32.const 2 i32.eq
//       if local.get 0 i32.const 65534 i32.add
//          i32.load offset=4 drop end               ;; 0x77
//       local.get 0 i32.const 3 i32.eq
//       if local.get 0 local.get 0
//          call_indirect (type $ii) drop end        ;; 0x87
//       local.get 0 i32.const 4 i32.eq
//       if loop br 0 end end                        ;; br 0x95
//       local.get 0 i32.const 5 i32.ge_u
//       if local.get 0 call $h                      ;; 0xa2
//          local.tee 0 i32.const 4 i32.eq
//          if loop br 0 end end                     ;; br 0xad
//          local.get 0 return end
//       local.get 0)
//     (func $mid (export "mid") (param i32) (result i32)
//       local.get 0 call $leaf)                     ;; 0xbc
//     (func $top (export "top") (param i32) (result i32)
//       local.get 0 i32.const 1
//       call_indirect (type $ii)))                  ;; 0xc5
static unsigned char btwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x68, 0x00, 0x00, 0x03, 0x04, 0x03, 0x00, 0x00, 0x00, 0x04, 0x04, 0x01,
    0x70, 0x00, 0x02, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x14, 0x03, 0x04,
    0x6c, 0x65, 0x61, 0x66, 0x00, 0x01, 0x03, 0x6d, 0x69, 0x64, 0x00, 0x02,
    0x03, 0x74, 0x6f, 0x70, 0x00, 0x03, 0x09, 0x08, 0x01, 0x00, 0x41, 0x00,
    0x0b, 0x02, 0x01, 0x02, 0x0a, 0x7b, 0x03, 0x68, 0x00, 0x20, 0x00, 0x45,
    0x04, 0x40, 0x00, 0x0b, 0x20, 0x00, 0x41, 0x01, 0x46, 0x04, 0x40, 0x41,
    0x01, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x6d, 0x1a, 0x0b, 0x20, 0x00, 0x41,
    0x02, 0x46, 0x04, 0x40, 0x20, 0x00, 0x41, 0xfe, 0xff, 0x03, 0x6a, 0x28,
    0x02, 0x04, 0x1a, 0x0b, 0x20, 0x00, 0x41, 0x03, 0x46, 0x04, 0x40, 0x20,
    0x00, 0x20, 0x00, 0x11, 0x00, 0x00, 0x1a, 0x0b, 0x20, 0x00, 0x41, 0x04,
    0x46, 0x04, 0x40, 0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b, 0x20, 0x00, 0x41,
    0x05, 0x4f, 0x04, 0x40, 0x20, 0x00, 0x10, 0x00, 0x22, 0x00, 0x41, 0x04,
    0x46, 0x04, 0x40, 0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b, 0x20, 0x00, 0x0f,
    0x0b, 0x20, 0x00, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x01, 0x0b, 0x09,
    0x00, 0x20, 0x00, 0x41, 0x01, 0x11, 0x00, 0x00, 0x0b, 0x00, 0x2d, 0x04,
    0x6e, 0x61, 0x6d, 0x65, 0x01, 0x14, 0x04, 0x00, 0x01, 0x68, 0x01, 0x04,
    0x6c, 0x65, 0x61, 0x66, 0x02, 0x03, 0x6d, 0x69, 0x64, 0x03, 0x03, 0x74,
    0x6f, 0x70, 0x02, 0x09, 0x04, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03,
    0x00, 0x04, 0x05, 0x01, 0x00, 0x02, 0x69, 0x69,
};

// (func $k (result i32) i32.const 7) (global $g funcref (ref.func $k))
// (func (export "get") (result funcref) global.get $g): the global's
// initializer, d2 00 0b, is at byte 29
static unsigned char borrowwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x09, 0x02, 0x60,
    0x00, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x70, 0x03, 0x03, 0x02, 0x00, 0x01,
    0x06, 0x06, 0x01, 0x70, 0x00, 0xd2, 0x00, 0x0b, 0x07, 0x07, 0x01, 0x03,
    0x67, 0x65, 0x74, 0x00, 0x01, 0x0a, 0x0b, 0x02, 0x04, 0x00, 0x41, 0x07,
    0x0b, 0x04, 0x00, 0x23, 0x00, 0x0b,
};

// No imports, an active segment out of bounds: (table 1 funcref)
// (memory 1) (func) (elem (i32.const 1) func 0 0)
static unsigned char elemoob2wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x04, 0x04, 0x01, 0x70, 0x00, 0x01,
    0x05, 0x03, 0x01, 0x00, 0x01, 0x09, 0x08, 0x01, 0x00, 0x41, 0x01, 0x0b,
    0x02, 0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b,
};

// (memory 1) (data (i32.const 65535) "ab")
static unsigned char dataoob2wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x05, 0x03, 0x01, 0x00,
    0x01, 0x0b, 0x0a, 0x01, 0x00, 0x41, 0xff, 0xff, 0x03, 0x0b, 0x02, 0x61,
    0x62,
};

// Two custom sections, "a" holding "xy" and "b" empty, and nothing else
static unsigned char customwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x01, 0x61,
    0x78, 0x79, 0x00, 0x02, 0x01, 0x62,
};


// tailwasm, from wat2wasm 1.0.42 (tail calls on by default; so is the
// load mask), and tailpeerwasm, (func (export "f") (param
// i32) (result i32) unreachable) at 0x20. Offsets are wasm-objdump's:
//   (module
//     (import "env" "h" (func $h (param i32) (result i32)))
//     (import "env" "peer" (func $peer (param i32) (result i32)))
//     (type $ii (func (param i32) (result i32)))
//     (table 2 funcref)
//     (elem (i32.const 0) $h $peer)
//     (func $deep (export "deep") (param i32) (result i32)
//       local.get 0 i32.eqz
//       if unreachable end                          ;; 0x6d
//       local.get 0 i32.const 1 i32.sub
//       return_call $deep)                          ;; 0x74
//     (func $outer (export "outer") (param i32) (result i32)
//       local.get 0 call $deep)                     ;; 0x7b
//     (func $th (param i32) (result i32)
//       local.get 0 return_call $h)                 ;; 0x82
//     (func $thi (param i32) (result i32)
//       local.get 0 local.get 0
//       return_call_indirect (type $ii))            ;; 0x8b
//     (func $tp (param i32) (result i32)
//       local.get 0 return_call $peer)              ;; 0x93
//     (func (export "th") (param i32) (result i32)
//       local.get 0 call $th)                       ;; 0x9a
//     (func (export "thi") (param i32) (result i32)
//       local.get 0 call $thi)                      ;; 0xa1
//     (func (export "tp") (param i32) (result i32)
//       local.get 0 call $tp))                      ;; 0xa8
static unsigned char tailwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x14, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x68, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x04, 0x70, 0x65, 0x65, 0x72,
    0x00, 0x00, 0x03, 0x09, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x04, 0x04, 0x01, 0x70, 0x00, 0x02, 0x07, 0x20, 0x05, 0x04, 0x64,
    0x65, 0x65, 0x70, 0x00, 0x02, 0x05, 0x6f, 0x75, 0x74, 0x65, 0x72, 0x00,
    0x03, 0x02, 0x74, 0x68, 0x00, 0x07, 0x03, 0x74, 0x68, 0x69, 0x00, 0x08,
    0x02, 0x74, 0x70, 0x00, 0x09, 0x09, 0x08, 0x01, 0x00, 0x41, 0x00, 0x0b,
    0x02, 0x00, 0x01, 0x0a, 0x46, 0x08, 0x10, 0x00, 0x20, 0x00, 0x45, 0x04,
    0x40, 0x00, 0x0b, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x12, 0x02, 0x0b, 0x06,
    0x00, 0x20, 0x00, 0x10, 0x02, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x12, 0x00,
    0x0b, 0x09, 0x00, 0x20, 0x00, 0x20, 0x00, 0x13, 0x00, 0x00, 0x0b, 0x06,
    0x00, 0x20, 0x00, 0x12, 0x01, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x04,
    0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x05, 0x0b, 0x06, 0x00, 0x20, 0x00,
    0x10, 0x06, 0x0b,
};

static unsigned char tailpeerwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01,
    0x66, 0x00, 0x00, 0x0a, 0x05, 0x01, 0x03, 0x00, 0x00, 0x0b,
};

static int checks;
static int failures;

#define EXPECT(c)                                                           \
    do {                                                                    \
        checks++;                                                           \
        if (!(c)) {                                                         \
            failures++;                                                     \
            fprintf(stderr, "%s:%d: EXPECT(%s)\n", __FILE__, __LINE__, #c); \
        }                                                                   \
    } while (0)

#define COUNT(a)  ((swashm_Size)(sizeof(a) / sizeof(*(a))))

static char permmem[1<<21];
// 120 MiB (M11, M13, M16): a store whose modules have a struct or array
// type claims a cage's pad and reserve (about 87 KB) at instantiation.
static char poolmem[120<<20];
static swashm_Size poolused;

static swashm_Arena region(swashm_Size len)
{
    swashm_Arena r;
    if (len > (swashm_Size)sizeof(poolmem) - poolused) {
        fprintf(stderr, "api: pool exhausted\n");
        exit(2);
    }
    r.beg = poolmem + poolused;
    r.end = r.beg + len;
    poolused += len;
    return r;
}

// Memory of its own for a test to free when done with its stores: the
// pool gives nothing back
static swashm_Arena heapregion(swashm_Size len)
{
    swashm_Arena r;
    r.beg = (char *)malloc((size_t)len);
    if (!r.beg) {
        fprintf(stderr, "api: out of memory\n");
        exit(2);
    }
    r.end = r.beg + len;
    return r;
}

static swashm_Arena perm = {permmem, permmem + sizeof(permmem)};

static swashm_Module *load(unsigned char *wasm, swashm_Size len)
{
    swashm_Arena scratch = {0, 0};
    swashm_Str   input   = {wasm, len};
    swashm_Load  ld      = swashm_load(&perm, scratch, input, 0);
    EXPECT(ld.module != 0);
    if (!ld.module) {
        fprintf(stderr, "api: load: %.*s\n", (int)ld.message.len,
                (char *)ld.message.data);
    }
    return ld.module;
}

#define LOAD(w) load(w, COUNT(w))

// Load with features f (0: everything implemented, GC included).
static swashm_Module *loadf(unsigned char *wasm, swashm_Size len, unsigned f)
{
    swashm_Arena      scratch = {0, 0};
    swashm_Str        input   = {wasm, len};
    swashm_LoadConfig conf;
    memset(&conf, 0, sizeof(conf));
    conf.features = f;
    swashm_Load ld = swashm_load(&perm, scratch, input, &conf);
    EXPECT(ld.module != 0);
    return ld.module;
}

static int streq(swashm_Str a, char const *b)
{
    size_t len = strlen(b);
    return a.len==(swashm_Size)len && (!len || !memcmp(a.data, b, len));
}

static swashm_Str S(char const *s)
{
    swashm_Str r;
    r.data = (unsigned char *)s;
    r.len  = (swashm_Size)strlen(s);
    return r;
}

static swashm_Val i32v(int v)
{
    swashm_Val r;
    memset(&r, 0, sizeof(r));
    r.type   = SWASHM_I32;
    r.as.i32 = v;
    return r;
}

static swashm_Val typed(swashm_Type t)
{
    swashm_Val r;
    memset(&r, 0, sizeof(r));
    r.type = t;
    return r;
}

static swashm_ExternType limits(int kind, swashm_Type type,
                                unsigned long long min,
                                unsigned long long max, int flags)
{
    swashm_ExternType t;
    memset(&t, 0, sizeof(t));
    t.kind  = kind;
    t.type  = type;
    t.min   = min;
    t.max   = max;
    t.flags = flags;
    return t;
}

static swashm_Extern ext(int kind, void *p)
{
    swashm_Extern e;
    e.kind   = kind;
    e.as.ptr = p;
    return e;
}

static swashm_Func *exportfunc(swashm_Instance *inst, char const *name)
{
    swashm_Extern e = swashm_export(inst, S(name));
    EXPECT(e.kind == SWASHM_EXTERN_FUNC);
    return e.as.func;
}

static int nopcalls;

static int nop(swashm_Call *call)
{
    (void)call;
    nopcalls++;
    return SWASHM_OK;
}


// Stores, execs, fuel, types

static void test_store(void)
{
    swashm_Arena  tiny  = region(32);
    swashm_Arena  keep  = tiny;
    EXPECT(!swashm_newstore(&tiny, 0));
    EXPECT(tiny.beg==keep.beg && tiny.end==keep.end);
    EXPECT(!swashm_newstore(0, 0));

    swashm_Arena  r = region(4<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    EXPECT(s && r.beg==r.end);
    swashm_Exec  *x = swashm_newexec(s, 0);
    EXPECT(x != 0);
    EXPECT(swashm_fuel(x) == SWASHM_FUELMAX);
    swashm_setfuel(x, -1);
    EXPECT(swashm_fuel(x) == 0);
    swashm_setfuel(x, 0x7fffffffffffffffLL);
    EXPECT(swashm_fuel(x) == SWASHM_FUELMAX);
    swashm_ExecConfig big;
    memset(&big, 0, sizeof(big));
    big.stack = 16<<20;
    EXPECT(!swashm_newexec(s, &big));

    swashm_Type p[2] = {SWASHM_I32, SWASHM_F64};
    swashm_Type q[1] = {SWASHM_EXTERNREF};
    swashm_FuncType *t  = swashm_newfunctype(s, p, 2, q, 1);
    swashm_FuncType *t2 = swashm_newfunctype(s, p, 2, q, 1);
    EXPECT(t && t==t2);
    swashm_Signature sig = swashm_signature(t);
    EXPECT(sig.nparams==2 && sig.nresults==1 && sig.params[1]==SWASHM_F64);
    EXPECT(sig.results[0] == SWASHM_EXTERNREF);
    swashm_Func *f = swashm_newfunc(s, t, nop, 0);
    EXPECT(f && swashm_functypeof(f)==t);
    swashm_Extern fe = ext(SWASHM_EXTERN_FUNC, f);
    swashm_ExternType et = swashm_externtype(fe);
    EXPECT(et.kind==SWASHM_EXTERN_FUNC && et.sig.nparams==2);

    // Misuse is refused, not followed
    EXPECT(swashm_call(x, 0, 0, 0, 0, 0).status == SWASHM_BADCALL);
    EXPECT(swashm_call(0, f, 0, 0, 0, 0).status == SWASHM_BADCALL);
    swashm_Val args[2] = {i32v(1), typed(SWASHM_F64)};
    swashm_Val res;
    EXPECT(swashm_call(x, f, args, 1, &res, 1).status == SWASHM_BADCALL);
    args[1].type = SWASHM_F32;
    EXPECT(swashm_call(x, f, args, 2, &res, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    swashm_abandon(x);
    EXPECT(swashm_instancestate(0) == SWASHM_FAILED);
    EXPECT(!swashm_moduleof(0) && !swashm_memoryof(0, 0));
    EXPECT(swashm_backtrace(x, 0, 0) == 0);
    EXPECT(streq(swashm_statusname(SWASHM_LINKERR), "link error"));
    EXPECT(nopcalls == 0);

    // The execution tests' modules load, and their imports read back
    swashm_Module *hm = LOAD(hostwasm);
    swashm_Module *sm = LOAD(startwasm);
    swashm_Module *hs = LOAD(hoststartwasm);
    if (hm && sm && hs) {
        EXPECT(swashm_importcount(hm) == 2);
        EXPECT(swashm_importcount(sm) == 0);
        swashm_Port h = swashm_importinfo(hs, 0);
        EXPECT(streq(h.module, "env") && streq(h.name, "h"));
        EXPECT(h.type.kind==SWASHM_EXTERN_FUNC && h.type.sig.nparams==0);

        // An import count that differs from the module's is misuse
        swashm_Result res = swashm_instantiate(x, hs, 0, 0);
        EXPECT(res.status==SWASHM_BADCALL && !res.instance);
    }
}


// Host objects, the linker, imports

static void test_link(void)
{
    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Module *m = LOAD(importswasm);
    if (!s || !x || !m) {
        return;
    }
    EXPECT(swashm_importcount(m) == 5);

    swashm_Type i32 = SWASHM_I32;
    swashm_Func *f = swashm_newfunc(s, swashm_newfunctype(s, &i32, 1, &i32, 1),
                                    nop, 0);
    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF,
                                  10, 20, SWASHM_HASMAX);
    swashm_Table *t = swashm_newtable(s, &tt, typed(SWASHM_FUNCREF));
    swashm_ExternType mt = limits(SWASHM_EXTERN_MEMORY, 0, 1, 2,
                                  SWASHM_HASMAX);
    swashm_Memory *mem = swashm_newmemory(s, &mt);
    swashm_ExternType gt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I32, 0, 0, 0);
    swashm_Global *g = swashm_newglobal(s, &gt, i32v(666));
    swashm_ExternType mgt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I64, 0, 0,
                                   SWASHM_MUTABLE);
    swashm_Global *mg = swashm_newglobal(s, &mgt, typed(SWASHM_I64));
    EXPECT(f && t && mem && g && mg);

    swashm_Linker *l = swashm_newlinker(s);
    swashm_Str env = S("env");
    EXPECT(swashm_define(l, env, S("f"), ext(SWASHM_EXTERN_FUNC, f)) == 0);
    EXPECT(swashm_define(l, env, S("t"), ext(SWASHM_EXTERN_TABLE, t)) == 0);
    EXPECT(swashm_define(l, env, S("m"), ext(SWASHM_EXTERN_MEMORY, mem)) == 0);
    EXPECT(swashm_define(l, env, S("g"), ext(SWASHM_EXTERN_GLOBAL, g)) == 0);

    swashm_Extern imports[5];
    swashm_Result res = swashm_resolve(l, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==4);
    EXPECT(streq(res.message, "unknown import"));
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==4 && !res.instance);
    EXPECT(streq(res.message, "unknown import"));

    // The linker ignores kinds: a mismatch is instantiate's
    EXPECT(swashm_define(l, env, S("mg"), ext(SWASHM_EXTERN_GLOBAL, g)) == 0);
    res = swashm_resolve(l, m, imports, 5);
    EXPECT(res.status == SWASHM_OK);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==4);
    EXPECT(streq(res.message, "incompatible import type"));
    EXPECT(swashm_define(l, env, S("mg"), ext(SWASHM_EXTERN_GLOBAL, mg)) == 0);
    swashm_resolve(l, m, imports, 5);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_OK && res.instance);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    EXPECT(swashm_instancestate(inst)==SWASHM_READY);
    EXPECT(swashm_moduleof(inst) == m);
    EXPECT(swashm_export(inst, S("f")).as.func == f);
    EXPECT(swashm_export(inst, S("t")).as.table == t);
    EXPECT(swashm_export(inst, S("m")).as.memory == mem);
    EXPECT(swashm_export(inst, S("g")).as.global == g);
    EXPECT(swashm_memoryof(inst, 0) == mem);
    EXPECT(!swashm_export(inst, S("x")).kind);

    // Current sizes count: a memory of 0 pages links once it grows
    swashm_ExternType m0 = limits(SWASHM_EXTERN_MEMORY, 0, 0, 2,
                                  SWASHM_HASMAX);
    swashm_Memory *small = swashm_newmemory(s, &m0);
    imports[2] = ext(SWASHM_EXTERN_MEMORY, small);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_LINKERR && res.import==2);
    EXPECT(swashm_memgrow(small, 1) == 0);
    EXPECT(swashm_memgrow(small, 2) == -1);
    res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status == SWASHM_OK);
    swashm_ExternType st = swashm_externtype(ext(SWASHM_EXTERN_MEMORY, small));
    EXPECT(st.min==1 && st.max==2 && st.flags==SWASHM_HASMAX);

    // A registered instance serves later imports
    EXPECT(swashm_defineinstance(l, S("test"), inst) == SWASHM_OK);
    EXPECT(swashm_define(l, S("test"), S("x"), ext(9, f)) == SWASHM_BADCALL);
    swashm_Module *add = LOAD(addwasm);
    swashm_Result  ra  = swashm_instantiate(x, add, 0, 0);
    EXPECT(ra.status == SWASHM_OK);
    EXPECT(swashm_defineinstance(l, S("a"), ra.instance) == SWASHM_OK);
    swashm_Module *re = LOAD(reexportwasm);
    swashm_Extern  reimp[2];
    res = swashm_resolve(l, re, reimp, 2);
    EXPECT(res.status == SWASHM_OK);
    res = swashm_instantiate(x, re, reimp, 2);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        EXPECT(swashm_export(res.instance, S("add2")).as.func ==
               swashm_export(ra.instance, S("add")).as.func);
    }
    EXPECT(swashm_resolve(l, re, reimp, 1).status == SWASHM_BADCALL);
}


// Initializers and segments

static void test_init(void)
{
    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    if (!s || !x) {
        return;
    }

    swashm_Module *gm = LOAD(globalswasm);
    swashm_ExternType gt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I32, 0, 0, 0);
    swashm_Extern gimp = ext(SWASHM_EXTERN_GLOBAL,
                             swashm_newglobal(s, &gt, i32v(666)));
    swashm_Result res = swashm_instantiate(x, gm, &gimp, 1);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Instance *inst = res.instance;
        swashm_Val v = swashm_globalget(swashm_export(inst, S("i32")).as.global);
        EXPECT(v.type==SWASHM_I32 && v.as.i32==42);
        v = swashm_globalget(swashm_export(inst, S("copy")).as.global);
        EXPECT(v.as.i32 == 666);
        v = swashm_globalget(swashm_export(inst, S("f64")).as.global);
        EXPECT(v.type==SWASHM_F64 && v.as.f64==0xc002000000000000ull);
        v = swashm_globalget(swashm_export(inst, S("fref")).as.global);
        EXPECT(v.type==SWASHM_FUNCREF && v.as.func==exportfunc(inst, "h"));
        swashm_Global *i64 = swashm_export(inst, S("i64")).as.global;
        swashm_Val nv = typed(SWASHM_I64);
        nv.as.i64 = 5;
        EXPECT(swashm_globalset(i64, nv) == SWASHM_OK);
        EXPECT(swashm_globalget(i64).as.i64 == 5);
        EXPECT(swashm_globalset(i64, i32v(5)) == SWASHM_BADCALL);
        swashm_Global *i32 = swashm_export(inst, S("i32")).as.global;
        EXPECT(swashm_globalset(i32, i32v(1)) == SWASHM_BADCALL);
        swashm_ExternType et = swashm_externtype(ext(SWASHM_EXTERN_GLOBAL, i64));
        EXPECT(et.type==SWASHM_I64 && et.flags==SWASHM_MUTABLE);
        v = swashm_globalget(swashm_export(inst, S("v128")).as.global);
        EXPECT(v.type==SWASHM_V128 && v.as.v128.bytes[8]==3);
    }

    swashm_Module *sm = LOAD(segmentswasm);
    res = swashm_instantiate(x, sm, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Instance *inst = res.instance;
        swashm_Table *t = swashm_export(inst, S("t")).as.table;
        EXPECT(swashm_tablesize(t) == 4);
        EXPECT(!swashm_tableget(t, 0).as.func);
        EXPECT(swashm_tableget(t, 1).as.func == exportfunc(inst, "a"));
        EXPECT(swashm_tableget(t, 2).as.func == exportfunc(inst, "b"));
        EXPECT(!swashm_tableget(t, 4).type);
        swashm_Str b = swashm_membytes(swashm_export(inst, S("m")).as.memory);
        EXPECT(b.len==65536 && !memcmp(b.data+8, "hello", 5));
        EXPECT(swashm_tablegrow(t, 2, typed(SWASHM_FUNCREF)) == 4);
        EXPECT(swashm_tablesize(t) == 6);
        swashm_Val fv = typed(SWASHM_FUNCREF);
        fv.as.func = exportfunc(inst, "a");
        EXPECT(swashm_tableset(t, 5, fv) == SWASHM_OK);
        EXPECT(swashm_tableget(t, 5).as.func == fv.as.func);
    }

    // Out of bounds segments trap, and earlier writes stay
    swashm_Module *eo = LOAD(elemoobwasm);
    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 3, 0, 0);
    swashm_Table *t = swashm_newtable(s, &tt, typed(SWASHM_FUNCREF));
    swashm_ExternType mt = limits(SWASHM_EXTERN_MEMORY, 0, 1, 0, 0);
    swashm_Memory *mem = swashm_newmemory(s, &mt);
    swashm_Extern eimp[2] = {
        ext(SWASHM_EXTERN_TABLE, t), ext(SWASHM_EXTERN_MEMORY, mem)
    };
    res = swashm_instantiate(x, eo, eimp, 2);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_TABLE);
    EXPECT(streq(res.message, "out of bounds table access"));
    EXPECT(res.instance && swashm_instancestate(res.instance)==SWASHM_FAILED);
    EXPECT(swashm_tableget(t, 0).as.func != 0);
    EXPECT(!swashm_tableget(t, 2).as.func);
    EXPECT(!swashm_export(res.instance, S("f")).kind);
    EXPECT(!swashm_membytes(mem).data[0]);
    // A failed instance's tables are still there by module index, here
    // only the import
    EXPECT(!swashm_exportat(res.instance, 0).kind);
    EXPECT(swashm_tableof(res.instance, 0) == t);
    EXPECT(!swashm_tableof(res.instance, 1));
    EXPECT(!swashm_tableof(res.instance, -1));
    EXPECT(!swashm_globalof(res.instance, 0));
    EXPECT(!swashm_tableof(0, 0) && !swashm_globalof(0, 0));

    swashm_Module *dm = LOAD(dataoobwasm);
    swashm_Extern dimp = ext(SWASHM_EXTERN_MEMORY, mem);
    res = swashm_instantiate(x, dm, &dimp, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_MEMORY);
    EXPECT(streq(res.message, "out of bounds memory access"));
    EXPECT(!memcmp(swashm_membytes(mem).data, "ab", 2));

    // The store's caps
    swashm_Module *lm = LOAD(limitswasm);
    swashm_Arena   rl = region(2<<20);
    swashm_Config  cl;
    memset(&cl, 0, sizeof(cl));
    cl.mempages = 1;
    swashm_Store  *sl = swashm_newstore(&rl, &cl);
    swashm_ExecConfig ec;
    memset(&ec, 0, sizeof(ec));
    ec.stack = 4096;
    swashm_Exec   *xl = swashm_newexec(sl, &ec);
    res = swashm_instantiate(xl, lm, 0, 0);
    EXPECT(res.status==SWASHM_LIMIT && !res.instance);
}


// The linear memory hook

static char hookbuf[1<<18];
static int  hookfrees;

static void *hook(void *ctx, void *ptr, swashm_Size old, swashm_Size size,
                  swashm_Size max)
{
    (void)ctx;
    (void)max;
    if (!ptr) {
        if (size > (swashm_Size)sizeof(hookbuf)) {
            return 0;
        }
        memset(hookbuf, 0, (size_t)size);
        return hookbuf;
    } else if (!size) {
        hookfrees++;
        return 0;
    } else if (size > (swashm_Size)sizeof(hookbuf)) {
        return 0;
    }
    memset(hookbuf+old, 0, (size_t)(size - old));
    return ptr;
}

static void test_hook(void)
{
    swashm_Arena  r = region(1<<20);
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.alloc = hook;
    swashm_Store *s = swashm_newstore(&r, &c);
    swashm_ExternType mt = limits(SWASHM_EXTERN_MEMORY, 0, 1, 8,
                                  SWASHM_HASMAX);
    swashm_Memory *m = swashm_newmemory(s, &mt);
    EXPECT(m && swashm_membytes(m).data==(unsigned char *)hookbuf);
    EXPECT(swashm_memgrow(m, 2) == 1);
    EXPECT(swashm_membytes(m).data == (unsigned char *)hookbuf);
    EXPECT(swashm_membytes(m).len == 3*65536);
    EXPECT(swashm_memgrow(m, 2) == -1);     // the hook refuses
    EXPECT(swashm_membytes(m).len == 3*65536);
    swashm_release(s);
    EXPECT(hookfrees == 1);
}


#if SWASHM_API_EXEC
// Execution: needs the translator, the linker and the interpreter (M2)

static int hostmode;
static int yieldcalls;
static int yieldresumed;
static swashm_Func *nestedadd;

static int doubler(swashm_Call *call)
{
    swashm_Memory *mem = swashm_memoryof(call->caller, 0);
    EXPECT(mem!=0 || !call->caller);       // no caller: called directly
    EXPECT(call->nparams==1 && call->nresults==1);
    if (mem) {
        swashm_membytes(mem).data[10] = 77;
    }
    int v = (int)(unsigned)call->slots[0];
    switch (hostmode) {
    case 1: {                               // a reentrant call
        swashm_Val args[2] = {i32v(v), i32v(100)};
        swashm_Val res;
        swashm_Result r = swashm_call(call->exec, nestedadd, args, 2, &res, 1);
        EXPECT(r.status == SWASHM_OK);
        v = res.as.i32;
    } break;
    case 2:
        return swashm_trap(call, S("host says no"));
    default:
        v *= 2;
    }
    call->slots[0] = (unsigned)v;
    return SWASHM_OK;
}

static int yielder(swashm_Call *call)
{
    yieldcalls++;
    if (!call->resumed) {
        return SWASHM_YIELDED;
    }
    yieldresumed++;
    return SWASHM_OK;
}

static void test_exec(void)
{
    swashm_Arena   r = region(8<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Module *m = LOAD(addwasm);
    swashm_Result  res = swashm_instantiate(x, m, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }

    swashm_Val args[2] = {i32v(2), i32v(3)};
    swashm_Val out;
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.type==SWASHM_I32 && out.as.i32==5);

    long long before = swashm_fuel(x);
    args[0] = i32v(20);
    res = swashm_call(x, exportfunc(inst, "fib"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==6765);
    EXPECT(swashm_fuel(x) < before);

    unsigned long long slots[2] = {40, 2};
    res = swashm_callraw(x, exportfunc(inst, "add"), slots, 2);
    EXPECT(res.status==SWASHM_OK && slots[0]==42);

    // Fuel stops are resumable; abandoning drops the call
    swashm_Func *loop = exportfunc(inst, "loop");
    swashm_setfuel(x, 1000);
    res = swashm_call(x, loop, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable && res.need>0);
    EXPECT(swashm_call(x, loop, 0, 0, 0, 0).status == SWASHM_BADCALL);
    swashm_setfuel(x, 1000);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    swashm_abandon(x);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    swashm_setfuel(x, SWASHM_FUELMAX);
    swashm_interrupt(x);
    res = swashm_call(x, loop, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
    swashm_abandon(x);

    // Traps, exhaustion, backtraces
    res = swashm_call(x, exportfunc(inst, "trap"), 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(streq(res.message, "unreachable"));
    swashm_Frame frames[4];
    EXPECT(swashm_backtrace(x, frames, 4) == 1);
    EXPECT(frames[0].funcidx==3 && frames[0].instance==inst);
    res = swashm_call(x, exportfunc(inst, "rec"), 0, 0, 0, 0);
    EXPECT(res.status == SWASHM_EXHAUSTED);
    EXPECT(streq(res.message, "call stack exhausted"));
    EXPECT(swashm_backtrace(x, frames, 4) > 4);

    // memory.grow
    args[0] = i32v(2);
    res = swashm_call(x, exportfunc(inst, "grow"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
    swashm_Memory *mem = swashm_export(inst, S("m")).as.memory;
    EXPECT(swashm_membytes(mem).len == 3*65536);

    // Host functions: arguments in place, the caller's memory, traps,
    // yields, reentrant calls
    swashm_Type i32 = SWASHM_I32;
    swashm_FuncType *ii = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Extern himp[2] = {
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, ii, doubler, 0)),
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, yielder, 0))
    };
    swashm_Module *hm = LOAD(hostwasm);
    res = swashm_instantiate(x, hm, himp, 2);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *hi = res.instance;
    if (!hi) {
        return;
    }
    nestedadd = exportfunc(inst, "add");
    args[0] = i32v(21);
    res = swashm_call(x, exportfunc(hi, "callh"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==42);
    EXPECT(swashm_membytes(swashm_export(hi, S("m")).as.memory).data[10] == 77);
    hostmode = 1;
    res = swashm_call(x, exportfunc(hi, "callh"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==121);
    hostmode = 2;
    res = swashm_call(x, exportfunc(hi, "callh"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(streq(res.message, "host says no"));
    hostmode = 0;
    res = swashm_call(x, exportfunc(hi, "cally"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable && yieldcalls==1);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5);
    EXPECT(yieldcalls==2 && yieldresumed==1);
    res = swashm_call(x, himp[0].as.func, args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==42);

    // Start functions
    swashm_Module *sm = LOAD(startwasm);
    res = swashm_instantiate(x, sm, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Memory *sm0 = swashm_export(res.instance, S("m")).as.memory;
        EXPECT(swashm_membytes(sm0).data[3] == 99);
    }
    swashm_Module *hs = LOAD(hoststartwasm);
    swashm_Extern  nopimp = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, nop, 0));
    nopcalls = 0;
    res = swashm_instantiate(x, hs, &nopimp, 1);
    EXPECT(res.status==SWASHM_OK && nopcalls==1);
}


// v128 through host function slots and the raw interface: two slots
// per v128 holding its 16-byte little-endian image, in either byte
// order of the host

static int v128calls;
static int v128bad;

// (v128 i32 v128) -> (i32 v128): arguments a, i, b in slots 0-1, 2,
// 3-4; results i*10 in slot 0 and a+b bytewise in slots 1-2
static int v128host(swashm_Call *call)
{
    unsigned char a[16], b[16], r[16];
    v128calls++;
    if (call->nparams!=5 || call->nresults!=3) {
        v128bad++;
        return SWASHM_OK;
    }
    memcpy(a, call->slots+0, 16);
    unsigned i = (unsigned)call->slots[2];
    memcpy(b, call->slots+3, 16);
    for (int k = 0; k < 16; k++) {
        v128bad += a[k]!=k || b[k]!=100+k;
        r[k] = (unsigned char)(a[k] + b[k]);
    }
    v128bad += i != 7;
    call->slots[0] = i * 10;
    memcpy(call->slots+1, r, 16);
    return SWASHM_OK;
}

static void test_v128(void)
{
    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Type    p[3] = {SWASHM_V128, SWASHM_I32, SWASHM_V128};
    swashm_Type    q[2] = {SWASHM_I32, SWASHM_V128};
    swashm_Func   *h = swashm_newfunc(s, swashm_newfunctype(s, p, 3, q, 2),
                                      v128host, 0);
    swashm_Extern  himp = ext(SWASHM_EXTERN_FUNC, h);
    swashm_Module *m = LOAD(v128wasm);
    swashm_Result  res = swashm_instantiate(x, m, &himp, 1);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }

    swashm_Val args[3] = {typed(SWASHM_V128), i32v(7), typed(SWASHM_V128)};
    for (int k = 0; k < 16; k++) {
        args[0].as.v128.bytes[k] = (unsigned char)k;
        args[2].as.v128.bytes[k] = (unsigned char)(100 + k);
    }

    // Wasm to host and back: f returns (a+b) + a as i32x4, with no
    // carries between bytes, and i*10 + 1
    swashm_Val out[2];
    memset(out, 0, sizeof(out));
    res = swashm_call(x, exportfunc(inst, "f"), args, 3, out, 2);
    EXPECT(res.status == SWASHM_OK);
    EXPECT(v128calls==1 && !v128bad);
    EXPECT(out[0].type==SWASHM_V128 && out[1].type==SWASHM_I32);
    EXPECT(out[1].as.i32 == 71);
    int ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= out[0].as.v128.bytes[k] == 100 + 3*k;
    }
    EXPECT(ok);

    // The host function called directly, through Vals and raw slots
    memset(out, 0, sizeof(out));
    res = swashm_call(x, h, args, 3, out, 2);
    EXPECT(res.status==SWASHM_OK && v128calls==2 && !v128bad);
    EXPECT(out[0].type==SWASHM_I32 && out[0].as.i32==70);
    EXPECT(out[1].type == SWASHM_V128);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= out[1].as.v128.bytes[k] == 100 + 2*k;
    }
    EXPECT(ok);

    unsigned long long slots[5];
    memcpy(slots+0, args[0].as.v128.bytes, 16);
    slots[2] = 7;
    memcpy(slots+3, args[2].as.v128.bytes, 16);
    EXPECT(swashm_callraw(x, h, slots, 4).status == SWASHM_BADCALL);
    EXPECT(v128calls == 2);
    res = swashm_callraw(x, h, slots, 5);
    EXPECT(res.status==SWASHM_OK && v128calls==3 && !v128bad);
    EXPECT((unsigned)slots[0] == 70);
    unsigned char bytes[16];
    memcpy(bytes, slots+1, 16);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= bytes[k] == 100 + 2*k;
    }
    EXPECT(ok);

    // Raw calls into Wasm: g's four argument slots and two result slots
    swashm_Func *g = exportfunc(inst, "g");
    memcpy(slots+0, args[0].as.v128.bytes, 16);
    memcpy(slots+2, args[2].as.v128.bytes, 16);
    EXPECT(swashm_callraw(x, g, slots, 3).status == SWASHM_BADCALL);
    res = swashm_callraw(x, g, slots, 4);
    EXPECT(res.status == SWASHM_OK);
    memcpy(bytes, slots, 16);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= bytes[k] == 100 + 2*k;
    }
    EXPECT(ok);

    // f raw: five argument slots, three result slots, through the host
    memcpy(slots+0, args[0].as.v128.bytes, 16);
    slots[2] = 7;
    memcpy(slots+3, args[2].as.v128.bytes, 16);
    res = swashm_callraw(x, exportfunc(inst, "f"), slots, 5);
    EXPECT(res.status==SWASHM_OK && v128calls==4 && !v128bad);
    memcpy(bytes, slots, 16);
    ok = 1;
    for (int k = 0; k < 16; k++) {
        ok &= bytes[k] == 100 + 3*k;
    }
    EXPECT(ok && (unsigned)slots[2]==71);
}


// Nested calls whose failure the host ignores, passes on, or follows
// with its own; backtraces through host functions; calls into a store
// from its memory hook; stale reference words

static int           nestmode;
static swashm_Func  *nestg;
static swashm_Func  *nestt2;
static swashm_Func  *nestcallf;
static swashm_Exec  *nestidle;              // idle after a trap
static swashm_Exec  *neststopped;           // suspended in a yield
static int           nestystatus;
static int           nestycalls;
static int           nestyresumed;
static swashm_Frame  nestfr[8];
static swashm_Size   nestn;

static int nestf(swashm_Call *call)
{
    swashm_Val    arg = i32v(nestmode==0 ? 0 : 5);
    swashm_Val    res;
    swashm_Result r;
    switch (nestmode) {
    case 0:                                 // g(0) yields, unresumable:
        r = swashm_call(call->exec, nestg, &arg, 1, &res, 1);
        nestystatus = r.status;             //   ignored
        EXPECT(!r.resumable);
        return SWASHM_OK;
    case 1:                                 // a nested trap, passed on
        r = swashm_call(call->exec, nestt2, &arg, 1, &res, 1);
        nestn = swashm_backtrace(call->exec, nestfr, 8);
        return r.status;
    case 2:                                 // a nested trap, swallowed
        r = swashm_call(call->exec, nestt2, &arg, 1, &res, 1);
        EXPECT(r.status == SWASHM_TRAP);
        return SWASHM_OK;
    case 3:
        return swashm_trap(call, S("nest says no"));
    case 4:
        return call->resumed ? SWASHM_OK : SWASHM_YIELDED;
    case 5:                                 // recursion to the reentry cap
        r = swashm_call(call->exec, nestcallf, &arg, 1, &res, 1);
        if (nestidle) {                     // where other execs are refused
            EXPECT(swashm_backtrace(nestidle, 0, 0) == 1);
            r = swashm_call(nestidle, nestt2, &arg, 1, &res, 1);
            EXPECT(r.status == SWASHM_EXHAUSTED);
            EXPECT(swashm_backtrace(nestidle, 0, 0) == 0);
            EXPECT(swashm_resume(neststopped).status == SWASHM_EXHAUSTED);
            nestidle = 0;
        }
        return r.status;
    }
    return SWASHM_OK;
}

static int nesty(swashm_Call *call)
{
    nestycalls++;
    if (!call->resumed) {
        return SWASHM_YIELDED;
    }
    nestyresumed++;
    return SWASHM_OK;
}

static swashm_Instance *nestinst(swashm_Store *s, swashm_Exec *x,
                                 swashm_Func **hf)
{
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv  = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Extern    imp[2];
    *hf    = swashm_newfunc(s, ii, nestf, 0);
    imp[0] = ext(SWASHM_EXTERN_FUNC, *hf);
    imp[1] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, nesty, 0));
    swashm_Result res = swashm_instantiate(x, LOAD(nestwasm), imp, 2);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        nestg     = exportfunc(res.instance, "g");
        nestt2    = exportfunc(res.instance, "t2");
        nestcallf = exportfunc(res.instance, "callf");
    }
    return res.instance;
}

static void test_nest(void)
{
    swashm_Arena   r  = region(4<<20);
    swashm_Config  c;
    memset(&c, 0, sizeof(c));
    c.reentry = 3;
    swashm_Store  *s  = swashm_newstore(&r, &c);
    swashm_Exec   *x  = swashm_newexec(s, 0);
    swashm_Func   *hf = 0;
    swashm_Instance *inst = nestinst(s, x, &hf);
    if (!inst) {
        return;
    }
    swashm_Val    arg = i32v(1);
    swashm_Val    out;
    swashm_Frame  fr[8];
    swashm_Result res;

    // A nested stop the host ignores is no resume: the outer call of y
    // yields afresh, resumable, and only its rerun is resumed
    nestmode = 0;
    res = swashm_call(x, nestg, &arg, 1, &out, 1);
    EXPECT(nestystatus == SWASHM_YIELDED);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    EXPECT(nestycalls==2 && nestyresumed==0);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
    EXPECT(nestycalls==3 && nestyresumed==1);

    // A nested trap passed on keeps the stack it came from, innermost
    // first, the same from inside the host and after: t2, the host
    // function, callf
    nestmode = 1;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_DIVZERO);
    EXPECT(swashm_backtrace(x, fr, 8) == 3);
    EXPECT(fr[0].funcidx==3 && fr[0].instance==inst && fr[0].func==nestt2);
    EXPECT(fr[1].funcidx==-1 && fr[1].offset==-1 && !fr[1].instance);
    EXPECT(fr[1].func == hf);
    EXPECT(fr[2].funcidx==4 && fr[2].func==nestcallf);
    EXPECT(nestn==3 && nestfr[0].funcidx==3 && nestfr[1].func==hf);
    EXPECT(nestfr[2].offset == fr[2].offset);

    // A host function that traps or stops by itself is the innermost
    // frame, whether called from Wasm or directly; a swallowed nested
    // trap leaves nothing behind
    nestmode = 2;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
    nestmode = 3;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(streq(res.message, "nest says no"));
    EXPECT(swashm_backtrace(x, fr, 8) == 2);
    EXPECT(fr[0].func==hf && fr[0].funcidx==-1 && !fr[0].instance);
    EXPECT(fr[1].func==nestcallf && fr[1].funcidx==4);
    res = swashm_call(x, hf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(swashm_backtrace(x, fr, 8)==1 && fr[0].func==hf);
    nestmode = 4;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    EXPECT(swashm_backtrace(x, fr, 8) == 2);
    EXPECT(fr[0].func==hf && fr[1].func==nestcallf);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);

    // Each activation passes the reentry cap's EXHAUSTED on: every
    // level shows, host and caller, the deepest first. There a call on an
    // idle exec is refused too, and drops its last backtrace, while a
    // resume refused leaves the exec suspended, with its stop's
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack    = 4<<10;
    xc.frames   = 8;
    nestidle    = swashm_newexec(s, &xc);
    neststopped = swashm_newexec(s, &xc);
    EXPECT(nestidle && neststopped);
    arg = i32v(5);
    res = swashm_call(nestidle, nestt2, &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_TRAP);
    arg = i32v(1);
    res = swashm_call(neststopped, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    nestmode = 5;
    res = swashm_call(x, nestcallf, &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_EXHAUSTED);
    EXPECT(swashm_backtrace(x, fr, 8) == 6);
    EXPECT(fr[0].func==hf && fr[1].func==nestcallf);
    EXPECT(fr[4].func==hf && fr[5].func==nestcallf);
    EXPECT(!nestidle && swashm_backtrace(neststopped, fr, 8)==2);
    EXPECT(fr[0].func==hf && fr[1].func==nestcallf);
    nestmode = 4;
    res = swashm_resume(neststopped);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
    nestmode = 0;
}

static swashm_Store  *reenterstore;
static swashm_Exec   *reenterexec;
static swashm_Func   *reenterfunc;
static swashm_Memory *reentermem;
static swashm_Module *reentermod;
static int            reenterhooks;

// The memory hook, calling into its own store: every call is misuse
static void *reenterhook(void *ctx, void *ptr, swashm_Size old,
                         swashm_Size size, swashm_Size max)
{
    swashm_Store *s = reenterstore;
    if (s && size) {
        swashm_Type       i32 = SWASHM_I32;
        swashm_ExternType mt  = limits(SWASHM_EXTERN_MEMORY, 0, 1, 0, 0);
        swashm_Result     res;
        reenterhooks++;
        EXPECT(!swashm_newfunctype(s, &i32, 1, &i32, 1));
        EXPECT(!swashm_newexec(s, 0));
        EXPECT(!swashm_newmemory(s, &mt));
        EXPECT(!swashm_newlinker(s));
        res = swashm_call(reenterexec, reenterfunc, 0, 0, 0, 0);
        EXPECT(res.status == SWASHM_BADCALL);
        res = swashm_instantiate(reenterexec, reentermod, 0, 0);
        EXPECT(res.status==SWASHM_BADCALL && !res.instance);
        if (reentermem) {
            EXPECT(swashm_memgrow(reentermem, 1) == -1);
        }
    }
    return hook(ctx, ptr, old, size, max);
}

static void test_reenter(void)
{
    swashm_Arena  r = region(4<<20);
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.alloc = reenterhook;
    swashm_Store    *s  = swashm_newstore(&r, &c);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Func     *hf = 0;
    reenterexec  = swashm_newexec(s, 0);
    reenterfunc  = swashm_newfunc(s, vv, nop, 0);
    reentermod   = LOAD(startwasm);
    reenterstore = s;
    nopcalls     = 0;

    // instantiate's own memory comes from the hook, into planned space
    swashm_Instance *inst = nestinst(s, reenterexec, &hf);
    EXPECT(reenterhooks == 1);
    if (!inst) {
        return;
    }

    // memory.grow's hook runs with run()'s registers unsynced
    reentermem = swashm_export(inst, S("m")).as.memory;
    swashm_Val args[2] = {i32v(1000), i32v(234)};
    swashm_Val out;
    swashm_Result res = swashm_call(reenterexec, exportfunc(inst, "deep"),
                                    args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1234);
    EXPECT(reenterhooks==2 && nopcalls==0);
    EXPECT(swashm_membytes(reentermem).len == 2*65536);
    reenterstore = 0;
    reentermem   = 0;
    swashm_release(s);
}

// Reference words into a memory block growth abandoned, which ASan
// builds poison, are no functions: BADCALL, never a read of the block
static void test_stale(void)
{
    swashm_Arena   r  = region(4<<20);
    swashm_Store  *s  = swashm_newstore(&r, 0);
    swashm_Exec   *x  = swashm_newexec(s, 0);
    swashm_Func   *hf = 0;
    swashm_Instance *inst = nestinst(s, x, &hf);
    if (!inst) {
        return;
    }
    swashm_Memory *m   = swashm_export(inst, S("m")).as.memory;
    swashm_Table  *t   = swashm_export(inst, S("t")).as.table;
    unsigned char *old = swashm_membytes(m).data;
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    EXPECT(swashm_newfunc(s, vv, nop, 0) != 0);  // the memory is not newest
    EXPECT(swashm_memgrow(m, 1) == 1);
    EXPECT(swashm_membytes(m).data != old);      // so it moved

    swashm_Val v = typed(SWASHM_FUNCREF);
    for (int i = 0; i < 4; i++) {
        v.as.func = (swashm_Func *)(void *)(old + 64*i);
        EXPECT(swashm_tableset(t, 0, v) == SWASHM_BADCALL);
        EXPECT(swashm_tablegrow(t, 1, v) == -1);
    }
    EXPECT(swashm_tablesize(t) == 1);
    v.as.func = hf;
    EXPECT(swashm_tableset(t, 0, v) == SWASHM_OK);
    EXPECT(swashm_tableget(t, 0).as.func == hf);
}

// Module introspection, custom sections, concrete reference types,
// host fuel, externref words, and the 3.0 exception stubs

static int chargecalls;

static int charger(swashm_Call *call)
{
    chargecalls++;
    EXPECT(swashm_charge(call, -1) == SWASHM_BADCALL);
    EXPECT(swashm_charge(0, 1) == SWASHM_BADCALL);
    EXPECT(swashm_charge(call, 0) == SWASHM_OK);
    return swashm_charge(call, 1000);
}

static void test_misc(void)
{
    swashm_Module *m = LOAD(nestwasm);
    if (!m) {
        return;
    }
    EXPECT(swashm_exportcount(m) == 6);
    EXPECT(swashm_exportcount(0) == 0);
    swashm_Port p = swashm_exportinfo(m, 2);
    EXPECT(streq(p.name, "g") && !p.module.len);
    EXPECT(p.type.kind == SWASHM_EXTERN_FUNC);
    EXPECT(p.type.sig.nparams==1 && p.type.sig.nresults==1);
    EXPECT(p.type.sig.params[0]==SWASHM_I32);
    EXPECT(p.type.sig.results[0]==SWASHM_I32);
    p = swashm_exportinfo(m, 0);
    EXPECT(streq(p.name, "m") && p.type.kind==SWASHM_EXTERN_MEMORY);
    EXPECT(p.type.min==1 && !(p.type.flags & SWASHM_HASMAX));
    p = swashm_exportinfo(m, 1);
    EXPECT(p.type.kind==SWASHM_EXTERN_TABLE && p.type.type==SWASHM_FUNCREF);
    EXPECT(swashm_exportinfo(m, 6).type.kind == 0);
    EXPECT(swashm_exportinfo(m, -1).type.kind == 0);
    EXPECT(swashm_exportinfo(0, 0).type.kind == 0);
    EXPECT(swashm_exportindex(m, S("callf")) == 4);
    EXPECT(swashm_exportindex(m, S("deep")) == 5);
    EXPECT(swashm_exportindex(m, S("call")) == -1);
    EXPECT(swashm_exportindex(0, S("g")) == -1);

    swashm_Signature sig = swashm_modulesig(m, 2);
    EXPECT(sig.nparams==2 && sig.nresults==1);
    EXPECT(sig.params[0]==SWASHM_I32 && sig.params[1]==SWASHM_I32);
    sig = swashm_modulesig(m, 1);
    EXPECT(sig.nparams==0 && sig.nresults==0);
    sig = swashm_modulesig(m, 3);
    EXPECT(!sig.params && !sig.results && !sig.nparams && !sig.nresults);
    EXPECT(swashm_modulesig(m, -1).nparams == 0);
    EXPECT(swashm_modulesig(0, 0).nparams == 0);

    // Custom sections only with SWASHM_LOAD_CUSTOM
    swashm_Arena scratch = {0, 0};
    swashm_Str   input   = {customwasm, COUNT(customwasm)};
    swashm_LoadConfig lc;
    memset(&lc, 0, sizeof(lc));
    lc.flags = SWASHM_LOAD_CUSTOM;
    swashm_Load  ld      = swashm_load(&perm, scratch, input, &lc);
    EXPECT(ld.module && swashm_customcount(ld.module)==2);
    swashm_Custom cs = swashm_customat(ld.module, 0);
    EXPECT(streq(cs.name, "a") && cs.data.len==2 && cs.data.data[1]=='y');
    cs = swashm_customat(ld.module, 1);
    EXPECT(streq(cs.name, "b") && !cs.data.len);
    EXPECT(!swashm_customat(ld.module, 2).name.len);
    EXPECT(!swashm_customat(ld.module, -1).name.len);
    ld = swashm_load(&perm, scratch, input, 0);
    EXPECT(ld.module && swashm_customcount(ld.module)==0);
    EXPECT(swashm_customcount(m)==0 && swashm_customcount(0)==0);
    EXPECT(!swashm_customat(0, 0).name.len);

    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    swashm_Type    i32 = SWASHM_I32;
    swashm_FuncType *ii = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Type    rt  = swashm_reftype(ii, 1);
    EXPECT((rt & SWASHM_CONCRETE) && !(rt & SWASHM_NONNULL));
    EXPECT(swashm_reftype(ii, 0) == (rt | SWASHM_NONNULL));
    EXPECT(swashm_reftype(vv, 1)>>32 != rt>>32);
    EXPECT(swashm_reftype(0, 1) == 0);
    // The documented encoding: low byte 0x01 under SWASHM_CONCRETE, not
    // the binary code, and only swashm_reftype's form is a type
    EXPECT((rt & 0xffffffff) == 0x201);
    EXPECT((swashm_reftype(ii, 0) & 0xffffffff) == 0x301);
    if (rt) {
        swashm_Type bad[] = {
            SWASHM_CONCRETE | (rt>>32<<32),
            (rt & ~(swashm_Type)0xff) | 0x63,
            (rt & ~(swashm_Type)0xff) | 0x64,
        };
        for (swashm_Size i = 0; i < COUNT(bad); i++) {
            EXPECT(!swashm_newfunctype(s, bad+i, 1, 0, 0));
        }
        EXPECT(swashm_newfunctype(s, &rt, 1, 0, 0) != 0);
    }

    // Host fuel: an OUTOFFUEL that consumed nothing, then the rerun
    swashm_Func  *cf = swashm_newfunc(s, vv, charger, 0);
    swashm_setfuel(x, 100);
    swashm_Result res = swashm_call(x, cf, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(res.need==1000 && swashm_fuel(x)==100 && chargecalls==1);
    swashm_setfuel(x, 1500);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && chargecalls==2);
    EXPECT(swashm_fuel(x) == 500);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // externref words round trip and are checked
    static int payload;
    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_EXTERNREF,
                                  2, 0, 0);
    swashm_Table *t = swashm_newtable(s, &tt, typed(SWASHM_EXTERNREF));
    swashm_Val    v = typed(SWASHM_EXTERNREF);
    v.as.ref = swashm_externref((size_t)&payload);
    EXPECT((v.as.ref & 3) == 2);
    EXPECT(swashm_tableset(t, 1, v) == SWASHM_OK);
    v = swashm_tableget(t, 1);
    EXPECT(v.type == SWASHM_EXTERNREF);
    EXPECT(swashm_externpayload(v.as.ref) == (size_t)&payload);
    v.as.ref = swashm_externref(0);
    EXPECT(v.as.ref && !swashm_externpayload(v.as.ref));
    EXPECT(swashm_tableset(t, 0, v) == SWASHM_OK);
    v.as.ref = 5;
    EXPECT(swashm_tableset(t, 0, v) == SWASHM_BADCALL);

    // Tags exist at M2; exceptions from M10 (test_m10)
    swashm_Tag *tag = swashm_newtag(s, vv);
    EXPECT(tag && swashm_newtag(s, vv)!=tag);
    EXPECT(!swashm_newtag(s, ii) && !swashm_newtag(0, vv));
    EXPECT(swashm_newexn(s, tag, 0, 1) == 0);
    EXPECT(swashm_throw(0, 0) == SWASHM_BADCALL);
    EXPECT(swashm_exntag(s, 0) == 0);
    EXPECT(swashm_exnargs(s, 0, 0, 0) == -1);
}


// SWASHM_LOAD_BORROW input changed after loading: the constant
// expressions are the module's own copies, so a funcref global holds
// the function load validated, never a word the new bytes make up
static void test_borrow(void)
{
    static unsigned char input[sizeof(borrowwasm)];
    memcpy(input, borrowwasm, sizeof(input));
    swashm_Arena      scratch = {0, 0};
    swashm_Str        in      = {input, COUNT(input)};
    swashm_LoadConfig lc;
    memset(&lc, 0, sizeof(lc));
    lc.flags = SWASHM_LOAD_BORROW;
    swashm_Load ld = swashm_load(&perm, scratch, in, &lc);
    EXPECT(ld.module && input[29]==0xd2);
    input[29] = 0x41;                       // i32.const -1
    input[30] = 0x7f;
    swashm_Arena  r = region(2<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, 0);
    swashm_Result res = swashm_instantiate(x, ld.module, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    swashm_Val ref;
    swashm_Val out;
    res = swashm_call(x, exportfunc(res.instance, "get"), 0, 0, &ref, 1);
    EXPECT(res.status==SWASHM_OK && ref.type==SWASHM_FUNCREF && ref.as.func);
    res = swashm_call(x, ref.as.func, 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
}

// A start function's host function passing on a status instantiation
// can't report (LINKERR and OOM mean nothing was created): it becomes a
// host trap, the instance failed, both from instantiate and resume, and
// a debug hook hears of it where the host function returned, once, also
// when another host function passes it on, or the first one instantiated
// a module itself; not of such a status that a call ends with in the start
// function or after it, nor once the hook has aborted
static int              startpass;
static swashm_Module   *startmod;
static swashm_Func     *startfn;
static swashm_Func     *startcallee;    // for the start function to call,
static int              startafter;     //   and then return this
static swashm_Extern   *startother;     //   or the import of one to start
static swashm_Extern    startimp;
static int              startverdict;   // the hook's
static int              startfaults;    // the hook's FAULT events, the
static int              startevent;     //   last's status, its frames, the
static swashm_Size      startframes;    //   innermost one's function and its
static swashm_Func     *startinner;     //   text
static swashm_Str       starttext;

static int startpasser(swashm_Call *call)
{
    if (startpass<0 && !call->resumed) {
        return SWASHM_YIELDED;
    } else if (startcallee && call->func==startfn) {
        swashm_Result r = swashm_call(call->exec, startcallee, 0, 0, 0, 0);
        EXPECT(r.status == (startverdict==SWASHM_DEBUG_ABORT ?
                            SWASHM_INTERRUPTED : startpass));
        return startafter;
    } else if (startother) {
        EXPECT(swashm_instantiate(call->exec, startmod, startother,
                                  1).status == SWASHM_OK);
    }
    return startpass<0 ? -startpass : startpass;
}

static int startnest(swashm_Call *call)
{
    return swashm_instantiate(call->exec, startmod, &startimp, 1).status;
}

static int starthook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    swashm_DebugFrame fr;
    if (e->event == SWASHM_EV_FAULT) {
        startfaults++;
        startevent  = e->status;
        startframes = swashm_debugframes(e->exec, &fr, 1);
        startinner  = startframes ? fr.frame.func : 0;
        starttext   = e->message;
        EXPECT(e->trap == (e->status==SWASHM_TRAP ? SWASHM_TRAP_HOST : 0));
    }
    return startverdict;
}

static void test_startstatus(void)
{
    swashm_Arena     mem = heapregion(8<<20);
    swashm_Arena     r  = mem;
    swashm_Store    *s  = swashm_newstore(&r, 0);
    swashm_Exec     *x  = swashm_newexec(s, 0);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Module   *hs = LOAD(hoststartwasm);
    swashm_Func     *hf = swashm_newfunc(s, vv, startpasser, 0);
    swashm_Func     *nf = swashm_newfunc(s, vv, startnest, 0);
    swashm_Func     *cf = swashm_newfunc(s, vv, startpasser, 0);
    swashm_Extern    imp = ext(SWASHM_EXTERN_FUNC, hf);
    swashm_Extern    fine = ext(SWASHM_EXTERN_FUNC,
                                swashm_newfunc(s, vv, nop, 0));
    static int passed[] = {
        SWASHM_OOM, SWASHM_LINKERR, SWASHM_LIMIT, SWASHM_BADCALL,
        SWASHM_MALFORMED, SWASHM_INVALID,
    };
    startmod     = hs;
    startfn      = hf;
    startimp     = imp;
    startcallee  = 0;
    startafter   = SWASHM_OK;
    startverdict = SWASHM_DEBUG_CONTINUE;
    for (int hook = 0; hook < 2; hook++) {
        swashm_debughook(x, hook ? starthook : 0, 0);
        for (int i = 0; i < 4*(int)COUNT(passed); i++) {
            int status  = passed[i/4];
            int resumed = i%4 == 1;
            int nested  = i%4 == 2;
            startother  = i%4 == 3 ? &fine : 0;
            startfaults = 0;
            startpass   = resumed ? -status : status;
            swashm_Result res;
            if (nested) {
                res = swashm_call(x, nf, 0, 0, 0, 0);
            } else {
                res = swashm_instantiate(x, hs, &imp, 1);
            }
            if (resumed) {
                EXPECT(res.status==SWASHM_YIELDED && res.resumable);
                res = swashm_resume(x);
            }
            EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
            EXPECT(res.import==-1 && nested==(!res.instance));
            EXPECT(nested ||
                   swashm_instancestate(res.instance)==SWASHM_FAILED);
            swashm_Frame fr[2];
            EXPECT(swashm_backtrace(x, fr, 2) == 1+nested);
            EXPECT(fr[0].func==hf && (!nested || fr[1].func==nf));
            EXPECT(startfaults == hook);
            if (hook) {
                int oom = status == SWASHM_OOM;
                EXPECT(startevent == (oom ? SWASHM_OOM : SWASHM_TRAP));
                EXPECT(startframes==1+nested && startinner==hf);
                EXPECT(oom ? !starttext.len :
                       starttext.len==res.message.len &&
                       !memcmp(starttext.data, res.message.data,
                               (size_t)starttext.len));
            }
        }
    }
    startother  = 0;
    startfaults = 0;
    startpass   = SWASHM_EXHAUSTED;         // a status it can report
    swashm_Result res = swashm_instantiate(x, hs, &imp, 1);
    EXPECT(res.status==SWASHM_EXHAUSTED && res.instance);
    EXPECT(startfaults==1 && startevent==SWASHM_EXHAUSTED);
    startfaults = 0;
    startcallee = cf;
    for (int i = 1; i < (int)COUNT(passed); i++) {
        startpass = passed[i];
        res = swashm_instantiate(x, hs, &imp, 1);
        EXPECT(res.status==SWASHM_OK && !startfaults);
        res = swashm_call(x, cf, 0, 0, 0, 0);
        EXPECT(res.status==passed[i] && !startfaults);
    }
    startverdict = SWASHM_DEBUG_ABORT;      // at the call's trap, so that
    startpass    = SWASHM_TRAP;             //   the start function's own
    startafter   = SWASHM_BADCALL;          //   failure is none
    res = swashm_instantiate(x, hs, &imp, 1);
    EXPECT(res.status==SWASHM_INTERRUPTED && !res.resumable);
    EXPECT(startfaults == 1);
    free(mem.beg);
}


// Fuel around host calls (§7.4, §7.5): run() refills its fuel register
// on a host call's return, so the first charge after it is where a stop
// must come, exactly, under any slice, with the host having interrupted
// the exec, emptied its fuel or charged for its own work; and never by
// calling the host again. hfuelwasm, from wat2wasm with the 2.0 flags:
//   (module
//     (import "env" "h" (func $h (param i32) (result i32)))
//     (memory 1)
//     (func (export "loop") (param i32) (result i32) (local i32)
//       (loop $l
//         (local.set 1 (call $h (local.get 1)))
//         (br_if $l (local.tee 0 (i32.sub (local.get 0) (i32.const 1)))))
//       (local.get 1))
//     (func (export "fill") (param i32) (result i32)
//       (local.set 0 (call $h (local.get 0)))
//       (memory.fill (i32.const 0) (i32.const 7) (local.get 0))
//       (i32.load8_u (i32.const 0))))
// loop(n) calls h n times, each call followed by the br_if's charge,
// and costs 8n + 1; fill(n) charges (n+1)/32 for the fill right after
// h's return, and costs 9 + (n+1)/32.
static unsigned char hfuelwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x68, 0x00, 0x00, 0x03, 0x03, 0x02, 0x00, 0x00, 0x05, 0x03, 0x01, 0x00,
    0x01, 0x07, 0x0f, 0x02, 0x04, 0x6c, 0x6f, 0x6f, 0x70, 0x00, 0x01, 0x04,
    0x66, 0x69, 0x6c, 0x6c, 0x00, 0x02, 0x0a, 0x31, 0x02, 0x18, 0x01, 0x01,
    0x7f, 0x03, 0x40, 0x20, 0x01, 0x10, 0x00, 0x21, 0x01, 0x20, 0x00, 0x41,
    0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x20, 0x01, 0x0b, 0x16, 0x00,
    0x20, 0x00, 0x10, 0x00, 0x21, 0x00, 0x41, 0x00, 0x41, 0x07, 0x20, 0x00,
    0xfc, 0x0b, 0x00, 0x41, 0x00, 0x2d, 0x00, 0x00, 0x0b,
};

enum { HF_PLAIN, HF_INTERRUPT, HF_EMPTY, HF_RAISE };

static int       hfmode;            // HF_*, at call hfat
static int       hfat;
static int       hfcalls;           // calls that returned OK
static long long hfcharge;          // swashm_charge per call

// h(v) = v + 1, after charging hfcharge
static int hfhost(swashm_Call *call)
{
    if (hfcharge) {
        int status = swashm_charge(call, hfcharge);
        if (status) {
            return status;
        }
    }
    if (++hfcalls == hfat) {
        if (hfmode == HF_INTERRUPT) {
            swashm_interrupt(call->exec);
        } else if (hfmode == HF_EMPTY) {
            swashm_setfuel(call->exec, 0);
        } else if (hfmode == HF_RAISE) {
            swashm_setfuel(call->exec, 2000);
        }
    }
    call->slots[0] = (unsigned)call->slots[0] + 1;
    return SWASHM_OK;
}

// Call f(arg) on grants of max(q, need), resuming each OUTOFFUEL stop,
// and any other resumable stop at once. Returns the fuel used, or -1
// unless it completes with want.
static long long hfrun(swashm_Exec *x, swashm_Func *f, int arg, int want,
                       long long q)
{
    swashm_Val in  = i32v(arg);
    swashm_Val out = i32v(0);
    long long  granted = q;
    swashm_setfuel(x, q);
    swashm_Result r = swashm_call(x, f, &in, 1, &out, 1);
    for (int i = 0; r.resumable && i < 100000; i++) {
        if (r.status == SWASHM_OUTOFFUEL) {
            long long g = r.need>q ? r.need : q;
            granted += g;
            swashm_setfuel(x, swashm_fuel(x) + g);
        }
        r = swashm_resume(x);
    }
    if (r.status!=SWASHM_OK || out.as.i32!=want) {
        fprintf(stderr, "api: hfrun(%d): status %d, %d, want %d\n", arg,
                r.status, out.as.i32, want);
        return -1;
    }
    return granted - swashm_fuel(x);
}

static void test_hostfuel(void)
{
    swashm_Arena     r   = region(1<<20);
    swashm_Store    *s   = swashm_newstore(&r, 0);
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_Extern    imp = ext(SWASHM_EXTERN_FUNC,
                               swashm_newfunc(s, ii, hfhost, 0));
    static long long slices[] = {1, 2, 7, 0};
    for (int i = 0; i < (int)COUNT(slices); i++) {
        swashm_ExecConfig ec;
        memset(&ec, 0, sizeof(ec));
        ec.stack  = 16<<10;
        ec.frames = 64;
        ec.slice  = slices[i];
        swashm_Exec  *x   = swashm_newexec(s, &ec);
        swashm_Result res = swashm_instantiate(x, LOAD(hfuelwasm), &imp, 1);
        EXPECT(res.status == SWASHM_OK);
        if (!res.instance) {
            return;
        }
        swashm_Func *loop = exportfunc(res.instance, "loop");
        swashm_Func *fill = exportfunc(res.instance, "fill");
        swashm_Val   in   = i32v(5);
        swashm_Val   out;

        // Exactly enough, one less, then in grants of 1, 3 and 8
        hfmode = HF_PLAIN;
        hfcharge = 0;
        for (long long q = 40; q <= 41; q++) {
            hfcalls = 0;
            swashm_setfuel(x, q);
            res = swashm_call(x, loop, &in, 1, &out, 1);
            EXPECT(q==41 ? res.status==SWASHM_OK && out.as.i32==5 &&
                           !swashm_fuel(x)
                         : res.status==SWASHM_OUTOFFUEL && res.need==1 &&
                           res.resumable && swashm_fuel(x)==0);
            EXPECT(hfcalls == 5);           // stopped after the last call
            swashm_abandon(x);
        }
        static long long grants[] = {1, 3, 8};
        for (int g = 0; g < (int)COUNT(grants); g++) {
            hfcalls = 0;
            EXPECT(hfrun(x, loop, 5, 5, grants[g]) == 41);
            EXPECT(hfcalls == 5);
            hfcalls = 0;
            EXPECT(hfrun(x, fill, 99, 7, grants[g]) == 9 + 100/32);
            EXPECT(hfcalls == 1);
        }

        // A fill's charge right after the return: enough, then one short
        for (long long q = 11; q <= 12; q++) {
            in = i32v(95);                  // fills 96 bytes: 3 units
            swashm_setfuel(x, q);
            res = swashm_call(x, fill, &in, 1, &out, 1);
            EXPECT(q==12 ? res.status==SWASHM_OK && out.as.i32==7
                         : res.status==SWASHM_OUTOFFUEL && res.need==3 &&
                           swashm_fuel(x)==2);
            if (q == 11) {
                swashm_setfuel(x, 3);
                res = swashm_resume(x);
                EXPECT(res.status==SWASHM_OK && out.as.i32==7);
                EXPECT(swashm_fuel(x) == 0);
            }
        }
        in = i32v(5);

        // The host interrupts, or empties the fuel, at its third call:
        // the stop comes at the next charge, the br_if, without calling
        // it again, and the resume completes on the same total
        for (int mode = HF_INTERRUPT; mode <= HF_EMPTY; mode++) {
            hfmode  = mode;
            hfat    = 3;
            hfcalls = 0;
            swashm_setfuel(x, 1000);
            res = swashm_call(x, loop, &in, 1, &out, 1);
            EXPECT(res.resumable && hfcalls==3);
            if (mode == HF_INTERRUPT) {
                EXPECT(res.status == SWASHM_INTERRUPTED);
                EXPECT(swashm_fuel(x) == 1000 - 24);
            } else {
                EXPECT(res.status==SWASHM_OUTOFFUEL && res.need==8);
                EXPECT(swashm_fuel(x) == 0);
                swashm_setfuel(x, 1000 - 24);
            }
            res = swashm_resume(x);
            EXPECT(res.status==SWASHM_OK && out.as.i32==5 && hfcalls==5);
            EXPECT(swashm_fuel(x) == 1000 - 41);
        }

        // The host raises the fuel at its third call, from a total that
        // couldn't finish: the rest is paid from the new total
        hfmode  = HF_RAISE;
        hfat    = 3;
        hfcalls = 0;
        swashm_setfuel(x, 30);
        res = swashm_call(x, loop, &in, 1, &out, 1);
        EXPECT(res.status==SWASHM_OK && out.as.i32==5 && hfcalls==5);
        EXPECT(swashm_fuel(x) == 2000 - (41 - 24));

        // The host's own charges count, and one it can't pay stops at
        // the call, which reruns it
        hfmode   = HF_PLAIN;
        hfcharge = 2;
        hfcalls  = 0;
        EXPECT(hfrun(x, loop, 5, 5, 1) == 41 + 5*2);
        EXPECT(hfcalls == 5);
        hfcharge = 0;
    }
}


// Backtraces (§7.6): byte offsets from the offset maps, exact in either
// translation (api-plain runs this whole file with the plain one), and
// through host functions and nested calls

static swashm_Func *bttop;

// h(v): 5 traps; 6 yields once; 7 interrupts its own exec and returns
// 4, so that leaf spins; 10 + k (k < 30) calls top(k) on its exec and
// passes a failure on; 40 + k calls top(k), which traps, swallows the
// trap and returns v; 60 calls top(40), which succeeds after the trap
// its h swallowed, then traps, and 61 yields once instead; 62 calls
// top(0), swallows its trap and yields once; anything else returns v
static int bthost(swashm_Call *call)
{
    int v = (int)(unsigned)call->slots[0];
    if (v >= 40) {
        swashm_Val    arg = i32v(v>=60 && v<=61 ? 40 : v>=60 ? 0 : v - 40);
        swashm_Val    res;
        swashm_Result r   = swashm_call(call->exec, bttop, &arg, 1, &res, 1);
        EXPECT(r.status == (arg.as.i32==40 ? SWASHM_OK : SWASHM_TRAP));
        if (v == 60) {
            return swashm_trap(call, S("bt host"));
        } else if (v>=61 && !call->resumed) {
            return SWASHM_YIELDED;
        }
    } else if (v >= 10) {
        swashm_Val    arg = i32v(v - 10);
        swashm_Val    res;
        swashm_Result r   = swashm_call(call->exec, bttop, &arg, 1, &res, 1);
        if (r.status) {
            EXPECT(!r.resumable);
            return r.status;
        }
        v = res.as.i32;
    } else if (v == 5) {
        return swashm_trap(call, S("bt host"));
    } else if (v==6 && !call->resumed) {
        return SWASHM_YIELDED;
    } else if (v == 7) {
        swashm_interrupt(call->exec);
        v = 4;
    }
    call->slots[0] = (unsigned)v;
    return SWASHM_OK;
}

enum { BT_HOST = -1, BT_LEAF = 1, BT_MID, BT_TOP };

typedef struct {
    int         funcidx;            // BT_*
    swashm_Size offset;
} BtWant;

static swashm_Instance *btinst;
static swashm_Func     *bth;

// Do the first n frames of a backtrace match want? Wasm frames name
// their function, instance and name section entry; host frames only
// their function.
static int btframes(swashm_Frame *fr, BtWant *want, int n)
{
    static char const *names[] = {"h", "leaf", "mid", "top"};
    int ok = 1;
    for (int i = 0; i < n; i++) {
        swashm_Frame f = fr[i];
        int          k = want[i].funcidx;
        if (k == BT_HOST) {
            ok &= f.func==bth && !f.instance && f.funcidx==-1;
            ok &= f.offset==-1 && !f.name.len;
        } else {
            ok &= f.func == swashm_export(btinst, S(names[k])).as.func;
            ok &= f.instance==btinst && f.funcidx==k;
            ok &= f.offset==want[i].offset && streq(f.name, names[k]);
        }
        if (!ok) {
            fprintf(stderr, "api: frame %d: func %d offset %ld, want "
                    "%d %ld\n", i, f.funcidx, (long)f.offset, k,
                    (long)want[i].offset);
            return 0;
        }
    }
    return 1;
}

// Is the exec's backtrace exactly want: the full count, all n frames,
// and the same count with the first frame alone at cap 1?
static int btis(swashm_Exec *x, BtWant *want, int n)
{
    swashm_Frame fr[16];
    swashm_Size  got = swashm_backtrace(x, fr, 16);
    if (got != n) {
        fprintf(stderr, "api: %ld frames, want %d\n", (long)got, n);
        return 0;
    }
    swashm_Frame one[2];
    memset(one, 0, sizeof(one));
    return btframes(fr, want, n) && swashm_backtrace(x, one, 1)==n &&
           (!n || btframes(one, want, 1)) && !one[1].func;
}

static void test_backtrace(void)
{
    swashm_Arena  r = region(4<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, 0);
    swashm_Type   i32 = SWASHM_I32;
    bth = swashm_newfunc(s, swashm_newfunctype(s, &i32, 1, &i32, 1),
                         bthost, 0);

    swashm_Arena      scratch = {0, 0};
    swashm_Str        input   = {btwasm, COUNT(btwasm)};
    swashm_LoadConfig lc;
    memset(&lc, 0, sizeof(lc));
    lc.flags = SWASHM_LOAD_NAMES;
    swashm_Load   ld  = swashm_load(&perm, scratch, input, &lc);
    swashm_Extern imp = ext(SWASHM_EXTERN_FUNC, bth);
    EXPECT(ld.module != 0);
    swashm_Result res = swashm_instantiate(x, ld.module, &imp, 1);
    EXPECT(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    btinst = res.instance;
    bttop  = exportfunc(btinst, "top");

    // Each trap at its instruction, under the call and call_indirect
    // that led to it; then the same below a host function's nested call
    static int traps[4] = {
        SWASHM_TRAP_UNREACHABLE, SWASHM_TRAP_DIVZERO,
        SWASHM_TRAP_MEMORY,      SWASHM_TRAP_UNDEFINED,
    };
    static swashm_Size at[4] = {0x56, 0x66, 0x77, 0x87};
    BtWant want[16] = {
        {BT_LEAF, 0},    {BT_MID, 0xbc},  {BT_TOP, 0xc5},
        {BT_HOST, -1},   {BT_LEAF, 0xa2}, {BT_MID, 0xbc}, {BT_TOP, 0xc5},
        {BT_HOST, -1},   {BT_LEAF, 0xa2}, {BT_MID, 0xbc}, {BT_TOP, 0xc5},
    };
    swashm_Val arg;
    swashm_Val out;
    for (int k = 0; k < 4; k++) {
        want[0].offset = at[k];
        for (int depth = 0; depth < 3; depth++) {
            arg = i32v(10*depth + k);
            res = swashm_call(x, bttop, &arg, 1, &out, 1);
            EXPECT(res.status==SWASHM_TRAP && res.trap==traps[k]);
            EXPECT(btis(x, want, 3 + 4*depth));
        }
    }

    // A host trap, two activations deep: each host function, then its
    // caller at the call; and a host function called directly
    arg = i32v(15);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(streq(res.message, "bt host"));
    EXPECT(btis(x, want+3, 8));
    arg = i32v(5);
    res = swashm_call(x, bth, &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_TRAP);
    EXPECT(btis(x, want+3, 1));

    // A success leaves no backtrace, even after a swallowed failure
    arg = i32v(9);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==9);
    EXPECT(btis(x, want, 0));
    arg = i32v(40);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==40);
    EXPECT(btis(x, want, 0));

    // A host function that fails after a nested call that succeeded, or
    // after swallowing a nested trap, is the innermost frame: no stack a
    // swallowed trap left behind, deeper or as deep
    arg = i32v(60);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(btis(x, want+3, 4));
    for (int v = 61; v <= 62; v++) {
        arg = i32v(v);
        res = swashm_call(x, bttop, &arg, 1, &out, 1);
        EXPECT(res.status==SWASHM_YIELDED && res.resumable);
        EXPECT(btis(x, want+3, 4));
        res = swashm_resume(x);
        EXPECT(res.status==SWASHM_OK && out.as.i32==v);
        EXPECT(btis(x, want, 0));
    }

    // A trapping segment leaves an empty backtrace, not the last one
    swashm_Module *segs[2] = {LOAD(elemoob2wasm), LOAD(dataoob2wasm)};
    static int segtraps[2] = {SWASHM_TRAP_TABLE, SWASHM_TRAP_MEMORY};
    for (int i = 0; i < 2; i++) {
        arg = i32v(0);
        res = swashm_call(x, bttop, &arg, 1, &out, 1);
        EXPECT(res.status==SWASHM_TRAP && swashm_backtrace(x, 0, 0)==3);
        res = swashm_instantiate(x, segs[i], 0, 0);
        EXPECT(res.status==SWASHM_TRAP && res.trap==segtraps[i]);
        EXPECT(res.instance && btis(x, want, 0));
    }

    // A stop before the callee's first instruction, its entry unpaid or
    // an interrupt pending, shows the callee, where the resume goes on,
    // at no instruction yet: offset -1
    BtWant entry = {BT_TOP, -1};
    arg = i32v(9);
    swashm_setfuel(x, 1);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable && res.need>1);
    EXPECT(btis(x, &entry, 1));
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==9);
    swashm_interrupt(x);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
    EXPECT(btis(x, &entry, 1));
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==9);

    // Stops: out of fuel at the loop's branch, resumable and again at
    // the same place; nested, the stack the stop came from
    want[0].offset = 0x95;
    arg = i32v(4);
    swashm_setfuel(x, 1000);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(btis(x, want, 3));
    swashm_setfuel(x, 1000);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(btis(x, want, 3));
    swashm_abandon(x);
    arg = i32v(14);
    swashm_setfuel(x, 1000);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(btis(x, want, 7));
    swashm_abandon(x);

    // A yield stops at the host function; the resume completes
    arg = i32v(6);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    EXPECT(btis(x, want+3, 4));
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==6);
    EXPECT(btis(x, want, 0));

    // An interrupt from a host function lands at the next fuel check
    // after it returns, the if, resumable: then the spin runs
    arg = i32v(7);
    res = swashm_call(x, bttop, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
    want[0].offset = 0xa9;
    EXPECT(btis(x, want, 3));
    want[0].offset = 0xad;
    swashm_setfuel(x, 1000);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(btis(x, want, 3));
    swashm_abandon(x);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // Misuse
    swashm_Frame fr[1];
    EXPECT(swashm_backtrace(0, fr, 1) == 0);
    EXPECT(swashm_backtrace(x, fr, -1) == 0);
    EXPECT(swashm_backtrace(x, 0, 1) == 0);
}

// Backtraces after tail calls (§11.1): a tail call's frame is gone, so
// a Wasm callee shows in its tail-caller's place, above the original
// caller at its call, in the callee's instance. A host callee shows
// above its tail-caller, which stays behind at its return_call or
// return_call_indirect as storage. A stop at a tail call, before
// anything moves, shows the tail-caller at that instruction.

static swashm_Func *tailh;
static int          tailyield;

static int tailhost(swashm_Call *call)
{
    if (!tailyield) {
        return swashm_trap(call, S("tail host"));
    } else if (!call->resumed) {
        return SWASHM_YIELDED;
    }
    call->slots[0] = (unsigned)call->slots[0] + 1;
    return SWASHM_OK;
}

typedef struct {
    swashm_Instance *instance;      // null for tailh
    int              funcidx;
    swashm_Size      offset;
} TailWant;

// Is the exec's backtrace exactly want, all n frames?
static int tailbt(swashm_Exec *x, TailWant *want, int n)
{
    swashm_Frame fr[8];
    swashm_Size  got = swashm_backtrace(x, fr, 8);
    if (got != n) {
        fprintf(stderr, "api: tail: %ld frames, want %d\n", (long)got, n);
        return 0;
    }
    for (int i = 0; i < n; i++) {
        swashm_Frame f  = fr[i];
        TailWant     w  = want[i];
        int          ok = f.instance==w.instance && f.funcidx==w.funcidx &&
                          f.offset==w.offset;
        ok &= w.instance ? f.func!=0 : f.func==tailh;
        if (!ok) {
            fprintf(stderr, "api: tail: frame %d: func %d offset %ld, want "
                    "%d %ld\n", i, f.funcidx, (long)f.offset, w.funcidx,
                    (long)w.offset);
            return 0;
        }
    }
    return 1;
}

static void test_tailbt(void)
{
    swashm_Arena  r = region(4<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, 0);
    swashm_Type   i32 = SWASHM_I32;
    tailh = swashm_newfunc(s, swashm_newfunctype(s, &i32, 1, &i32, 1),
                           tailhost, 0);

    swashm_Module *pm  = LOAD(tailpeerwasm);
    swashm_Module *tm  = LOAD(tailwasm);
    swashm_Result  res = swashm_instantiate(x, pm, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *pi = res.instance;
    if (!pi) {
        return;
    }
    swashm_Func  *pf     = exportfunc(pi, "f");
    swashm_Extern imp[2] = {ext(SWASHM_EXTERN_FUNC, tailh),
                            ext(SWASHM_EXTERN_FUNC, pf)};
    res = swashm_instantiate(x, tm, imp, 2);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *ti = res.instance;
    if (!ti) {
        return;
    }

    swashm_Val arg;
    swashm_Val out;

    // Wasm callee: three tail calls replace deep's frame, and outer is
    // next, at its call; called directly, deep is alone
    TailWant deep[2] = {{ti, 2, 0x6d}, {ti, 3, 0x7b}};
    arg = i32v(3);
    res = swashm_call(x, exportfunc(ti, "outer"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(tailbt(x, deep, 2));
    res = swashm_call(x, exportfunc(ti, "deep"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(tailbt(x, deep, 1));

    // Host callee, direct and indirect: the host function, then the
    // tail-caller kept at its return_call, then the original caller
    TailWant th[3]  = {{0, -1, -1}, {ti, 4, 0x82}, {ti, 7, 0x9a}};
    TailWant thi[3] = {{0, -1, -1}, {ti, 5, 0x8b}, {ti, 8, 0xa1}};
    arg = i32v(5);
    res = swashm_call(x, exportfunc(ti, "th"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(tailbt(x, th, 3));
    arg = i32v(0);
    res = swashm_call(x, exportfunc(ti, "thi"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(tailbt(x, thi, 3));

    // The same frames at a yield, and none once the resume completes
    tailyield = 1;
    arg = i32v(5);
    res = swashm_call(x, exportfunc(ti, "th"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    EXPECT(tailbt(x, th, 3));
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==6);
    EXPECT(tailbt(x, th, 0));
    tailyield = 0;

    // Cross-instance Wasm callee, direct and indirect: the peer's frame
    // in the peer's instance, then the original caller in this one
    TailWant tp[2]  = {{pi, 0, 0x20}, {ti, 9, 0xa8}};
    TailWant tpi[2] = {{pi, 0, 0x20}, {ti, 8, 0xa1}};
    arg = i32v(1);
    res = swashm_call(x, exportfunc(ti, "tp"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(tailbt(x, tp, 2));
    res = swashm_call(x, exportfunc(ti, "thi"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(tailbt(x, tpi, 2));

    // Every stop while outer(3) runs, at fuel 0 up: outer alone before
    // its call, then deep at its if or, before each tail call moves
    // anything, at its return_call, with outer at its call beneath;
    // each resume goes on to the trap
    swashm_Func *outer = exportfunc(ti, "outer");
    int          stops = 0;
    int          attail = 0;
    arg = i32v(3);
    for (long long f = 0;; f++) {
        swashm_setfuel(x, f);
        res = swashm_call(x, outer, &arg, 1, &out, 1);
        if (res.status != SWASHM_OUTOFFUEL) {
            break;
        }
        swashm_Frame fr[4];
        swashm_Size  n = swashm_backtrace(x, fr, 4);
        EXPECT(res.resumable && n>=1 && n<=2);
        if (n == 2) {
            stops++;
            attail += fr[0].offset == 0x74;
            EXPECT(fr[0].instance==ti && fr[0].funcidx==2);
            EXPECT(fr[0].offset==0x6b || fr[0].offset==0x74);
            EXPECT(fr[1].instance==ti && fr[1].funcidx==3);
            EXPECT(fr[1].offset == 0x7b);
        } else {
            EXPECT(fr[0].instance==ti && fr[0].funcidx==3);
        }
        swashm_setfuel(x, SWASHM_FUELMAX);
        res = swashm_resume(x);
        EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
        EXPECT(tailbt(x, deep, 2));
    }
    EXPECT(res.status==SWASHM_TRAP && tailbt(x, deep, 2));
    EXPECT(stops>0 && attail>0 && attail<stops);
    swashm_setfuel(x, SWASHM_FUELMAX);
}


// A host function's own failures (§7.6). ownhost makes a nested call of
// fail, which fails, then fails by itself with the same status, which
// alone would mean that failure passed on: it must be the innermost
// frame, with its own message and need, and a debug hook must hear of it
// (FAULT). So must a host call the stack has no room for, a call or
// instantiation refused before it runs, and an exception passed on whose
// rethrow can't be paid. From wasm-tools 1.264 (parse, strip --all):
//   (type $a (array (mut i8)))
//   (import "env" "h" (func $h))
//   (import "env" "r" (func $r (result funcref)))
//   (import "env" "w" (func $w (param i64 i64 i64 i64 i64 i64 i64 i64)))
//   (import "env" "b" (func $b))
//   (tag $e)
//   (func $rec (call $rec))
//   (func (export "fail") (param i32)
//     (block $5 (block $4 (block $3 (block $2 (block $1 (block $0
//       (br_table $0 $1 $2 $3 $4 $5 (local.get 0)))
//       (unreachable))
//       (throw $e))
//       (call $rec))
//       (drop (array.new_default $a (i32.const 16000000))))
//       (loop $l (br $l)))
//     (call $b))
//   (func (export "go") (call $h))
//   (func (export "ref") (drop (call $r)))
//   (func (export "later") (call $h) (drop (call $r)))
//   (func (export "wide") (local i64)
//     (call $h)
//     (call $w (local.get 0) x8))
static unsigned char ownwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x1a, 0x05, 0x5e,
    0x78, 0x01, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, 0x70, 0x60, 0x08, 0x7e,
    0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x00, 0x60, 0x01, 0x7f, 0x00,
    0x02, 0x21, 0x04, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x01, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x72, 0x00, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x77, 0x00, 0x03, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x62, 0x00, 0x01, 0x03,
    0x07, 0x06, 0x01, 0x04, 0x01, 0x01, 0x01, 0x01, 0x0d, 0x03, 0x01, 0x00,
    0x01, 0x07, 0x22, 0x05, 0x04, 0x66, 0x61, 0x69, 0x6c, 0x00, 0x05, 0x02,
    0x67, 0x6f, 0x00, 0x06, 0x03, 0x72, 0x65, 0x66, 0x00, 0x07, 0x05, 0x6c,
    0x61, 0x74, 0x65, 0x72, 0x00, 0x08, 0x04, 0x77, 0x69, 0x64, 0x65, 0x00,
    0x09, 0x0a, 0x66, 0x06, 0x04, 0x00, 0x10, 0x04, 0x0b, 0x33, 0x00, 0x02,
    0x40, 0x02, 0x40, 0x02, 0x40, 0x02, 0x40, 0x02, 0x40, 0x02, 0x40, 0x20,
    0x00, 0x0e, 0x05, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x0b, 0x00, 0x0b,
    0x08, 0x00, 0x0b, 0x10, 0x04, 0x0b, 0x41, 0x80, 0xc8, 0xd0, 0x07, 0xfb,
    0x07, 0x00, 0x1a, 0x0b, 0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b, 0x10, 0x03,
    0x0b, 0x04, 0x00, 0x10, 0x00, 0x0b, 0x05, 0x00, 0x10, 0x01, 0x1a, 0x0b,
    0x07, 0x00, 0x10, 0x00, 0x10, 0x01, 0x1a, 0x0b, 0x18, 0x01, 0x01, 0x7e,
    0x10, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x10, 0x02, 0x0b,
};

// (memory 100)
static unsigned char ownhugewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x05, 0x03, 0x01, 0x00,
    0x64,
};

// (table 10000001 funcref), one element past the default tableelems
static unsigned char ownlongwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x04, 0x07, 0x01, 0x70,
    0x00, 0x81, 0xad, 0xe2, 0x04,
};

// (type (array i8)) x8
static unsigned char ownarrayswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x19, 0x08, 0x5e,
    0x78, 0x00, 0x5e, 0x78, 0x00, 0x5e, 0x78, 0x00, 0x5e, 0x78, 0x00, 0x5e,
    0x78, 0x00, 0x5e, 0x78, 0x00, 0x5e, 0x78, 0x00, 0x5e, 0x78, 0x00,
};

enum {                              // what ownhost does after the nested
    OWN_PASS,                       //   call: pass its status on,
    OWN_PROBE,                      //   also after other failures,
    OWN_RETHROW,                    //   or its exception by swashm_throw
    OWN_UNPAID,                     //   or by status, with no fuel left;
    OWN_SWALLOW,                    // return OK, ref's callee the next
    OWN_REF,                        //   time, or now, with a bad funcref;
    OWN_TRAP,                       // or fail by itself (ownfailure)
    OWN_BADTHROW,
    OWN_THROW,
    OWN_CALL,
    OWN_CALLRAW,
    OWN_INST,
    OWN_LINK,
    OWN_LIMIT,
    OWN_ARRAY,
    OWN_ARRAYLONG,
    OWN_ARRAYFUEL,
    OWN_CHARGE,
    OWN_MISUSE,
    OWN_OUTER                       // or call go, with OWN_UNPAID, instead
};

enum { OWNBIG = 600 };              // more slots than x's stack has

static int                ownact;
static int                ownkind;      // fail's argument
static int                ownstatus;    //   and the status it ends with
static long long          ownhad;       // the fuel ownhost began with
static swashm_Store      *ownstore;
static swashm_Module     *ownmod;
static swashm_Module     *ownhuge;      // more memory than the region
static swashm_Module     *ownlong;      // a table past the store's limit
static swashm_Func       *owngo;
static swashm_Func       *ownfail;
static swashm_Func       *ownbig;       // of OWNBIG parameters
static swashm_Tag        *owntag;
static swashm_Type        owntype;      // $a
static int                ownfaults;    // the hook's FAULT events,
static swashm_Func       *ownfault;     //   the last's innermost frame
static swashm_Val         ownargs[OWNBIG];
static unsigned long long ownslots[OWNBIG];

static int ownhook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event == SWASHM_EV_FAULT) {
        swashm_DebugFrame fr;
        EXPECT(swashm_debugframes(e->exec, &fr, 1) > 0);
        ownfaults++;
        ownfault = fr.frame.func;
    }
    return SWASHM_DEBUG_CONTINUE;
}

static int ownbare(swashm_Call *call)
{
    (void)call;
    return ownstatus;
}

// A hook for memories or the GC cage that has no room
static void *ownrefuse(void *ctx, void *ptr, swashm_Size old,
                       swashm_Size size, swashm_Size max)
{
    (void)ctx;
    (void)ptr;
    (void)old;
    (void)size;
    (void)max;
    return 0;
}

// Fail as act says: from ownhost, or between calls, where call has only
// its exec
static int ownfailure(swashm_Call *call, int act)
{
    swashm_Exec  *x = call->exec;
    swashm_Extern none[4];
    memset(none, 0, sizeof(none));
    switch (act) {
    case OWN_TRAP:
        return swashm_trap(call, S("own"));
    case OWN_BADTHROW:
        return swashm_throw(call, 0);
    case OWN_THROW:
        return swashm_throw(call, swashm_newexn(ownstore, owntag, 0, 0));
    case OWN_CALL:                          // no room for the arguments
        return swashm_call(x, ownbig, ownargs, OWNBIG, 0, 0).status;
    case OWN_CALLRAW:
        return swashm_callraw(x, ownbig, ownslots, OWNBIG).status;
    case OWN_INST:
        return swashm_instantiate(x, ownhuge, 0, 0).status;
    case OWN_LINK:
        return swashm_instantiate(x, ownmod, none, 4).status;
    case OWN_LIMIT:
        return swashm_instantiate(x, ownlong, 0, 0).status;
    case OWN_ARRAY:                         // past gcmax
        return swashm_newarray(call, owntype, 16000000).status;
    case OWN_ARRAYLONG:                     // past any cage
        return swashm_newarray(call, owntype,
                               (swashm_Size)((size_t)-1/2)).status;
    case OWN_ARRAYFUEL:                     // (8 + 160000)/32 = 5000 fuel
        return swashm_newarray(call, owntype, 160000).status;
    case OWN_CHARGE:
        return swashm_charge(call, 5000);
    case OWN_MISUSE:                        // go has no parameters
        return swashm_call(x, owngo, ownargs, 1, 0, 0).status;
    }
    return SWASHM_OK;
}

static int ownhost(swashm_Call *call)
{
    swashm_Exec  *x   = call->exec;
    swashm_Val    arg = i32v(ownkind);
    swashm_Result r;
    ownhad = swashm_fuel(x);
    if (ownact==OWN_SWALLOW && call->nresults) {
        call->slots[0] = 1;                 // no function
        return SWASHM_OK;
    } else if (ownact == OWN_OUTER) {
        ownact = OWN_UNPAID;
        r = swashm_call(x, owngo, 0, 0, 0, 0);
        EXPECT(r.status==SWASHM_OUTOFFUEL && !r.resumable);
        return r.status;
    }
    r = swashm_call(x, ownfail, &arg, 1, 0, 0);
    EXPECT(r.status==ownstatus && !r.resumable);
    switch (ownact) {
    case OWN_UNPAID:
        swashm_setfuel(x, 0);
        return r.status;
    case OWN_PROBE:
        EXPECT(ownfailure(call, OWN_CHARGE) == SWASHM_OUTOFFUEL);
        swashm_setfuel(x, SWASHM_FUELMAX);
        EXPECT(ownfailure(call, OWN_ARRAY) == SWASHM_OOM);
        EXPECT(swashm_trap(call, r.message) == SWASHM_TRAP);
        return r.status;
    case OWN_PASS:
        return r.status;
    case OWN_RETHROW:
        return swashm_throw(call, r.exn);
    case OWN_REF:
        call->slots[0] = 1;
        return SWASHM_OK;
    }
    return ownfailure(call, ownact);
}

static void test_own(void)
{
    static struct {
        int kind, status, act;
        char const *message;
    } cases[] = {
        {0, SWASHM_TRAP,      OWN_TRAP,      "own"},
        {0, SWASHM_TRAP,      OWN_REF,
         "host function returned an invalid reference"},
        {0, SWASHM_TRAP,      OWN_BADTHROW,
         "host function threw an invalid exception"},
        {5, SWASHM_BADCALL,   OWN_BADTHROW,
         "host function threw an invalid exception"},
        {1, SWASHM_EXCEPTION, OWN_THROW,     "uncaught exception"},
        {2, SWASHM_EXHAUSTED, OWN_CALL,      "call stack exhausted"},
        {2, SWASHM_EXHAUSTED, OWN_CALLRAW,   "call stack exhausted"},
        {3, SWASHM_OOM,       OWN_INST,      "out of memory"},
        {3, SWASHM_OOM,       OWN_ARRAY,     "out of memory"},
        {3, SWASHM_OOM,       OWN_ARRAYLONG, "out of memory"},
        {5, SWASHM_LINKERR,   OWN_LINK,      "unknown import"},
        {5, SWASHM_LIMIT,     OWN_LIMIT,
         "table size exceeds the store's limit"},
        {4, SWASHM_OUTOFFUEL, OWN_ARRAYFUEL, "out of fuel"},
        {4, SWASHM_OUTOFFUEL, OWN_CHARGE,    "out of fuel"},
    };
    swashm_Arena  mem = heapregion(1<<20);
    swashm_Arena  r   = mem;
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.gcmax = 256<<10;
    swashm_Store     *s = swashm_newstore(&r, &c);
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 4<<10;
    xc.frames = 16;
    swashm_Exec *x = swashm_newexec(s, &xc);

    swashm_Type tf = SWASHM_FUNCREF;
    swashm_Type ti[OWNBIG];
    for (int i = 0; i < OWNBIG; i++) {
        ti[i]      = SWASHM_I64;
        ownargs[i] = typed(SWASHM_I64);
    }
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_FuncType *vf = swashm_newfunctype(s, 0, 0, &tf, 1);
    swashm_FuncType *w8 = swashm_newfunctype(s, ti, 8, 0, 0);
    swashm_Func     *h  = swashm_newfunc(s, vv, ownhost, 0);
    swashm_Func     *hr = swashm_newfunc(s, vf, ownhost, 0);
    swashm_Func     *w  = swashm_newfunc(s, w8, nop, 0);
    swashm_Func     *b  = swashm_newfunc(s, vv, ownbare, 0);
    ownstore = s;
    ownmod   = LOAD(ownwasm);
    ownhuge  = LOAD(ownhugewasm);
    ownlong  = LOAD(ownlongwasm);
    owntag   = swashm_newtag(s, vv);
    ownbig   = swashm_newfunc(s, swashm_newfunctype(s, ti, OWNBIG, 0, 0),
                              nop, 0);
    swashm_Extern imp[4] = {
        ext(SWASHM_EXTERN_FUNC, h), ext(SWASHM_EXTERN_FUNC, hr),
        ext(SWASHM_EXTERN_FUNC, w), ext(SWASHM_EXTERN_FUNC, b),
    };
    swashm_Result res = swashm_instantiate(x, ownmod, imp, 4);
    EXPECT(res.status==SWASHM_OK && ownhuge && ownlong && owntag && ownbig);
    if (!res.instance) {
        return;
    }
    owntype = swashm_storetype(s, ownmod, 0, 1);
    ownfail = exportfunc(res.instance, "fail");
    owngo   = exportfunc(res.instance, "go");
    swashm_Func *ref   = exportfunc(res.instance, "ref");
    swashm_Func *later = exportfunc(res.instance, "later");
    swashm_Func *wide  = exportfunc(res.instance, "wide");

    // Each failure of fail passed on, its frames first, then swallowed
    // and followed by ownhost's own; without a debug hook, then with one
    swashm_Frame fr[32];
    swashm_Size  n;
    for (int i = 0; i < 4*(int)COUNT(cases); i++) {
        int before = failures;
        int k      = i/4;
        int own    = i%2;
        int hook   = i/2%2;
        ownkind   = cases[k].kind;
        ownstatus = cases[k].status;
        ownact    = own ? cases[k].act : OWN_PASS;
        ownfaults = 0;
        swashm_Func *f    = ownact==OWN_REF ? ref : owngo;
        int          want = ownact==OWN_BADTHROW ? SWASHM_TRAP : ownstatus;
        swashm_debughook(x, hook ? ownhook : 0, 0);
        swashm_setfuel(x, ownkind==4 ? 1000 : SWASHM_FUELMAX);
        res = swashm_call(x, f, 0, 0, 0, 0);
        n   = swashm_backtrace(x, fr, COUNT(fr));
        EXPECT(res.status == want);
        if (own) {
            EXPECT(n==2 && fr[0].func==(f==ref ? hr : h) && fr[1].func==f);
            EXPECT(streq(res.message, cases[k].message));
            EXPECT(want!=SWASHM_TRAP || res.trap==SWASHM_TRAP_HOST);
            EXPECT(want!=SWASHM_OUTOFFUEL ||
                   res.need==5000+ownhad-swashm_fuel(x));   // fail's, too
        } else {
            EXPECT(n>2 && n<=COUNT(fr) && fr[0].func!=h);
            EXPECT(n>2 && fr[n-2].func==h && fr[n-1].func==f);
        }
        if (hook) {
            int faults = ownstatus==SWASHM_TRAP || ownstatus==SWASHM_OOM ||
                         ownstatus==SWASHM_EXHAUSTED;
            faults += own && (want==SWASHM_TRAP || want==SWASHM_OOM ||
                              want==SWASHM_EXHAUSTED);
            EXPECT(ownfaults == faults);
            EXPECT(!faults || ownfault==fr[0].func);
        }
        if (failures != before) {
            fprintf(stderr, "api: case %d, own %d, hook %d\n", k, own, hook);
        }
        swashm_abandon(x);
    }
    swashm_debughook(x, 0, 0);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // A failure passed on after others of ownhost's, with other statuses,
    // keeps its frames, as does an exception passed on by swashm_throw.
    // One whose rethrow fuel can't pay stops at the host function, there
    // and passed on again
    ownkind   = 2;
    ownstatus = SWASHM_EXHAUSTED;
    ownact    = OWN_PROBE;
    swashm_setfuel(x, 1000);
    res = swashm_call(x, owngo, 0, 0, 0, 0);
    n   = swashm_backtrace(x, fr, COUNT(fr));
    EXPECT(res.status==SWASHM_EXHAUSTED && n>3 && n<=COUNT(fr));
    EXPECT(fr[0].func==fr[1].func && fr[n-2].func==h);
    ownkind   = 1;
    ownstatus = SWASHM_EXCEPTION;
    ownact    = OWN_RETHROW;
    res = swashm_call(x, owngo, 0, 0, 0, 0);
    n   = swashm_backtrace(x, fr, COUNT(fr));
    EXPECT(res.status==SWASHM_EXCEPTION && n==3);
    EXPECT(fr[0].func==ownfail && fr[1].func==h && fr[2].func==owngo);
    ownact = OWN_UNPAID;
    res = swashm_call(x, owngo, 0, 0, 0, 0);
    n   = swashm_backtrace(x, fr, COUNT(fr));
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable && res.need>0);
    EXPECT(n==2 && fr[0].func==h && fr[1].func==owngo);
    swashm_setfuel(x, SWASHM_FUELMAX);
    ownact = OWN_TRAP;                      // it isn't called again
    res = swashm_resume(x);
    n   = swashm_backtrace(x, fr, COUNT(fr));
    EXPECT(res.status==SWASHM_EXCEPTION && n==3);
    EXPECT(fr[0].func==ownfail && fr[1].func==h && fr[2].func==owngo);
    ownact = OWN_OUTER;
    res = swashm_call(x, owngo, 0, 0, 0, 0);
    n   = swashm_backtrace(x, fr, COUNT(fr));
    EXPECT(res.status==SWASHM_OUTOFFUEL && n==4);
    EXPECT(fr[0].func==h && fr[1].func==owngo);
    EXPECT(fr[2].func==h && fr[3].func==owngo);
    swashm_abandon(x);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // Misuse changes nothing: its BADCALL, after a nested one, is that
    ownkind   = 5;
    ownstatus = SWASHM_BADCALL;
    ownact    = OWN_MISUSE;
    res = swashm_call(x, owngo, 0, 0, 0, 0);
    n   = swashm_backtrace(x, fr, COUNT(fr));
    EXPECT(res.status==SWASHM_BADCALL && n==4);
    EXPECT(fr[0].func==b && fr[1].func==ownfail);

    // A failure an earlier host call swallowed is no part of a later
    // one's: a bad reference, and arguments whose copy (a GC store's)
    // the stack has no room for, over every small stack
    ownkind   = 0;
    ownstatus = SWASHM_TRAP;
    ownact    = OWN_SWALLOW;
    res = swashm_call(x, later, 0, 0, 0, 0);
    n   = swashm_backtrace(x, fr, COUNT(fr));
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(n==2 && fr[0].func==hr && fr[1].func==later);
    ownkind   = 2;
    ownstatus = SWASHM_EXHAUSTED;
    xc.frames = 8;
    int atentry = 0;
    int atcall  = 0;
    for (int slots = 1; slots <= 64; slots++) {
        xc.stack = 8*slots;
        swashm_Exec *t = swashm_newexec(s, &xc);
        EXPECT(t != 0);
        res = swashm_call(t, wide, 0, 0, 0, 0);
        n   = swashm_backtrace(t, fr, COUNT(fr));
        if (res.status != SWASHM_OK) {
            EXPECT(res.status==SWASHM_EXHAUSTED && n>0);
            EXPECT(n<1 || n>32 || fr[n-1].func==wide);
            EXPECT(n==1 || (n==2 && fr[0].func==w));
            atentry += n == 1;
            atcall  += n == 2;
        }
    }
    EXPECT(res.status==SWASHM_OK && atentry>0 && atcall>0);

    // On an exec between calls: a call or an instantiation that fails
    // before it runs leaves no backtrace, not the last failure's; misuse
    // and a failed swashm_newarray leave that one
    static struct { int kind, status, act, want, n; } idle[] = {
        {0, SWASHM_TRAP,      OWN_CALL,      SWASHM_EXHAUSTED, 0},
        {0, SWASHM_TRAP,      OWN_CALLRAW,   SWASHM_EXHAUSTED, 0},
        {0, SWASHM_TRAP,      OWN_INST,      SWASHM_OOM,       0},
        {0, SWASHM_TRAP,      OWN_LINK,      SWASHM_LINKERR,   0},
        {0, SWASHM_TRAP,      OWN_LIMIT,     SWASHM_LIMIT,     0},
        {0, SWASHM_TRAP,      OWN_MISUSE,    SWASHM_BADCALL,   3},
        {3, SWASHM_OOM,       OWN_ARRAY,     SWASHM_OOM,       3},
        {4, SWASHM_OUTOFFUEL, OWN_ARRAYFUEL, SWASHM_OUTOFFUEL, 3},
    };
    for (int i = 0; i < (int)COUNT(idle); i++) {
        ownkind   = idle[i].kind;
        ownstatus = idle[i].status;
        ownact    = OWN_PASS;
        swashm_setfuel(x, ownkind==4 ? 1000 : SWASHM_FUELMAX);
        res = swashm_call(x, owngo, 0, 0, 0, 0);
        EXPECT(res.status==ownstatus && swashm_backtrace(x, 0, 0)==3);
        swashm_Call call;
        memset(&call, 0, sizeof(call));
        call.exec = x;
        EXPECT(ownfailure(&call, idle[i].act) == idle[i].want);
        EXPECT(swashm_backtrace(x, 0, 0) == idle[i].n);
        swashm_abandon(x);
    }
    free(mem.beg);

    // The same with no region left to plan the instance in, and with a
    // hook that refuses the memory or the cage
    swashm_Module *arrays = LOAD(ownarrayswasm);
    ownstatus = SWASHM_BADCALL;
    for (int i = 0; i < 3; i++) {
        mem = heapregion(64<<10);
        r   = mem;
        memset(&c, 0, sizeof(c));
        c.alloc   = i==1 ? ownrefuse : 0;
        c.gcalloc = i==2 ? ownrefuse : 0;
        s  = swashm_newstore(&r, &c);
        x  = swashm_newexec(s, &xc);
        vv = swashm_newfunctype(s, 0, 0, 0, 0);
        b  = swashm_newfunc(s, vv, ownbare, 0);
        while (!i && (swashm_newfunc(s, vv, nop, 0) || swashm_newtag(s, vv))) {
            // fill it
        }
        res = swashm_call(x, b, 0, 0, 0, 0);
        EXPECT(res.status==SWASHM_BADCALL && swashm_backtrace(x, 0, 0)==1);
        res = swashm_instantiate(x, i==1 ? ownhuge : arrays, 0, 0);
        EXPECT(res.status==SWASHM_OOM && !res.instance);
        EXPECT(swashm_backtrace(x, 0, 0) == 0);
        free(mem.beg);
    }
}

// What a failure leaves in its exec (§7.6). lefthost does what
// leftscript's next characters say, and a nested call of go has it go on
// with the characters after, so that each case is a line. The outermost
// call is go's too, but with a ! before the script trap's, and with an &
// twice's. From wasm-tools 1.264 (parse, strip --all):
//   (import "env" "h" (func $h))
//   (func (export "go") (call $h))
//   (func (export "trap") (call $h) (unreachable))
//   (func (export "twice") (call $h) (call $h))
static unsigned char leftwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00,
    0x00, 0x03, 0x04, 0x03, 0x00, 0x00, 0x00, 0x07, 0x15, 0x03, 0x02, 0x67,
    0x6f, 0x00, 0x01, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x02, 0x05, 0x74,
    0x77, 0x69, 0x63, 0x65, 0x00, 0x03, 0x0a, 0x13, 0x03, 0x04, 0x00, 0x10,
    0x00, 0x0b, 0x05, 0x00, 0x10, 0x00, 0x00, 0x0b, 0x06, 0x00, 0x10, 0x00,
    0x10, 0x00, 0x0b,
};

// (func $f (unreachable)) (start $f)
static unsigned char leftstartwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x08, 0x01, 0x00, 0x0a, 0x05, 0x01,
    0x03, 0x00, 0x00, 0x0b,
};

// (type $a (array i8))
// (global (ref $a) (array.new_default $a (i32.const 16000000)))
static unsigned char leftinitwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x5e,
    0x78, 0x00, 0x06, 0x0d, 0x01, 0x64, 0x00, 0x00, 0x41, 0x80, 0xc8, 0xd0,
    0x07, 0xfb, 0x07, 0x00, 0x0b,
};

static char const        *leftscript;
static swashm_Func       *leftgo;
static swashm_Extern      leftimp;              // lefthost
static swashm_Module     *leftmods[9];
static swashm_Store      *leftstore;
static swashm_Tag        *lefttag;
static unsigned long long leftexn;              // the last nested call's
static int                leftfaulttrap;        // the last FAULT event's
static char               leftfaulttext[256];   //   trap and message

static int lefthost(swashm_Call *call)
{
    swashm_Exec  *x = call->exec;
    swashm_Extern none;
    swashm_Result r;
    memset(&none, 0, sizeof(none));
    memset(&r, 0, sizeof(r));
    for (;;) {
        int c = *leftscript++;
        switch (c) {
        case '(':                           // a nested call
            r = swashm_call(x, leftgo, 0, 0, 0, 0);
            leftexn = r.exn;
            break;
        case 'M':                           //   misused
            r = swashm_call(x, leftgo, 0, 1, 0, 0);
            break;
        case 'p':                           // probe swashm_trap
            swashm_trap(call, S("probe"));
            break;
        case 'L':                           // a nested instantiation, its
            r = swashm_instantiate(x, leftmods[6], &none, 1);   // import
            break;                                              // missing
        case 'K':                           //   or one of another kind
            none = ext(SWASHM_EXTERN_TAG, lefttag);
            r = swashm_instantiate(x, leftmods[6], &none, 1);
            memset(&none, 0, sizeof(none));
            break;
        case 'S':                           //   or whose start function is
            r = swashm_instantiate(x, leftmods[8], &leftimp, 1);    // this
            break;
        default:                            //   or with none, misuse for 6
            r = swashm_instantiate(x, leftmods[c-'0'], 0, 0);
            break;
        case ')':                           // pass on how it ended
            return r.status;
        case '.':
            return SWASHM_OK;
        case 'T':                           // fail through the API
            return swashm_trap(call, S("own"));
        case 'E':
            return swashm_throw(call, 0);
        case 'e':                           //   with a status of its own
            return swashm_throw(call, 0) ? SWASHM_TRAP : SWASHM_OK;
        case 'X':
            return swashm_throw(call, swashm_newexn(leftstore, lefttag, 0, 0));
        case 'F':
            return swashm_charge(call, 5000);
        case 't':                           // fail with a bare status
            return SWASHM_TRAP;
        case 'x':
            return SWASHM_EXCEPTION;
        case 'f':
            return SWASHM_OUTOFFUEL;
        case 'b':
            return SWASHM_BADCALL;
        case 'l':
            return SWASHM_LINKERR;
        case 'i':
            return SWASHM_LIMIT;
        }
    }
}

static int lefthook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event==SWASHM_EV_FAULT && e->status==SWASHM_TRAP) {
        leftfaulttrap = e->trap;
        memset(leftfaulttext, 0, sizeof(leftfaulttext));
        if (e->message.len) {
            memcpy(leftfaulttext, e->message.data, (size_t)e->message.len);
        }
    }
    return SWASHM_DEBUG_CONTINUE;
}

static void test_left(void)
{
    static struct {
        char const *script;
        int         status, trap, need, frames;
        char const *message;
    } cases[] = {
        // A nested instantiation's trap, passed on: a segment's, an
        // initializer's, a start function's, alone and after an older
        // trap, as a nested call's
        {"0)",    SWASHM_TRAP, SWASHM_TRAP_TABLE, 0, 2,
         "out of bounds table access"},
        {"1)",    SWASHM_TRAP, SWASHM_TRAP_MEMORY, 0, 2,
         "out of bounds memory access"},
        {"2)",    SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "out of memory in an initializer"},
        {"3)",    SWASHM_TRAP, SWASHM_TRAP_UNREACHABLE, 0, 3,
         "unreachable"},
        {"(T0)",  SWASHM_TRAP, SWASHM_TRAP_TABLE, 0, 2,
         "out of bounds table access"},
        {"(T1)",  SWASHM_TRAP, SWASHM_TRAP_MEMORY, 0, 2,
         "out of bounds memory access"},
        {"(T2)",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "out of memory in an initializer"},
        {"(T3)",  SWASHM_TRAP, SWASHM_TRAP_UNREACHABLE, 0, 3,
         "unreachable"},
        {"(T)",   SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 4, "own"},
        // (a charge of 5000, and 1 for the nested go's call of h again)
        {"(F)",   SWASHM_OUTOFFUEL, 0, 5001, 4, "out of fuel"},
        {"(E)",   SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 4,
         "host function threw an invalid exception"},
        {"(X)",   SWASHM_EXCEPTION, 0, 0, 4, "uncaught exception"},
        {"(TMt",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 4, "own"},
        {"(T6t",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 4, "own"},

        // A bare status that the last nested call or instantiation didn't
        // end with is the host function's own, whatever failed in there
        // or before
        {"((T.t", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"(3.t",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"((TFt", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"(T4t",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"(T5t",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"(TLt",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"((F.f", SWASHM_OUTOFFUEL, 0, 0, 2, "out of fuel"},
        {"((FTf", SWASHM_OUTOFFUEL, 0, 0, 2, "out of fuel"},
        {"(F4f",  SWASHM_OUTOFFUEL, 0, 0, 2, "out of fuel"},
        {"((E.b", SWASHM_BADCALL, 0, 0, 2, "bad call"},
        {"(Eb",   SWASHM_BADCALL, 0, 0, 2, "bad call"},
        {"((XTx", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function returned an invalid status"},
        {"((XFx", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function returned an invalid status"},
        {"(X4x",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function returned an invalid status"},
        {"(X5x",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function returned an invalid status"},
        {"x",     SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function returned an invalid status"},

        // A nested instantiation's LINKERR or LIMIT, passed on, keeps its
        // message, whatever else the host function tries, but gives it to
        // no status that isn't it
        {"L)",    SWASHM_LINKERR, 0, 0, 2, "unknown import"},
        {"K)",    SWASHM_LINKERR, 0, 0, 2, "incompatible import type"},
        {"7)",    SWASHM_LIMIT, 0, 0, 2,
         "table size exceeds the store's limit"},
        {"(L))",  SWASHM_LINKERR, 0, 0, 4, "unknown import"},
        {"((K)))", SWASHM_LINKERR, 0, 0, 6, "incompatible import type"},
        {"(7))",  SWASHM_LIMIT, 0, 0, 4,
         "table size exceeds the store's limit"},
        {"Lpl",   SWASHM_LINKERR, 0, 0, 2, "unknown import"},
        {"LMl",   SWASHM_LINKERR, 0, 0, 2, "unknown import"},
        {"7K)",   SWASHM_LINKERR, 0, 0, 2, "incompatible import type"},
        {"l",     SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"i",     SWASHM_LIMIT, 0, 0, 2, "implementation limit"},
        {"Li",    SWASHM_LIMIT, 0, 0, 2, "implementation limit"},
        {"7l",    SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"L4l",   SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"L5l",   SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"L0l",   SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"L(.l",  SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"(L.l",  SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"(L)i",  SWASHM_LIMIT, 0, 0, 2, "implementation limit"},
        {"(Ltl",  SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"Lt",    SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"(X(x)", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 4,
         "host function returned an invalid status"},
        {"E",     SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function threw an invalid exception"},
        {"e",     SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function threw an invalid exception"},

        // What a host function swallowed is no part of what the Wasm
        // function's next host call returns
        {"&(T.t", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function trapped"},
        {"&(F.f", SWASHM_OUTOFFUEL, 0, 0, 2, "out of fuel"},
        {"&(X.x", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 2,
         "host function returned an invalid status"},
        {"&L.l",  SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"&7.i",  SWASHM_LIMIT, 0, 0, 2, "implementation limit"},

        // A status that instantiation can't report of a start function
        // becomes a trap, and is that status no more
        {"SL)l",  SWASHM_LINKERR, 0, 0, 2, "link error"},
        {"S7)i",  SWASHM_LIMIT, 0, 0, 2, "implementation limit"},
        {"SL))",  SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 3,
         "host function passed on a status in a start function"},
        {"SS.b)", SWASHM_TRAP, SWASHM_TRAP_HOST, 0, 3,
         "host function passed on a status in a start function"},

        // A swallowed host trap, then one of Wasm's own
        {"!(T.",  SWASHM_TRAP, SWASHM_TRAP_UNREACHABLE, 0, 1,
         "unreachable"},
    };
    swashm_Arena  mem = heapregion(2<<20);
    swashm_Arena  r   = mem;
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.gcmax = 256<<10;
    swashm_Store     *s = swashm_newstore(&r, &c);
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 4<<10;
    xc.frames = 16;
    swashm_Exec     *x  = swashm_newexec(s, &xc);
    swashm_Exec     *y  = swashm_newexec(s, &xc);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    leftimp     = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, lefthost, 0));
    leftmods[6] = LOAD(leftwasm);
    swashm_Result res = swashm_instantiate(x, leftmods[6], &leftimp, 1);
    EXPECT(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    static unsigned char emptywasm[8] = {0, 'a', 's', 'm', 1, 0, 0, 0};
    leftmods[0] = LOAD(elemoob2wasm);
    leftmods[1] = LOAD(dataoob2wasm);
    leftmods[2] = LOAD(leftinitwasm);
    leftmods[3] = LOAD(leftstartwasm);
    leftmods[4] = LOAD(emptywasm);
    leftmods[5] = LOAD(ownhugewasm);        // OOM
    leftmods[7] = LOAD(ownlongwasm);        // LIMIT
    leftmods[8] = LOAD(hoststartwasm);
    leftstore   = s;
    lefttag     = swashm_newtag(s, vv);
    leftgo      = exportfunc(res.instance, "go");
    swashm_Func *trap  = exportfunc(res.instance, "trap");
    swashm_Func *twice = exportfunc(res.instance, "twice");

    for (int i = 0; i < 2*(int)COUNT(cases); i++) {
        int         before = failures;
        int         k      = i/2;
        int         hook   = i%2;
        char const *end    = cases[k].script + strlen(cases[k].script);
        swashm_debughook(x, hook ? lefthook : 0, 0);
        swashm_setfuel(x, 1000);
        leftscript       = cases[k].script;
        leftfaulttrap    = 0;
        leftfaulttext[0] = 0;
        swashm_Func *f = *leftscript=='!' ? trap  :
                         *leftscript=='&' ? twice : leftgo;
        leftscript += f != leftgo;
        res = swashm_call(x, f, 0, 0, 0, 0);
        EXPECT(leftscript == end);
        EXPECT(res.status==cases[k].status && res.trap==cases[k].trap);
        EXPECT(res.need == cases[k].need);
        EXPECT(streq(res.message, cases[k].message));
        EXPECT(swashm_backtrace(x, 0, 0) == cases[k].frames);
        if (hook && res.status==SWASHM_TRAP) {
            int text = res.trap==SWASHM_TRAP_HOST &&
                       strcmp(cases[k].message, "host function trapped");
            EXPECT(leftfaulttrap == cases[k].trap);
            EXPECT(!strcmp(leftfaulttext, text ? cases[k].message : ""));
        }
        if (failures != before) {
            fprintf(stderr, "api: script %s, hook %d\n", cases[k].script,
                    hook);
        }
        swashm_abandon(x);
    }
    swashm_debughook(x, 0, 0);

    // Between calls too, an instantiation that succeeds leaves no
    // backtrace, also when it has nothing to run
    leftscript = "(T)";
    res = swashm_call(x, leftgo, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_TRAP && swashm_backtrace(x, 0, 0)==4);
    res = swashm_instantiate(x, leftmods[4], 0, 0);
    EXPECT(res.status==SWASHM_OK && swashm_backtrace(x, 0, 0)==0);

    // An exception that no bare status throws any more is still good
    // until its exec runs again, however much another exec collects
    leftscript = "(X4T";
    res = swashm_call(x, leftgo, 0, 0, 0, 0);
    EXPECT(res.status == SWASHM_TRAP);
    unsigned long long exn = leftexn;
    for (int again = 0; again < 2; again++) {
        for (int i = 0; i < 5000; i++) {
            leftscript = "X";
            res = swashm_call(y, leftgo, 0, 0, 0, 0);
            EXPECT(res.status == SWASHM_EXCEPTION);
        }
        EXPECT(swashm_exntag(s, exn) == (again ? 0 : lefttag));
        leftscript = ".";
        res = swashm_call(x, leftgo, 0, 0, 0, 0);
        EXPECT(res.status == SWASHM_OK);
    }
    free(mem.beg);
}

// swashm_Result.exn is good until its exec runs again, or a host function
// on it returns OK, or throws and Wasm catches it, though swashm_throw
// puts another exception in its place (§11.7). keephost calls itself
// through Wasm, KEEPS deep, and once a nested call has ended throws two
// exceptions of its own, then ends as its character of keepends says: x
// with the second one, t with a trap, o with OK. The outermost may also
// yield (y) or throw to "catch" (c), and is then called again. With a w
// at the end the deepest calls "throw", whose exception is Wasm's own.
// Between any two steps another exec has the heap collected, and what
// must be good is, and nothing else, nor what the call before left. From
// wasm-tools 1.264 (parse, strip --all):
//   (import "env" "h" (func $h))
//   (import "env" "t" (tag $t (param i32)))
//   (func (export "go") (call $h))
//   (func (export "throw") (throw $t (i32.const 7)))
//   (func (export "catch")
//     (block $c (try_table (catch_all $c) (call $h)))
//     (call $h))
static unsigned char keepwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x02, 0x12, 0x02, 0x03, 0x65, 0x6e,
    0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x04,
    0x00, 0x01, 0x03, 0x04, 0x03, 0x00, 0x00, 0x00, 0x07, 0x16, 0x03, 0x02,
    0x67, 0x6f, 0x00, 0x01, 0x05, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x02,
    0x05, 0x63, 0x61, 0x74, 0x63, 0x68, 0x00, 0x03, 0x0a, 0x1d, 0x03, 0x04,
    0x00, 0x10, 0x00, 0x0b, 0x06, 0x00, 0x41, 0x07, 0x08, 0x00, 0x0b, 0x0f,
    0x00, 0x02, 0x40, 0x1f, 0x40, 0x01, 0x02, 0x00, 0x10, 0x00, 0x0b, 0x0b,
    0x10, 0x00, 0x0b,
};
enum { KEEPS = 6 };                     // "throw" throws KEEPS + 1

static char const        *keepends;     // the outermost call's first
static int                keepdepth;
static unsigned long long keepexn[KEEPS+1];     // the results, k calls
static int                keeplive[KEEPS+1];    //   deep, of value k + 1
static unsigned long long keepold[KEEPS+1];     // the outermost call's
static swashm_Store      *keepstore;            //   before
static swashm_Tag        *keeptag;
static swashm_Func       *keepgo;
static swashm_Func       *keepthrow;
static swashm_Exec       *keepother;

static unsigned long long keepnew(int arg)
{
    swashm_Val v = i32v(arg);
    return swashm_newexn(keepstore, keeptag, &v, 1);
}

static void keepcheck(void)
{
    int bad = 0;
    for (int i = 0; i < 3000; i++) {        // each uncaught, so dropped:
        bad += swashm_call(keepother, keepgo, 0, 0, 0, 0).status !=
               SWASHM_EXCEPTION;            //   72 KB, past the threshold
    }
    EXPECT(!bad);
    for (int k = 0; k <= KEEPS; k++) {
        swashm_Val v    = i32v(0);
        int        live = swashm_exntag(keepstore, keepexn[k]) == keeptag;
        EXPECT(live == keeplive[k]);
        EXPECT(!live || (swashm_exnargs(keepstore, keepexn[k], &v, 1)==1 &&
                         v.as.i32==k+1));
        EXPECT(!swashm_exntag(keepstore, keepold[k]));
    }
}

static int keephost(swashm_Call *call)
{
    if (call->exec == keepother) {
        return swashm_throw(call, keepnew(-1));
    }
    int k = ++keepdepth;
    if (k > KEEPS) {                        // again: x ran since
        memset(keeplive, 0, sizeof(keeplive));
        keepcheck();
        return SWASHM_OK;
    }
    if (k<KEEPS || keepends[KEEPS]) {
        swashm_Func  *f = k<KEEPS ? keepgo : keepthrow;
        swashm_Result r = swashm_call(call->exec, f, 0, 0, 0, 0);
        keepexn[k]  = r.exn;
        keeplive[k] = r.status == SWASHM_EXCEPTION;
        keepcheck();
    }
    EXPECT(swashm_throw(call, keepnew(-1)) == SWASHM_EXCEPTION);
    keepcheck();
    int status = swashm_throw(call, keepnew(k));
    keepcheck();
    switch (keepends[k-1]) {
    case 't':
        return swashm_trap(call, S("keep"));
    case 'y':
        return SWASHM_YIELDED;
    case 'o':
        memset(keeplive, 0, sizeof(keeplive));
        return SWASHM_OK;
    }
    return status;
}

static void test_keep(void)
{
    static char const *const ends[] = {
        "xxxxxx",  "xxxxxt",  "xxtxxx",  "txxxxx",  "xtxtxt",  "xxxoxx",
        "oxxxxx",  "yxxxxx",  "cxxxxx",
        "xxxxxxw", "xxxxxtw", "txxxxxw", "xxxoxxw", "yxxxxxw", "cxxxxxw",
    };
    swashm_Arena  mem = heapregion(2<<20);
    swashm_Arena  r   = mem;
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.reentry = KEEPS + 1;                  // keepother's call the last
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 4<<10;
    xc.frames = 32;
    swashm_Store    *s  = swashm_newstore(&r, &c);
    swashm_Exec     *x  = swashm_newexec(s, &xc);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Type      ti = SWASHM_I32;
    keepstore = s;
    keepother = swashm_newexec(s, &xc);
    keeptag   = swashm_newtag(s, swashm_newfunctype(s, &ti, 1, 0, 0));
    swashm_Extern imp[2] = {
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, keephost, 0)),
        ext(SWASHM_EXTERN_TAG, keeptag),
    };
    swashm_Result res = swashm_instantiate(x, LOAD(keepwasm), imp, 2);
    EXPECT(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    keepgo    = exportfunc(res.instance, "go");
    keepthrow = exportfunc(res.instance, "throw");
    swashm_Func *caught = exportfunc(res.instance, "catch");
    swashm_Func *quiet  = swashm_newfunc(s, vv, nop, 0);
    memset(keepexn, 0, sizeof(keepexn));
    for (int i = 0; i < 2*(int)COUNT(ends); i++) {
        int  before = failures;
        char first  = ends[i/2][0];
        keepends  = ends[i/2];
        keepdepth = 0;
        memcpy(keepold, keepexn, sizeof(keepold));
        memset(keepexn, 0, sizeof(keepexn));
        memset(keeplive, 0, sizeof(keeplive));
        res = swashm_call(x, first=='c' ? caught : keepgo, 0, 0, 0, 0);
        EXPECT(res.status == (first=='x' ? SWASHM_EXCEPTION :
                              first=='t' ? SWASHM_TRAP      :
                              first=='y' ? SWASHM_YIELDED   : SWASHM_OK));
        EXPECT(keepdepth == KEEPS + (first=='c'));
        keepexn[0]  = res.exn;
        keeplive[0] = res.status == SWASHM_EXCEPTION;
        keepcheck();
        if (first == 'y') {
            res = swashm_resume(x);
            EXPECT(res.status==SWASHM_OK && keepdepth==KEEPS+1);
        }
        if (i%2) {                          // else a call like it is next
            res = swashm_call(x, quiet, 0, 0, 0, 0);
            EXPECT(res.status == SWASHM_OK);
            memset(keeplive, 0, sizeof(keeplive));
            keepcheck();
        }
        if (failures != before) {
            fprintf(stderr, "api: keep: %s, %d\n", ends[i/2], i%2);
        }
    }
    free(mem.beg);
}

// Functions at the frame limit, 65,535 slots (§6.3), whose translation
// takes slots that no push has checked: past them the load fails with
// LIMIT at the instruction, for debugging or not, and one local fewer
// still runs. The scratch slot of a br_on_cast that moves values, above
// the operands:
//   (func (export "f") (param i32) (result i32)
//     (local v128 x32765) (local i32)
//     (block $l (result i32 (ref i31))
//       (i32.const 35)
//       (i32.const 7)
//       (ref.i31 (local.get 0))
//       (br_on_cast $l anyref (ref i31))
//       (unreachable))
//     (i31.get_s)
//     (i32.add))
static unsigned char limitcastwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x02, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x02, 0x7f, 0x64, 0x6c, 0x03, 0x02,
    0x01, 0x00, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x00, 0x0a, 0x1f, 0x01,
    0x1d, 0x02, 0xfd, 0xff, 0x01, 0x7b, 0x01, 0x7f, 0x02, 0x01, 0x41, 0x23,
    0x41, 0x07, 0x20, 0x00, 0xfb, 0x1c, 0xfb, 0x18, 0x01, 0x00, 0x6e, 0x6c,
    0x00, 0x0b, 0xfb, 0x1d, 0x6a, 0x0b,
};

// A cast of a single value, a local's. The optimized translation moves it
// out of the local, through the scratch slot; a debug module has it in
// its home slot, already the label's, and takes none. But the flag must
// change no verdict:
//   (func (export "f") (param i32) (result i32)
//     (local v128 x32765) (local $r anyref) (local i32)
//     (local.set $r (ref.i31 (local.get 0)))
//     (block $l (result (ref i31))
//       (local.get $r)
//       (br_on_cast $l anyref (ref i31))
//       (unreachable))
//     (i31.get_s))
static unsigned char limitaliaswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01,
    0x66, 0x00, 0x00, 0x0a, 0x25, 0x01, 0x23, 0x03, 0xfd, 0xff, 0x01, 0x7b,
    0x01, 0x6e, 0x01, 0x7f, 0x20, 0x00, 0xfb, 0x1c, 0x21, 0xfe, 0xff, 0x01,
    0x02, 0x64, 0x6c, 0x20, 0xfe, 0xff, 0x01, 0xfb, 0x18, 0x01, 0x00, 0x6e,
    0x6c, 0x00, 0x0b, 0xfb, 0x1d, 0x0b,
};

// The same with (block $l (result anyref)), (br_on_cast_fail $l anyref
// (ref i31)), (return (i31.get_s)) in it and (unreachable) after
static unsigned char limitaliasfailwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01,
    0x66, 0x00, 0x00, 0x0a, 0x25, 0x01, 0x23, 0x03, 0xfd, 0xff, 0x01, 0x7b,
    0x01, 0x6e, 0x01, 0x7f, 0x20, 0x00, 0xfb, 0x1c, 0x21, 0xfe, 0xff, 0x01,
    0x02, 0x6e, 0x20, 0xfe, 0xff, 0x01, 0xfb, 0x19, 0x01, 0x00, 0x6e, 0x6c,
    0xfb, 0x1d, 0x0f, 0x0b, 0x00, 0x0b,
};

// A catch's values at the function's label:
//   (tag $e (param i32 i32))
//   (func $throw (param i32)
//     (throw $e (local.get 0) (i32.const 7)))
//   (func (export "f") (param i32) (result i32 i32)
//     (local v128 x32766) (local i32)
//     (try_table (catch $e 0)
//       (call $throw (local.get 0)))
//     (unreachable))
static unsigned char limitcatchwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x10, 0x03, 0x60,
    0x02, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x02,
    0x7f, 0x7f, 0x03, 0x03, 0x02, 0x01, 0x02, 0x0d, 0x03, 0x01, 0x00, 0x00,
    0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x01, 0x0a, 0x1f, 0x02, 0x08, 0x00,
    0x20, 0x00, 0x41, 0x07, 0x08, 0x00, 0x0b, 0x14, 0x02, 0xfe, 0xff, 0x01,
    0x7b, 0x01, 0x7f, 0x1f, 0x40, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x10,
    0x00, 0x0b, 0x00, 0x0b,
};

// The same with (result i32 i32 exnref), (local v128 x32765) and
// (catch_ref $e 0)
static unsigned char limitcatchrefwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x11, 0x03, 0x60,
    0x02, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x03,
    0x7f, 0x7f, 0x69, 0x03, 0x03, 0x02, 0x01, 0x02, 0x0d, 0x03, 0x01, 0x00,
    0x00, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x01, 0x0a, 0x1f, 0x02, 0x08,
    0x00, 0x20, 0x00, 0x41, 0x07, 0x08, 0x00, 0x0b, 0x14, 0x02, 0xfd, 0xff,
    0x01, 0x7b, 0x01, 0x7f, 0x1f, 0x40, 0x01, 0x01, 0x00, 0x00, 0x20, 0x00,
    0x10, 0x00, 0x0b, 0x00, 0x0b,
};

static void test_framelimit(void)
{
    static struct {
        unsigned char *wasm;
        int            len;
        int            nlocals;     // offset of the i32 locals' count,
        int            most;        //   and the most that fit
        int            offset;      // of the instruction, one past that,
        int            func;        //   and its function
        int            nresults;
        int            want;        // the first result
    } cases[] = {
        {limitcastwasm,      COUNT(limitcastwasm),      42, 0, 54, 0, 1, 12},
        {limitaliaswasm,     COUNT(limitaliaswasm),     38, 1, 55, 0, 1, 5},
        {limitaliasfailwasm, COUNT(limitaliasfailwasm), 38, 1, 54, 0, 1, 5},
        {limitcatchwasm,     COUNT(limitcatchwasm),     61, 0, 63, 1, 2, 5},
        {limitcatchrefwasm,  COUNT(limitcatchrefwasm),  62, 1, 64, 1, 3, 5},
    };
    swashm_Arena      code  = heapregion(2<<20);
    swashm_Arena      store = heapregion(1<<20);
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 600<<10;
    xc.frames = 16;
    for (int i = 0; i < 2*(int)COUNT(cases); i++) {
        int               k       = i/2;
        swashm_LoadConfig lc      = {0, i%2 ? SWASHM_LOAD_DEBUG : 0};
        swashm_Str        wasm    = {cases[k].wasm, cases[k].len};
        swashm_Arena      scratch = {0, 0};
        swashm_Arena      p       = code;

        cases[k].wasm[cases[k].nlocals] = (unsigned char)(cases[k].most + 1);
        swashm_Load ld = swashm_load(&p, scratch, wasm, &lc);
        EXPECT(!ld.module && ld.status==SWASHM_LIMIT);
        EXPECT(streq(ld.message, "function frame too large"));
        EXPECT(ld.offset==cases[k].offset && ld.func==cases[k].func);

        cases[k].wasm[cases[k].nlocals] = (unsigned char)cases[k].most;
        ld = swashm_load(&p, scratch, wasm, &lc);
        EXPECT(ld.module != 0);
        swashm_Arena  r   = store;
        swashm_Store *s   = swashm_newstore(&r, 0);
        swashm_Exec  *x   = swashm_newexec(s, &xc);
        swashm_Result res = swashm_instantiate(x, ld.module, 0, 0);
        EXPECT(res.status == SWASHM_OK);
        if (!res.instance) {
            return;
        }
        swashm_Val arg = i32v(5);
        swashm_Val out[3];
        res = swashm_call(x, exportfunc(res.instance, "f"), &arg, 1, out,
                          cases[k].nresults);
        EXPECT(res.status==SWASHM_OK && out[0].as.i32==cases[k].want);
        EXPECT(cases[k].nresults<2 || out[1].as.i32==7);
    }
    free(code.beg);
    free(store.beg);
}


// Every feature but f, and but those that would bring it (§5.6)
static unsigned without(unsigned f)
{
    if (f & SWASHM_F_POSTMVP) {
        f |= SWASHM_F_FUNCREFS;
    }
    if (f & SWASHM_F_FUNCREFS) {
        f |= SWASHM_F_EXCEPTIONS | SWASHM_F_GC;
    }
    if (f & SWASHM_F_SIMD) {
        f |= SWASHM_F_RELAXEDSIMD;
    }
    return SWASHM_F_V3 & ~f;
}

// Things that each feature adds, one to a module: it loads with every
// feature, and with the least that will do, but with everything except
// that feature it gets the verdict of the specification without it, or
// LIMIT for GC's, which are MALFORMED to 2.0. The modules are wasm-tools
// 1.264's of the text, stripped, after their first 8 bytes.
static void test_features(void)
{
    enum {
        POSTMVP     = SWASHM_F_POSTMVP,
        SIMD        = SWASHM_F_SIMD,
        TAILCALL    = SWASHM_F_TAILCALL,
        EXTCONST    = SWASHM_F_EXTCONST,
        MULTIMEMORY = SWASHM_F_MULTIMEMORY,
        MEMORY64    = SWASHM_F_MEMORY64,
        RELAXEDSIMD = SWASHM_F_RELAXEDSIMD,
        FUNCREFS    = SWASHM_F_FUNCREFS,
        EXCEPTIONS  = SWASHM_F_EXCEPTIONS,
        GC          = SWASHM_F_GC
    };
    #define W(s) s, sizeof(s)-1
    static struct {
        unsigned    out;            // the feature left out
        unsigned    least;          // the least mask with it
        int         status;
        char const *message;
        char const *sections;
        size_t      len;
    } const rows[] = {
        // (func (param i32) (result i32) (i32.extend8_s (local.get 0)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x06\x01\x60\x01\x7f\x01\x7f\x03\x02\x01\x00\x0a\x07\x01"
           "\x05\x00\x20\x00\xc0\x0b")},
        // (func (param f32) (result i32) (i32.trunc_sat_f32_s (local.get 0)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x06\x01\x60\x01\x7d\x01\x7f\x03\x02\x01\x00\x0a\x08\x01"
           "\x06\x00\x20\x00\xfc\x00\x0b")},
        // (type (func (result i32 i32)))
        {POSTMVP, POSTMVP, SWASHM_INVALID, "invalid result arity",
         W("\x01\x06\x01\x60\x00\x02\x7f\x7f")},
        // (func (i32.const 0) (block (param i32) (drop)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "malformed value type",
         W("\x01\x08\x02\x60\x00\x00\x60\x01\x7f\x00\x03\x02\x01\x00\x0a"
           "\x0a\x01\x08\x00\x41\x00\x02\x01\x1a\x0b\x0b")},
        // (type (func (param externref)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "malformed value type",
         W("\x01\x05\x01\x60\x01\x6f\x00")},
        // (func (local funcref))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "malformed value type",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x06\x01\x04\x01"
           "\x01\x70\x0b")},
        // (global (import "" "") funcref)
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "malformed value type",
         W("\x02\x06\x01\x00\x00\x03\x70\x00")},
        // (table 1 externref)
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "malformed reference type",
         W("\x04\x04\x01\x6f\x00\x01")},
        // (table 1 funcref) (table 1 funcref)
        {POSTMVP, POSTMVP, SWASHM_INVALID,
         "multiple tables are not allowed (yet)",
         W("\x04\x07\x02\x70\x00\x01\x70\x00\x01")},
        // (func (drop (ref.null func)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x07\x01\x05\x00"
           "\xd0\x70\x1a\x0b")},
        // (func (export "") (drop (ref.func 0)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x07\x04\x01\x00\x00"
           "\x00\x0a\x07\x01\x05\x00\xd2\x00\x1a\x0b")},
        // (func (drop (select (result i32) (i32.const 1) (i32.const 2)
        //   (i32.const 3))))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x0e\x01\x0c\x00"
           "\x41\x01\x41\x02\x41\x03\x1c\x01\x7f\x1a\x0b")},
        // (table 1 funcref) (func (drop (table.get 0 (i32.const 0))))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x04\x04\x01\x70\x00"
           "\x01\x0a\x09\x01\x07\x00\x41\x00\x25\x00\x1a\x0b")},
        // (table 1 funcref) (func (drop (table.size 0)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x04\x04\x01\x70\x00"
           "\x01\x0a\x08\x01\x06\x00\xfc\x10\x00\x1a\x0b")},
        // (table 1 funcref) (table 1 funcref) (func (call_indirect 1
        //   (i32.const 0)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "zero byte expected",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x04\x07\x02\x70\x00"
           "\x01\x70\x00\x01\x0a\x09\x01\x07\x00\x41\x00\x11\x00\x01\x0b")},
        // (memory 1) (func (memory.fill (i32.const 0) (i32.const 0)
        //   (i32.const 0)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x05\x03\x01\x00\x01"
           "\x0a\x0d\x01\x0b\x00\x41\x00\x41\x00\x41\x00\xfc\x0b\x00\x0b")},
        // (table 1 funcref) (func (table.copy (i32.const 0) (i32.const 0)
        //   (i32.const 0)))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x04\x04\x01\x70\x00"
           "\x01\x0a\x0e\x01\x0c\x00\x41\x00\x41\x00\x41\x00\xfc\x0e\x00"
           "\x00\x0b")},
        // (data ""), for memory 1 to Wasm 1.0, but it has no offset
        {POSTMVP, POSTMVP, SWASHM_MALFORMED,
         "unexpected end of section or function",
         W("\x0b\x03\x01\x01\x00")},
        // (elem func), for table 1 to Wasm 1.0, likewise
        {POSTMVP, POSTMVP, SWASHM_MALFORMED,
         "unexpected end of section or function",
         W("\x09\x04\x01\x01\x00\x00")},
        // (data "\00\0b\3e----..."), 65 bytes, which Wasm 1.0 reads as 62
        // for memory 1 at (i32.const 0)
        {POSTMVP, POSTMVP, SWASHM_INVALID, "unknown memory 1",
         W("\x0b\x44\x01\x01\x41\x00\x0b\x3e"
           "-------------------------------"
           "-------------------------------")},
        // (table 1 funcref) (elem (i32.const 0) funcref), for table 4
        {POSTMVP, POSTMVP, SWASHM_INVALID, "unknown table 4",
         W("\x04\x04\x01\x70\x00\x01\x09\x06\x01\x04\x41\x00\x0b\x00")},
        // an empty data count section
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "malformed section id",
         W("\x0c\x01\x00")},
        // (memory 1) (data "") (func (data.drop 0))
        {POSTMVP, POSTMVP, SWASHM_MALFORMED, "malformed section id",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x05\x03\x01\x00\x01"
           "\x0c\x01\x01\x0a\x07\x01\x05\x00\xfc\x09\x00\x0b\x0b\x03\x01"
           "\x01\x00")},
        // (global (import "" "") (mut i32))
        {POSTMVP, POSTMVP, SWASHM_INVALID,
         "mutable globals cannot be imported",
         W("\x02\x06\x01\x00\x00\x03\x7f\x01")},
        // (global (export "") (mut i32) (i32.const 0))
        {POSTMVP, POSTMVP, SWASHM_INVALID,
         "mutable globals cannot be exported",
         W("\x06\x06\x01\x7f\x01\x41\x00\x0b\x07\x04\x01\x00\x03\x00")},
        // (type (func (param v128)))
        {SIMD, SIMD, SWASHM_MALFORMED, "malformed reference type",
         W("\x01\x05\x01\x60\x01\x7b\x00")},
        // (func (local v128))
        {SIMD, SIMD, SWASHM_MALFORMED, "malformed reference type",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x06\x01\x04\x01"
           "\x01\x7b\x0b")},
        // (func (drop (v128.const i64x2 0 0)))
        {SIMD, SIMD, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x17\x01\x15\x00"
           "\xfd\x0c\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
           "\x00\x00\x00\x1a\x0b")},
        // (memory 1) (func (drop (v128.load (i32.const 0))))
        {SIMD, SIMD, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x05\x03\x01\x00\x01"
           "\x0a\x0b\x01\x09\x00\x41\x00\xfd\x00\x04\x00\x1a\x0b")},
        // (func (return_call 0))
        {TAILCALL, TAILCALL, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x06\x01\x04\x00"
           "\x12\x00\x0b")},
        // (table 1 funcref) (func (return_call_indirect (i32.const 0)))
        {TAILCALL, TAILCALL, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x04\x04\x01\x70\x00"
           "\x01\x0a\x09\x01\x07\x00\x41\x00\x13\x00\x00\x0b")},
        // (type (func)) (func (return_call_ref 0 (ref.null 0)))
        {TAILCALL, TAILCALL | FUNCREFS, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x08\x01\x06\x00"
           "\xd0\x00\x15\x00\x0b")},
        // (global i32 (i32.add (i32.const 1) (i32.const 2)))
        {EXTCONST, EXTCONST, SWASHM_INVALID, "constant expression required",
         W("\x06\x09\x01\x7f\x00\x41\x01\x41\x02\x6a\x0b")},
        // (memory 1) (data (i32.mul (i32.const 1) (i32.const 2)) "")
        {EXTCONST, EXTCONST, SWASHM_INVALID, "constant expression required",
         W("\x05\x03\x01\x00\x01\x0b\x09\x01\x00\x41\x01\x41\x02\x6c\x0b"
           "\x00")},
        // (global i32 (i32.const 1)) (global i32 (global.get 0))
        {EXTCONST | GC, EXTCONST, SWASHM_INVALID, "unknown global 0",
         W("\x06\x0b\x02\x7f\x00\x41\x01\x0b\x7f\x00\x23\x00\x0b")},
        // (global i32 (i32.const 1)) (global i32 (global.get 0))
        {EXTCONST | GC, GC, SWASHM_INVALID, "unknown global 0",
         W("\x06\x0b\x02\x7f\x00\x41\x01\x0b\x7f\x00\x23\x00\x0b")},
        // (memory 1) (global i32 (i32.const 1)) (data (global.get 0) "")
        {EXTCONST | GC, EXTCONST, SWASHM_INVALID, "unknown global 0",
         W("\x05\x03\x01\x00\x01\x06\x06\x01\x7f\x00\x41\x01\x0b\x0b\x06"
           "\x01\x00\x23\x00\x0b\x00")},
        // (memory 1) (global i32 (i32.const 1)) (data (global.get 0) "")
        {EXTCONST | GC, GC, SWASHM_INVALID, "unknown global 0",
         W("\x05\x03\x01\x00\x01\x06\x06\x01\x7f\x00\x41\x01\x0b\x0b\x06"
           "\x01\x00\x23\x00\x0b\x00")},
        // (global funcref (ref.null func)) (elem funcref (global.get 0))
        {EXTCONST | GC, GC, SWASHM_INVALID, "unknown global 0",
         W("\x06\x06\x01\x70\x00\xd0\x70\x0b\x09\x07\x01\x05\x70\x01\x23"
           "\x00\x0b")},
        // (memory 1) (memory 1)
        {MULTIMEMORY, MULTIMEMORY, SWASHM_INVALID,
         "multiple memories are not allowed (yet)",
         W("\x05\x05\x02\x00\x01\x00\x01")},
        // (memory 1) (memory 1) (func (drop (i32.load 1 (i32.const 0))))
        {MULTIMEMORY, MULTIMEMORY, SWASHM_MALFORMED, "malformed memop flags",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x05\x05\x02\x00\x01"
           "\x00\x01\x0a\x0b\x01\x09\x00\x41\x00\x28\x42\x01\x00\x1a\x0b")},
        // (memory 1) (memory 1) (func (drop (memory.size 1)))
        {MULTIMEMORY, MULTIMEMORY, SWASHM_MALFORMED, "zero byte expected",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x05\x05\x02\x00\x01"
           "\x00\x01\x0a\x07\x01\x05\x00\x3f\x01\x1a\x0b")},
        // (memory 1) (memory 1) (func (memory.copy 1 0 (i32.const 0)
        //   (i32.const 0) (i32.const 0)))
        {MULTIMEMORY, MULTIMEMORY | POSTMVP, SWASHM_MALFORMED,
         "zero byte expected",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x05\x05\x02\x00\x01"
           "\x00\x01\x0a\x0e\x01\x0c\x00\x41\x00\x41\x00\x41\x00\xfc\x0a"
           "\x01\x00\x0b")},
        // (memory i64 1)
        {MEMORY64, MEMORY64, SWASHM_MALFORMED, "integer too large",
         W("\x05\x03\x01\x04\x01")},
        // (table i64 1 funcref)
        {MEMORY64, MEMORY64, SWASHM_MALFORMED, "integer too large",
         W("\x04\x04\x01\x70\x04\x01")},
        // (func (param v128) (drop (i8x16.relaxed_swizzle (local.get 0)
        //   (local.get 0))))
        {RELAXEDSIMD, RELAXEDSIMD, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x05\x01\x60\x01\x7b\x00\x03\x02\x01\x00\x0a\x0c\x01\x0a"
           "\x00\x20\x00\x20\x00\xfd\x80\x02\x1a\x0b")},
        // (type (func)) (type (func (param (ref 0))))
        {FUNCREFS, FUNCREFS, SWASHM_MALFORMED, "malformed reference type",
         W("\x01\x09\x02\x60\x00\x00\x60\x01\x64\x00\x00")},
        // (type (func (param nullfuncref)))
        {FUNCREFS, FUNCREFS, SWASHM_MALFORMED, "malformed reference type",
         W("\x01\x05\x01\x60\x01\x73\x00")},
        // (rec (type (func)) (type (func)))
        {FUNCREFS, FUNCREFS, SWASHM_MALFORMED, "malformed function type",
         W("\x01\x09\x01\x4e\x02\x60\x00\x00\x60\x00\x00")},
        // (type (sub (func)))
        {FUNCREFS, FUNCREFS, SWASHM_MALFORMED, "malformed function type",
         W("\x01\x06\x01\x50\x00\x60\x00\x00")},
        // (type (func)) (func (unreachable) (call_ref 0))
        {FUNCREFS, FUNCREFS, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x07\x01\x05\x00"
           "\x00\x14\x00\x0b")},
        // (func (unreachable) (ref.as_non_null) (drop))
        {FUNCREFS, FUNCREFS, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x07\x01\x05\x00"
           "\x00\xd4\x1a\x0b")},
        // (func (unreachable) (br_on_null 0) (drop))
        {FUNCREFS, FUNCREFS, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x08\x01\x06\x00"
           "\x00\xd5\x00\x1a\x0b")},
        // (tag)
        {EXCEPTIONS, EXCEPTIONS, SWASHM_MALFORMED, "malformed section id",
         W("\x01\x04\x01\x60\x00\x00\x0d\x03\x01\x00\x00")},
        // (tag (import "" ""))
        {EXCEPTIONS, EXCEPTIONS, SWASHM_MALFORMED, "malformed import kind",
         W("\x01\x04\x01\x60\x00\x00\x02\x06\x01\x00\x00\x04\x00\x00")},
        // (type (func (param exnref)))
        {EXCEPTIONS, EXCEPTIONS, SWASHM_MALFORMED, "malformed reference type",
         W("\x01\x05\x01\x60\x01\x69\x00")},
        // (func (drop (ref.null exn)))
        {EXCEPTIONS, EXCEPTIONS, SWASHM_MALFORMED, "malformed heap type",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x07\x01\x05\x00"
           "\xd0\x69\x1a\x0b")},
        // (func (try_table))
        {EXCEPTIONS, EXCEPTIONS, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x08\x01\x06\x00"
           "\x1f\x40\x00\x0b\x0b")},
        // (func (unreachable) (throw_ref))
        {EXCEPTIONS, EXCEPTIONS, SWASHM_MALFORMED, "illegal opcode",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x06\x01\x04\x00"
           "\x00\x0a\x0b")},
        // (type (struct))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x01\x03\x01\x5f\x00")},
        // (type (array i8))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x01\x04\x01\x5e\x78\x00")},
        // (type (func (param anyref)))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x01\x05\x01\x60\x01\x6e\x00")},
        // (func (local i31ref))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x06\x01\x04\x01"
           "\x01\x6c\x0b")},
        // (func (drop (ref.null none)))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x07\x01\x05\x00"
           "\xd0\x71\x1a\x0b")},
        // (func (drop (ref.i31 (i32.const 1))))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x09\x01\x07\x00"
           "\x41\x01\xfb\x1c\x1a\x0b")},
        // (func (unreachable) (ref.eq) (drop))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x01\x04\x01\x60\x00\x00\x03\x02\x01\x00\x0a\x07\x01\x05\x00"
           "\x00\xd3\x1a\x0b")},
        // (global externref (extern.convert_any (ref.i31 (i32.const 1))))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x06\x0a\x01\x6f\x00\x41\x01\xfb\x1c\xfb\x1b\x0b")},
        // (table 1 externref (extern.convert_any (ref.i31 (i32.const 1))))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x04\x0d\x01\x40\x00\x6f\x00\x01\x41\x01\xfb\x1c\xfb\x1b\x0b")},
        // (elem externref (extern.convert_any (ref.i31 (i32.const 1))))
        {GC, GC, SWASHM_LIMIT, "unsupported feature: gc",
         W("\x09\x0b\x01\x05\x6f\x01\x41\x01\xfb\x1c\xfb\x1b\x0b")},
    };
    #undef W
    static unsigned char wasm[256] = {0, 'a', 's', 'm', 1, 0, 0, 0};
    swashm_Arena mem = heapregion(1<<20);
    for (int i = 0; i < (int)COUNT(rows); i++) {
        struct {
            unsigned features;
            int      status;
        } loads[] = {
            {0,                    SWASHM_OK},
            {SWASHM_F_V3,          SWASHM_OK},
            {rows[i].least,        SWASHM_OK},
            {without(rows[i].out), rows[i].status},
            {SWASHM_F_V2,          SWASHM_MALFORMED},
        };
        EXPECT(rows[i].len <= sizeof(wasm)-8);
        memcpy(wasm+8, rows[i].sections, rows[i].len);
        for (int k = 0; k < (rows[i].out==GC ? 5 : 4); k++) {
            swashm_Arena      p       = mem;
            swashm_Arena      scratch = {0, 0};
            swashm_Str        input   = {wasm, (swashm_Size)rows[i].len + 8};
            swashm_LoadConfig conf    = {loads[k].features, 0};
            swashm_Load       ld      = swashm_load(&p, scratch, input, &conf);
            int ok = ld.status==loads[k].status &&
                     (k!=3 || streq(ld.message, rows[i].message));
            EXPECT(ok);
            if (!ok) {
                fprintf(stderr, "api: features: row %d, mask %#x: %d "
                        "\"%.*s\"\n", i, loads[k].features, ld.status,
                        (int)ld.message.len, (char *)ld.message.data);
            }
        }
    }
    free(mem.beg);
}


// Every function's documented misuse (§2.1, §2.6) not checked above:
// null and foreign objects, bad counts and types, wrong exec states,
// and stores that were released. Each is refused, never followed.

static int longtrap(swashm_Call *call)
{
    char msg[400];
    memset(msg, 'x', sizeof(msg));
    swashm_Str s = {(unsigned char *)msg, (swashm_Size)sizeof(msg)};
    return swashm_trap(call, s);
}

static swashm_Exec *otherexec;
static swashm_Func *otherfunc;
static int          othercalls;

// A host function that calls into another exec of its store, and then
// misuses its own exec while it is running
static int callother(swashm_Call *call)
{
    swashm_Val    arg = i32v(3);
    swashm_Val    out;
    swashm_Result r   = swashm_call(otherexec, otherfunc, &arg, 1, &out, 1);
    othercalls++;
    EXPECT(r.status==SWASHM_OK && out.as.i32==2);
    EXPECT(swashm_resume(call->exec).status == SWASHM_BADCALL);
    swashm_abandon(call->exec);             // no effect: not suspended
    call->slots[0] = (unsigned)out.as.i32;
    return SWASHM_OK;
}

static void test_misuse(void)
{
    swashm_Arena   r1 = region(4<<20);
    swashm_Arena   r2 = region(4<<20);
    swashm_Store  *s  = swashm_newstore(&r1, 0);
    swashm_Store  *s2 = swashm_newstore(&r2, 0);
    swashm_Exec   *x  = swashm_newexec(s, 0);
    swashm_Exec   *x2 = swashm_newexec(s2, 0);
    swashm_Type    i32 = SWASHM_I32;
    swashm_Type    bad = 0x55;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *ii2 = swashm_newfunctype(s2, &i32, 1, &i32, 1);
    swashm_Func   *f  = swashm_newfunc(s, ii, nop, 0);
    swashm_Func   *f2 = swashm_newfunc(s2, ii2, nop, 0);
    swashm_Val     arg = i32v(1);
    swashm_Val     out;
    swashm_Result  res;
    EXPECT(s && s2 && x && x2 && ii && ii2 && f && f2);

    // Status names
    EXPECT(streq(swashm_statusname(SWASHM_OK), "ok"));
    EXPECT(streq(swashm_statusname(SWASHM_BADCALL), "bad call"));
    EXPECT(streq(swashm_statusname(-1), "unknown status"));
    EXPECT(streq(swashm_statusname(1000), "unknown status"));

    // Loading: no perm, a bad input length, a null input
    swashm_Arena scratch = {0, 0};
    swashm_Str   input   = {addwasm, COUNT(addwasm)};
    swashm_Load  ld      = swashm_load(0, scratch, input, 0);
    EXPECT(!ld.module && ld.status==SWASHM_OOM);
    input.len = -1;
    ld = swashm_load(&perm, scratch, input, 0);
    EXPECT(!ld.module && ld.status==SWASHM_MALFORMED);
    input.data = 0;
    input.len  = 8;
    ld = swashm_load(&perm, scratch, input, 0);
    EXPECT(!ld.module && ld.status==SWASHM_MALFORMED);

    // Module queries on no module
    EXPECT(swashm_importcount(0) == 0);
    EXPECT(swashm_importinfo(0, 0).type.kind == 0);
    swashm_Module *hm = LOAD(hostwasm);
    EXPECT(swashm_importinfo(hm, -1).type.kind == 0);
    EXPECT(swashm_importinfo(hm, 2).type.kind == 0);
    swashm_Str nullname = {0, 3};
    EXPECT(swashm_exportindex(hm, nullname) == -1);

    // Stores and execs
    swashm_Arena  r3 = region(1<<20);
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.reentry = -1;
    EXPECT(!swashm_newstore(&r3, &c));
    swashm_Arena inverted = {r3.end, r3.beg};
    EXPECT(!swashm_newstore(&inverted, 0));
    swashm_ExecConfig ec;
    memset(&ec, 0, sizeof(ec));
    ec.stack = 4;
    EXPECT(!swashm_newexec(s, &ec));
    ec.stack  = 0;
    ec.frames = -1;
    EXPECT(!swashm_newexec(s, &ec));
    ec.frames = 0;
    ec.slice  = -1;
    EXPECT(!swashm_newexec(s, &ec));
    EXPECT(!swashm_newexec(0, 0));
    swashm_setfuel(0, 5);
    EXPECT(swashm_fuel(0) == 0);
    swashm_interrupt(0);
    swashm_interrupt((swashm_Exec *)s);     // refused, writing nothing
    swashm_interrupt((swashm_Exec *)f);
    swashm_Type      jf[2] = {SWASHM_I64, SWASHM_F32};
    swashm_FuncType *jfty  = swashm_newfunctype(s, jf, 2, 0, 0);
    EXPECT(jfty && swashm_signature(jfty).nparams==2);
    res = swashm_call(x, f, &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_OK);
    swashm_release(0);

    // Function types and host functions
    EXPECT(!swashm_newfunctype(0, &i32, 1, &i32, 1));
    EXPECT(!swashm_newfunctype(s, &bad, 1, 0, 0));
    EXPECT(!swashm_newfunctype(s, 0, 0, &bad, 1));
    EXPECT(!swashm_newfunctype(s, &i32, -1, 0, 0));
    EXPECT(!swashm_newfunctype(s, 0, 1, 0, 0));
    EXPECT(swashm_signature(0).nparams == 0);
    EXPECT(!swashm_newfunc(s, ii, 0, 0));
    EXPECT(!swashm_newfunc(s, ii2, nop, 0));      // another store's type
    EXPECT(!swashm_newfunc(0, ii, nop, 0));
    EXPECT(swashm_trap(0, S("x")) == SWASHM_TRAP);
    EXPECT(!swashm_functypeof(0));

    // A host trap's text is cut to 255 bytes
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    res = swashm_call(x, swashm_newfunc(s, vv, longtrap, 0), 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    EXPECT(res.message.len==255 && res.message.data[254]=='x');

    // Host externs with bad types
    swashm_ExternType t = limits(SWASHM_EXTERN_MEMORY, 0, 2, 1, SWASHM_HASMAX);
    EXPECT(!swashm_newmemory(s, &t));             // min above max
    t = limits(SWASHM_EXTERN_MEMORY, 0, 1, 0, 1<<2);
    EXPECT(!swashm_newmemory(s, &t));             // no such flag
    t = limits(SWASHM_EXTERN_MEMORY, 0, 70000, 0, 0);
    EXPECT(!swashm_newmemory(s, &t));
    EXPECT(!swashm_newmemory(s, 0) && !swashm_newmemory(0, &t));
    t = limits(SWASHM_EXTERN_TABLE, SWASHM_I32, 1, 0, 0);
    EXPECT(!swashm_newtable(s, &t, i32v(0)));      // not a reference type
    t = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 1, 0, 0);
    EXPECT(!swashm_newtable(s, &t, typed(SWASHM_EXTERNREF)));
    swashm_Val fv = typed(SWASHM_FUNCREF);
    fv.as.func = f2;
    EXPECT(!swashm_newtable(s, &t, fv));           // another store's function
    t = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 3, 2, SWASHM_HASMAX);
    EXPECT(!swashm_newtable(s, &t, typed(SWASHM_FUNCREF)));
    t = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I32, 0, 0, 0);
    EXPECT(!swashm_newglobal(s, &t, typed(SWASHM_I64)));
    t.flags = SWASHM_HASMAX;
    EXPECT(!swashm_newglobal(s, &t, i32v(0)));
    t = limits(SWASHM_EXTERN_GLOBAL, bad, 0, 0, 0);
    EXPECT(!swashm_newglobal(s, &t, typed(bad)));
    EXPECT(!swashm_newtag(s, ii2));

    // Linking: another store's externs and instances, unready instances
    swashm_Linker *l = swashm_newlinker(s);
    EXPECT(!swashm_newlinker(0));
    EXPECT(swashm_define(l, S("m"), S("f"), ext(SWASHM_EXTERN_FUNC, f2))
           == SWASHM_BADCALL);
    EXPECT(swashm_define(l, S("m"), S("f"), ext(0, f)) == SWASHM_BADCALL);
    EXPECT(swashm_define(l, nullname, S("f"), ext(SWASHM_EXTERN_FUNC, f))
           == SWASHM_BADCALL);
    EXPECT(swashm_define(0, S("m"), S("f"), ext(SWASHM_EXTERN_FUNC, f))
           == SWASHM_BADCALL);
    EXPECT(swashm_define(l, S("m"), S("f"), ext(SWASHM_EXTERN_FUNC, f))
           == SWASHM_OK);
    EXPECT(swashm_resolve(0, hm, 0, 0).status == SWASHM_BADCALL);
    EXPECT(swashm_resolve(l, 0, 0, 0).status == SWASHM_BADCALL);
    swashm_Module *am = LOAD(addwasm);
    res = swashm_instantiate(x2, am, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *ai2 = res.instance;
    EXPECT(swashm_defineinstance(l, S("a"), ai2) == SWASHM_BADCALL);
    EXPECT(swashm_defineinstance(l, S("a"), 0) == SWASHM_BADCALL);
    EXPECT(swashm_defineinstance(0, S("a"), ai2) == SWASHM_BADCALL);

    // Instantiation: no exec, no module, another store's imports
    EXPECT(swashm_instantiate(0, am, 0, 0).status == SWASHM_BADCALL);
    EXPECT(swashm_instantiate(x, 0, 0, 0).status == SWASHM_BADCALL);
    swashm_Extern himp[2] = {
        ext(SWASHM_EXTERN_FUNC, f2), ext(SWASHM_EXTERN_FUNC, f2)
    };
    res = swashm_instantiate(x, hm, himp, 2);
    EXPECT(res.status==SWASHM_BADCALL && !res.instance);
    EXPECT(swashm_instantiate(x, hm, 0, 2).status == SWASHM_BADCALL);

    // Object access on nothing, out of range, or of the wrong kind
    EXPECT(swashm_export(0, S("add")).kind == 0);
    EXPECT(swashm_exportat(ai2, -1).kind == 0);
    EXPECT(swashm_exportat(ai2, 100).kind == 0);
    EXPECT(swashm_exportat(ai2, 0).kind == SWASHM_EXTERN_FUNC);
    EXPECT(swashm_memoryof(ai2, 1) == 0 && swashm_memoryof(ai2, -1) == 0);
    EXPECT(swashm_memoryof(ai2, 0) != 0);
    EXPECT(swashm_externtype(ext(0, f)).kind == 0);
    EXPECT(swashm_externtype(ext(SWASHM_EXTERN_TABLE, f)).kind == 0);
    EXPECT(swashm_externtype(ext(SWASHM_EXTERN_FUNC, 0)).kind == 0);
    EXPECT(!swashm_membytes(0).data && swashm_memgrow(0, 1)==-1);
    EXPECT(swashm_globalget(0).type == 0);
    EXPECT(swashm_globalset(0, i32v(0)) == SWASHM_BADCALL);
    EXPECT(swashm_tablesize(0) == 0 && swashm_tableget(0, 0).type == 0);
    EXPECT(swashm_tableset(0, 0, fv) == SWASHM_BADCALL);
    EXPECT(swashm_tablegrow(0, 1, fv) == -1);
    t = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 1, 2, SWASHM_HASMAX);
    swashm_Table *tab = swashm_newtable(s, &t, typed(SWASHM_FUNCREF));
    EXPECT(swashm_tableset(tab, 1, typed(SWASHM_FUNCREF)) == SWASHM_BADCALL);
    EXPECT(swashm_tableset(tab, 0, fv) == SWASHM_BADCALL);
    EXPECT(swashm_tableset(tab, 0, typed(SWASHM_EXTERNREF)) ==
           SWASHM_BADCALL);
    EXPECT(swashm_tablegrow(tab, 2, typed(SWASHM_FUNCREF)) == -1);
    EXPECT(swashm_tablegrow(tab, 1, fv) == -1);
    EXPECT(swashm_tablegrow(tab, 1, typed(SWASHM_FUNCREF)) == 1);
    EXPECT(swashm_tablesize(tab) == 2);

    // Calls: another store's exec or function, a foreign funcref slot,
    // every interface while suspended
    EXPECT(swashm_call(x2, f, &arg, 1, &out, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_call(x, f2, &arg, 1, &out, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_call(x, f, 0, 1, &out, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_call(x, f, &arg, 1, 0, 1).status == SWASHM_BADCALL);
    unsigned long long slots[2] = {1, 0};
    EXPECT(swashm_callraw(0, f, slots, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_callraw(x, f2, slots, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_callraw(x, f, 0, 1).status == SWASHM_BADCALL);
    swashm_Type      fr  = SWASHM_FUNCREF;
    swashm_FuncType *rv  = swashm_newfunctype(s, &fr, 1, 0, 0);
    swashm_Func     *rf  = swashm_newfunc(s, rv, nop, 0);
    slots[0] = (unsigned long long)(size_t)f2;
    EXPECT(swashm_callraw(x, rf, slots, 1).status == SWASHM_BADCALL);
    slots[0] = (unsigned long long)(size_t)f;
    nopcalls = 0;
    EXPECT(swashm_callraw(x, rf, slots, 1).status == SWASHM_OK);
    EXPECT(nopcalls == 1);

    swashm_Func *yf = swashm_newfunc(s, vv, yielder, 0);
    res = swashm_call(x, yf, 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    EXPECT(swashm_call(x, f, &arg, 1, &out, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_callraw(x, f, slots, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_instantiate(x, am, 0, 0).status == SWASHM_BADCALL);
    EXPECT(swashm_resume(x).status == SWASHM_OK);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    EXPECT(swashm_resume(0).status == SWASHM_BADCALL);
    swashm_abandon(0);

    // A host function may call another exec of its store; its own exec,
    // running, can't be resumed or abandoned
    otherexec = swashm_newexec(s, 0);
    swashm_Instance *ai = swashm_instantiate(x, am, 0, 0).instance;
    otherfunc = exportfunc(ai, "fib");
    res = swashm_call(x, swashm_newfunc(s, ii, callother, 0), &arg, 1, &out,
                      1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==2 && othercalls==1);

    swashm_release(s2);                     // no hook: nothing to release
}

// A host function's call onto another, idle exec of its store is that
// exec's outermost call (§2.2): a stop there is resumable and suspends
// that exec, which refuses calls until resumed, from inside the host
// function or later, or abandoned. A stop in a call nested on a running
// exec, the caller's own or the other one under a call of its own in
// progress, is not resumable and suspends nothing.
static swashm_Exec *susexec;
static swashm_Func *susfib;
static swashm_Func *susyield;
static swashm_Func *suscallf;
static int          susmode;

static int susyielder(swashm_Call *call)
{
    return call->resumed ? SWASHM_OK : SWASHM_YIELDED;
}

static int suspender(swashm_Call *call)
{
    swashm_Val    arg = i32v(20);
    swashm_Val    out, out2;
    swashm_Result r;
    switch (susmode) {
    case 0:                                 // out of fuel, resumed here
        swashm_setfuel(susexec, 100);
        r = swashm_call(susexec, susfib, &arg, 1, &out, 1);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && r.need>0);
        EXPECT(swashm_call(susexec, susfib, &arg, 1, &out2, 1).status ==
               SWASHM_BADCALL);
        swashm_setfuel(susexec, SWASHM_FUELMAX);
        r = swashm_resume(susexec);
        EXPECT(r.status==SWASHM_OK && !r.resumable && out.as.i32==6765);
        EXPECT(swashm_resume(susexec).status == SWASHM_BADCALL);
        break;
    case 1:                                 // a yield, abandoned here
        r = swashm_call(susexec, susyield, 0, 0, 0, 0);
        EXPECT(r.status==SWASHM_YIELDED && r.resumable);
        EXPECT(swashm_call(susexec, susfib, &arg, 1, &out2, 1).status ==
               SWASHM_BADCALL);
        swashm_abandon(susexec);
        r = swashm_call(susexec, susfib, &arg, 1, &out, 1);
        EXPECT(r.status==SWASHM_OK && out.as.i32==6765);
        break;
    case 2:                                 // a yield, resumed here
        r = swashm_call(susexec, susyield, 0, 0, 0, 0);
        EXPECT(r.status==SWASHM_YIELDED && r.resumable);
        r = swashm_resume(susexec);
        EXPECT(r.status==SWASHM_OK && !r.resumable);
        break;
    case 3:                                 // a yield, left suspended
        r = swashm_call(susexec, susyield, 0, 0, 0, 0);
        EXPECT(r.status==SWASHM_YIELDED && r.resumable);
        break;
    case 4:                                 // nested on the caller's exec
        swashm_setfuel(call->exec, 100);
        r = swashm_call(call->exec, susfib, &arg, 1, &out, 1);
        EXPECT(r.status==SWASHM_OUTOFFUEL && !r.resumable);
        swashm_setfuel(call->exec, SWASHM_FUELMAX);
        r = swashm_call(call->exec, susyield, 0, 0, 0, 0);
        EXPECT(r.status==SWASHM_YIELDED && !r.resumable);
        EXPECT(swashm_resume(call->exec).status == SWASHM_BADCALL);
        arg = i32v(3);
        r = swashm_call(call->exec, susfib, &arg, 1, &out, 1);
        EXPECT(r.status==SWASHM_OK && out.as.i32==2);
        break;
    case 5:                                 // onto the other exec, which
        susmode = 6;                        //   comes back here, mode 6
        r = swashm_call(susexec, suscallf, &arg, 1, &out, 1);
        EXPECT(r.status==SWASHM_TRAP && !r.resumable);
        EXPECT(swashm_resume(susexec).status == SWASHM_BADCALL);
        r = swashm_call(susexec, susfib, &arg, 1, &out, 1);
        EXPECT(r.status==SWASHM_OK && out.as.i32==6765);
        susmode = 5;
        break;
    case 6:                                 // nested on the other exec
        EXPECT(call->exec == susexec);
        swashm_setfuel(susexec, 100);
        r = swashm_call(susexec, susfib, &arg, 1, &out, 1);
        EXPECT(r.status==SWASHM_OUTOFFUEL && !r.resumable);
        swashm_setfuel(susexec, SWASHM_FUELMAX);
        r = swashm_call(susexec, susyield, 0, 0, 0, 0);
        EXPECT(r.status==SWASHM_YIELDED && !r.resumable);
        EXPECT(swashm_resume(susexec).status == SWASHM_BADCALL);
        return swashm_trap(call, S("nested stop"));
    }
    call->slots[0] = 1;
    return SWASHM_OK;
}

static void test_suspendother(void)
{
    swashm_Arena   r = region(4<<20);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, 0);
    susexec = swashm_newexec(s, 0);
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv  = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Func     *hf  = swashm_newfunc(s, ii, suspender, 0);
    susyield = swashm_newfunc(s, vv, susyielder, 0);
    EXPECT(s && x && susexec && hf && susyield);
    swashm_Result res = swashm_instantiate(x, LOAD(addwasm), 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Extern imp[2];
    imp[0] = ext(SWASHM_EXTERN_FUNC, hf);
    imp[1] = ext(SWASHM_EXTERN_FUNC, susyield);
    swashm_Result nres = swashm_instantiate(x, LOAD(nestwasm), imp, 2);
    EXPECT(nres.status == SWASHM_OK);
    if (!res.instance || !nres.instance) {
        return;
    }
    susfib   = exportfunc(res.instance, "fib");
    suscallf = exportfunc(nres.instance, "callf");

    swashm_Val arg = i32v(0);
    swashm_Val out;
    for (susmode = 0; susmode < 6; susmode++) {
        res = swashm_call(x, hf, &arg, 1, &out, 1);
        EXPECT(res.status==SWASHM_OK && out.as.i32==1);
        if (susmode == 3) {
            // Still suspended after the host function returned: refused
            // until resumed from the top level, then ready again
            arg = i32v(20);
            EXPECT(swashm_call(susexec, susfib, &arg, 1, &out, 1).status ==
                   SWASHM_BADCALL);
            res = swashm_resume(susexec);
            EXPECT(res.status==SWASHM_OK && !res.resumable);
            res = swashm_call(susexec, susfib, &arg, 1, &out, 1);
            EXPECT(res.status==SWASHM_OK && out.as.i32==6765);
            arg = i32v(0);
        }
        EXPECT(swashm_resume(susexec).status == SWASHM_BADCALL);
    }

    // The same from Wasm: callf calls the host function, which calls
    // onto the other exec (mode 0) or nests on its own (mode 4)
    susmode = 0;
    res = swashm_call(x, suscallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
    susmode = 4;
    res = swashm_call(x, suscallf, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
}
#endif


// M7: i64 memories and tables, and memories by index (3.0's
// multi-memory and memory64)

// (memory $a (export "a") 1 2) (memory $b (export "b") i64 1 3)
// (table $t (export "t") i64 2 funcref)
// (data (memory $b) (i64.const 0x10) "hi")
// (elem (table $t) (i64.const 1) func $size)
// (func (export "load") (param i64) (result i32)
//   (i32.load8_u $b (local.get 0)))
// (func (export "grow") (param i64) (result i64)
//   (memory.grow $b (local.get 0)))
// (func $size (export "size") (result i64) (memory.size $b))
// (func (export "call") (param i64) (result i64)
//   (call_indirect $t (result i64) (local.get 0)))
static unsigned char m7wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x01, 0x7e, 0x01, 0x7f, 0x60, 0x01, 0x7e, 0x01, 0x7e, 0x60, 0x00, 0x01,
    0x7e, 0x03, 0x05, 0x04, 0x00, 0x01, 0x02, 0x01, 0x04, 0x04, 0x01, 0x70,
    0x04, 0x02, 0x05, 0x07, 0x02, 0x01, 0x01, 0x02, 0x05, 0x01, 0x03, 0x07,
    0x29, 0x07, 0x01, 0x61, 0x02, 0x00, 0x01, 0x62, 0x02, 0x01, 0x01, 0x74,
    0x01, 0x00, 0x04, 0x6c, 0x6f, 0x61, 0x64, 0x00, 0x00, 0x04, 0x67, 0x72,
    0x6f, 0x77, 0x00, 0x01, 0x04, 0x73, 0x69, 0x7a, 0x65, 0x00, 0x02, 0x04,
    0x63, 0x61, 0x6c, 0x6c, 0x00, 0x03, 0x09, 0x07, 0x01, 0x00, 0x42, 0x01,
    0x0b, 0x01, 0x02, 0x0a, 0x1e, 0x04, 0x08, 0x00, 0x20, 0x00, 0x2d, 0x40,
    0x01, 0x00, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x40, 0x01, 0x0b, 0x04, 0x00,
    0x3f, 0x01, 0x0b, 0x07, 0x00, 0x20, 0x00, 0x11, 0x02, 0x00, 0x0b, 0x0b,
    0x09, 0x01, 0x02, 0x01, 0x42, 0x10, 0x0b, 0x02, 0x68, 0x69,
};

static swashm_Val i64v(long long v)
{
    swashm_Val r;
    memset(&r, 0, sizeof(r));
    r.type   = SWASHM_I64;
    r.as.i64 = v;
    return r;
}

static void test_m7(void)
{
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Arena  r = region(1<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    int a64 = SWASHM_HASMAX | SWASHM_ADDR64;

    // Host objects with i64 addresses: u64 limits, ADDR64 reported
    swashm_ExternType t = limits(SWASHM_EXTERN_MEMORY, 0, 1, 1ULL<<40, a64);
    swashm_Memory *m = swashm_newmemory(s, &t);
    EXPECT(m != 0);
    if (m) {
        swashm_ExternType et = swashm_externtype(ext(SWASHM_EXTERN_MEMORY, m));
        EXPECT(et.flags==a64 && et.min==1 && et.max==1ULL<<40);
        EXPECT(swashm_memgrow(m, 1) == 1);
        EXPECT(swashm_membytes(m).len == 2*65536);
        EXPECT(swashm_memgrow(m, 1ULL<<40) == -1);
        EXPECT(swashm_memgrow(m, ~0ULL) == -1);
    }
    t = limits(SWASHM_EXTERN_MEMORY, 0, 1, (1ULL<<48) + 1, a64);
    EXPECT(!swashm_newmemory(s, &t));
    t = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 1, 1ULL<<33, a64);
    swashm_Table *tab = swashm_newtable(s, &t, typed(SWASHM_FUNCREF));
    EXPECT(tab != 0);
    if (tab) {
        swashm_ExternType et = swashm_externtype(ext(SWASHM_EXTERN_TABLE, tab));
        EXPECT(et.flags==a64 && et.min==1 && et.max==1ULL<<33);
        EXPECT(swashm_tablegrow(tab, 1, typed(SWASHM_FUNCREF)) == 1);
        EXPECT(swashm_tablegrow(tab, 1ULL<<32, typed(SWASHM_FUNCREF)) == -1);
        EXPECT(!swashm_tableget(tab, 1ULL<<32).type);
        EXPECT(swashm_tableset(tab, (1ULL<<32) + 1, typed(SWASHM_FUNCREF))
               == SWASHM_BADCALL);
    }
    t = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 1, 1ULL<<33,
               SWASHM_HASMAX);
    EXPECT(!swashm_newtable(s, &t, typed(SWASHM_FUNCREF)));
    t = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, 1ULL<<32, 0,
               SWASHM_ADDR64);
    EXPECT(!swashm_newtable(s, &t, typed(SWASHM_FUNCREF)));

    // A module of two memories, the second i64, and an i64 table, which
    // the default load mask takes (M7)
    swashm_Arena scratch = {0, 0};
    swashm_Str   input   = {m7wasm, COUNT(m7wasm)};
    swashm_Load  ld      = swashm_load(&perm, scratch, input, 0);
    EXPECT(ld.status == SWASHM_OK);
    if (!ld.module) {
        printf("api: the M7 module: %.*s\n",
               (int)ld.message.len, (char *)ld.message.data);
        return;
    }
    swashm_Port p = swashm_exportinfo(ld.module, 1);
    EXPECT(p.type.kind==SWASHM_EXTERN_MEMORY && p.type.flags==a64);
    EXPECT(p.type.min==1 && p.type.max==3);
    swashm_Result res = swashm_instantiate(x, ld.module, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    swashm_Memory *ma = swashm_memoryof(inst, 0);
    swashm_Memory *mb = swashm_memoryof(inst, 1);
    EXPECT(ma && mb && ma!=mb && !swashm_memoryof(inst, 2));
    EXPECT(mb == swashm_export(inst, S("b")).as.memory);
    swashm_Str bytes = swashm_membytes(mb);
    EXPECT(bytes.len==65536 && bytes.data[0x10]=='h' && bytes.data[0x11]=='i');
    EXPECT(!swashm_membytes(ma).data[0x10]);
    swashm_ExternType et = swashm_externtype(ext(SWASHM_EXTERN_MEMORY, mb));
    EXPECT(et.flags==a64 && et.min==1 && et.max==3);
    #if SWASHM_API_EXEC
    swashm_Val v;
    swashm_Val arg = i64v(0x11);
    res = swashm_call(x, exportfunc(inst, "load"), &arg, 1, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.as.i32=='i');
    arg = i64v(0x100000011);                // a 32-bit address would hit
    res = swashm_call(x, exportfunc(inst, "load"), &arg, 1, &v, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_MEMORY);
    EXPECT(swashm_memgrow(mb, 1) == 1);     // the host grows memory 1,
    res = swashm_call(x, exportfunc(inst, "size"), 0, 0, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.type==SWASHM_I64 && v.as.i64==2);
    arg = i64v(2);                          //   past its max: -1 as i64
    res = swashm_call(x, exportfunc(inst, "grow"), &arg, 1, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.as.i64==-1);
    arg = i64v(1);
    res = swashm_call(x, exportfunc(inst, "grow"), &arg, 1, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.as.i64==2);
    EXPECT(swashm_membytes(mb).len == 3*65536);
    arg = i64v(0x30000ffff);
    res = swashm_call(x, exportfunc(inst, "load"), &arg, 1, &v, 1);
    EXPECT(res.status == SWASHM_TRAP);
    arg = i64v(1);                          // call_indirect, i64 index
    res = swashm_call(x, exportfunc(inst, "call"), &arg, 1, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.as.i64==3);
    arg = i64v(0x100000001);
    res = swashm_call(x, exportfunc(inst, "call"), &arg, 1, &v, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNDEFINED);
    #endif
}


// M9: typed function references (3.0). Concrete reference types cross
// the API store-relative (swashm_reftype), introspection reports them
// module-relative (swashm_modulesig), imports match by subtyping, and
// every reference value is checked against its exact declared type.
// SWASHM_F_FUNCREFS is implemented, so a module that fails to load is
// a failure. From wasm-tools 1.264 (parse, strip):
//   m9expwasm:
//     (type $a (sub (func (result i32))))
//     (type $b (sub final $a (func (result i32))))
//     (func $ka (export "ka") (type $a) (i32.const 5))
//     (func $kb (export "kb") (type $b) (i32.const 7))
//     (global (export "gb") (ref $b) (ref.func $kb))
//   m9impwasm:
//     (type $a (sub (func (result i32))))
//     (import "e" "f" (func $f (type $a)))
//     (import "e" "g" (global $g (ref null $a)))
//     (table $t (export "t") 2 (ref $a) (ref.func $f))
//     (func (export "callref") (param (ref null $a)) (result i32)
//       (call_ref $a (local.get 0)))
//     (func (export "tget") (param i32) (result i32)
//       (call_ref $a (table.get $t (local.get 0))))
//     (func (export "gget") (result i32)
//       (call_ref $a (global.get $g)))
//     (func (export "asnn") (param (ref null $a)) (result (ref $a))
//       (ref.as_non_null (local.get 0)))
//   m9hostwasm:
//     (type $a (sub (func (result i32))))
//     (type $h (func (param (ref null $a)) (result (ref $a))))
//     (import "env" "h" (func $h (type $h)))
//     (func (export "viahost") (param (ref null $a)) (result i32)
//       (call_ref $a (call $h (local.get 0))))

static unsigned char m9expwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0e, 0x02, 0x50,
    0x00, 0x60, 0x00, 0x01, 0x7f, 0x4f, 0x01, 0x00, 0x60, 0x00, 0x01, 0x7f,
    0x03, 0x03, 0x02, 0x00, 0x01, 0x06, 0x07, 0x01, 0x64, 0x01, 0x00, 0xd2,
    0x01, 0x0b, 0x07, 0x10, 0x03, 0x02, 0x6b, 0x61, 0x00, 0x00, 0x02, 0x6b,
    0x62, 0x00, 0x01, 0x02, 0x67, 0x62, 0x03, 0x00, 0x0a, 0x0b, 0x02, 0x04,
    0x00, 0x41, 0x05, 0x0b, 0x04, 0x00, 0x41, 0x07, 0x0b,
};

static unsigned char m9impwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x1d, 0x05, 0x50,
    0x00, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x01, 0x63, 0x00, 0x01, 0x7f, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x01, 0x63, 0x00,
    0x01, 0x64, 0x00, 0x02, 0x0f, 0x02, 0x01, 0x65, 0x01, 0x66, 0x00, 0x00,
    0x01, 0x65, 0x01, 0x67, 0x03, 0x63, 0x00, 0x00, 0x03, 0x05, 0x04, 0x01,
    0x02, 0x03, 0x04, 0x04, 0x0a, 0x01, 0x40, 0x00, 0x64, 0x00, 0x00, 0x02,
    0xd2, 0x00, 0x0b, 0x07, 0x24, 0x05, 0x01, 0x74, 0x01, 0x00, 0x07, 0x63,
    0x61, 0x6c, 0x6c, 0x72, 0x65, 0x66, 0x00, 0x01, 0x04, 0x74, 0x67, 0x65,
    0x74, 0x00, 0x02, 0x04, 0x67, 0x67, 0x65, 0x74, 0x00, 0x03, 0x04, 0x61,
    0x73, 0x6e, 0x6e, 0x00, 0x04, 0x0a, 0x1e, 0x04, 0x06, 0x00, 0x20, 0x00,
    0x14, 0x00, 0x0b, 0x08, 0x00, 0x20, 0x00, 0x25, 0x00, 0x14, 0x00, 0x0b,
    0x06, 0x00, 0x23, 0x00, 0x14, 0x00, 0x0b, 0x05, 0x00, 0x20, 0x00, 0xd4,
    0x0b,
};

static unsigned char m9hostwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x14, 0x03, 0x50,
    0x00, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x01, 0x63, 0x00, 0x01, 0x64, 0x00,
    0x60, 0x01, 0x63, 0x00, 0x01, 0x7f, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e,
    0x76, 0x01, 0x68, 0x00, 0x01, 0x03, 0x02, 0x01, 0x02, 0x07, 0x0b, 0x01,
    0x07, 0x76, 0x69, 0x61, 0x68, 0x6f, 0x73, 0x74, 0x00, 0x01, 0x0a, 0x0a,
    0x01, 0x08, 0x00, 0x20, 0x00, 0x10, 0x00, 0x14, 0x00, 0x0b,
};

static swashm_Func *m9ka;
static swashm_Func *m9kb;
static swashm_Func *m9other;            // ()->i32 final: not an $a
static int          m9mode;

// env.h: (ref null $a) -> (ref $a), by m9mode: 0 its argument, or ka
// for null; 1 null; 2 a function of another type; 3 kb, a subtype's
static int m9host(swashm_Call *call)
{
    swashm_Func *f = (swashm_Func *)(size_t)call->slots[0];
    switch (m9mode) {
    case 0: f = f ? f : m9ka;  break;
    case 1: f = 0;             break;
    case 2: f = m9other;       break;
    case 3: f = m9kb;          break;
    }
    call->slots[0] = (unsigned long long)(size_t)f;
    return SWASHM_OK;
}

static swashm_Val refv(swashm_Type t, swashm_Func *f)
{
    swashm_Val r = typed(t);
    r.as.func = f;
    return r;
}

// A module-relative concrete type: (ref null? $index)
static int ismodref(swashm_Type t, unsigned index, int nullable)
{
    return (t & SWASHM_CONCRETE) && (t>>32)==index &&
           !(t & SWASHM_NONNULL)==!!nullable;
}

#if SWASHM_API_EXEC
static swashm_Result m9call(swashm_Exec *x, swashm_Instance *inst,
                            char const *name, swashm_Val *arg, int nargs,
                            swashm_Val *result)
{
    return swashm_call(x, exportfunc(inst, name), arg, nargs, result, 1);
}
#endif

static void test_m9(void)
{
    // Under the 2.0 mask a sub type is 2.0's verdict
    swashm_Arena      scratch = {0, 0};
    swashm_LoadConfig lc;
    memset(&lc, 0, sizeof(lc));
    lc.features = SWASHM_F_V2;
    swashm_Str  in = {m9expwasm, COUNT(m9expwasm)};
    swashm_Load ld = swashm_load(&perm, scratch, in, &lc);
    EXPECT(ld.status == SWASHM_MALFORMED);
    ld = swashm_load(&perm, scratch, in, 0);
    EXPECT(ld.module);
    if (!ld.module) {
        printf("api: M9 modules fail to load: %.*s\n",
               (int)ld.message.len, (char *)ld.message.data);
        return;
    }
    swashm_Module *me = ld.module;
    swashm_Module *mi = LOAD(m9impwasm);
    swashm_Module *mh = LOAD(m9hostwasm);
    if (!mi || !mh) {
        return;
    }

    // Introspection: module-relative concrete indexes
    swashm_Port p = swashm_exportinfo(me, 2);
    EXPECT(p.type.kind==SWASHM_EXTERN_GLOBAL && ismodref(p.type.type, 1, 0));
    swashm_Signature sig = swashm_modulesig(me, 1);
    EXPECT(sig.nparams==0 && sig.nresults==1 && sig.results[0]==SWASHM_I32);
    EXPECT(!swashm_modulesig(me, 2).nresults);
    EXPECT(!swashm_modulesig(me, -1).nresults);
    p = swashm_importinfo(mi, 1);
    EXPECT(p.type.kind==SWASHM_EXTERN_GLOBAL && ismodref(p.type.type, 0, 1));
    p = swashm_exportinfo(mi, 4);           // asnn
    EXPECT(p.type.sig.nparams==1 && ismodref(p.type.sig.params[0], 0, 1));
    EXPECT(ismodref(p.type.sig.results[0], 0, 0));
    p = swashm_exportinfo(mi, 0);           // the table
    EXPECT(p.type.kind==SWASHM_EXTERN_TABLE && ismodref(p.type.type, 0, 0));
    sig = swashm_modulesig(mh, 1);
    EXPECT(sig.nparams==1 && ismodref(sig.params[0], 0, 1));
    EXPECT(sig.nresults==1 && ismodref(sig.results[0], 0, 0));

    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Arena  r = region(1<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    swashm_Result res = swashm_instantiate(x, me, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    swashm_Instance *ie = res.instance;
    m9ka = exportfunc(ie, "ka");
    m9kb = exportfunc(ie, "kb");
    swashm_Global   *gb = swashm_export(ie, S("gb")).as.global;
    swashm_FuncType *fa = swashm_functypeof(m9ka);
    swashm_FuncType *fb = swashm_functypeof(m9kb);
    swashm_Type      ta  = swashm_reftype(fa, 0);
    swashm_Type      tan = swashm_reftype(fa, 1);
    swashm_Type      tb  = swashm_reftype(fb, 0);
    swashm_Type      tbn = swashm_reftype(fb, 1);
    EXPECT(fa && fb && fa!=fb && ta && tb);
    EXPECT((ta & SWASHM_CONCRETE) && (ta & SWASHM_NONNULL));
    EXPECT(tan == (ta & ~(swashm_Type)SWASHM_NONNULL) && tb>>32!=ta>>32);
    EXPECT(swashm_externtype(ext(SWASHM_EXTERN_GLOBAL, gb)).type == tb);
    swashm_Val v = swashm_globalget(gb);
    EXPECT(v.type==tb && v.as.func==m9kb);
    swashm_Type i32 = SWASHM_I32;
    m9other = swashm_newfunc(s, swashm_newfunctype(s, 0, 0, &i32, 1), nop, 0);
    EXPECT(m9other != 0);

    // Linking: a function of a declared subtype, an immutable global of
    // a subtype; never a structurally equal type that isn't declared a
    // subtype, a mutable global of another type, nor a supertype
    swashm_ExternType gt = limits(SWASHM_EXTERN_GLOBAL, tan, 0, 0, 0);
    swashm_Global *gnull = swashm_newglobal(s, &gt, typed(tan));
    gt.flags = SWASHM_MUTABLE;
    swashm_Global *gmut  = swashm_newglobal(s, &gt, typed(tan));
    gt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_FUNCREF, 0, 0, 0);
    swashm_Global *gfref = swashm_newglobal(s, &gt,
                                            refv(SWASHM_FUNCREF, m9kb));
    EXPECT(gnull && gmut && gfref);
    gt = limits(SWASHM_EXTERN_GLOBAL, ta, 0, 0, 0);
    EXPECT(!swashm_newglobal(s, &gt, typed(ta)));     // null, non-null type
    EXPECT(!swashm_newglobal(s, &gt, refv(ta, m9other)));
    EXPECT(!swashm_newglobal(s, &gt, refv(tb, m9kb)));  // inexact type
    struct { void *f, *g; int ok, at; } links[] = {
        {0, 0, 1, -1},
        {0, 0, 1, -1},
        {0, 0, 0, 0},
        {0, 0, 0, 1},
        {0, 0, 0, 1},
        {0, 0, 1, -1},
    };
    links[0].f = m9kb;     links[0].g = gb;
    links[1].f = m9ka;     links[1].g = gnull;
    links[2].f = m9other;  links[2].g = gb;
    links[3].f = m9kb;     links[3].g = gmut;
    links[4].f = m9kb;     links[4].g = gfref;
    links[5].f = m9ka;     links[5].g = gb;
    swashm_Instance *ii = 0;
    swashm_Instance *inull = 0;
    for (int i = 0; i < (int)COUNT(links); i++) {
        swashm_Extern imp[2];
        imp[0] = ext(SWASHM_EXTERN_FUNC, links[i].f);
        imp[1] = ext(SWASHM_EXTERN_GLOBAL, links[i].g);
        res = swashm_instantiate(x, mi, imp, 2);
        EXPECT(res.status == (links[i].ok ? SWASHM_OK : SWASHM_LINKERR));
        EXPECT(res.import == links[i].at);
        if (!links[i].ok) {
            EXPECT(streq(res.message, "incompatible import type"));
        }
        ii    = i==0 ? res.instance : ii;
        inull = i==1 ? res.instance : inull;
    }
    if (!ii || !inull) {
        return;
    }

    // A non-nullable table, its initializer in every element: values of
    // exactly its type, non-null, of $a or a subtype
    swashm_Table *t = swashm_export(ii, S("t")).as.table;
    EXPECT(swashm_tablesize(t) == 2);
    EXPECT(swashm_externtype(ext(SWASHM_EXTERN_TABLE, t)).type == ta);
    v = swashm_tableget(t, 1);
    EXPECT(v.type==ta && v.as.func==m9kb);
    EXPECT(swashm_tableset(t, 0, typed(ta)) == SWASHM_BADCALL);
    EXPECT(swashm_tableset(t, 0, refv(ta, m9other)) == SWASHM_BADCALL);
    EXPECT(swashm_tableset(t, 0, refv(tb, m9ka)) == SWASHM_BADCALL);
    EXPECT(swashm_tableset(t, 0, refv(tan, m9ka)) == SWASHM_BADCALL);
    EXPECT(swashm_tableset(t, 0, refv(ta, m9ka)) == SWASHM_OK);
    EXPECT(swashm_tablegrow(t, 1, typed(ta)) == -1);
    EXPECT(swashm_tablegrow(t, 1, refv(ta, m9kb)) == 2);
    EXPECT(swashm_tableget(t, 0).as.func == m9ka);

    #if SWASHM_API_EXEC
    swashm_Val arg, out;
    arg = i32v(0);
    res = m9call(x, ii, "tget", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5);
    arg = i32v(2);
    res = m9call(x, ii, "tget", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
    arg = refv(tan, m9kb);
    res = m9call(x, ii, "callref", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
    arg = refv(tan, 0);
    res = m9call(x, ii, "callref", &arg, 1, &out);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_NULLFUNC);
    arg = refv(tbn, m9kb);                  // the declared type exactly
    EXPECT(m9call(x, ii, "callref", &arg, 1, &out).status == SWASHM_BADCALL);
    arg = refv(ta, m9kb);
    EXPECT(m9call(x, ii, "callref", &arg, 1, &out).status == SWASHM_BADCALL);
    arg = refv(tan, m9other);
    EXPECT(m9call(x, ii, "callref", &arg, 1, &out).status == SWASHM_BADCALL);
    res = m9call(x, ii, "gget", 0, 0, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
    res = m9call(x, inull, "gget", 0, 0, &out);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_NULLFUNC);
    arg = refv(tan, m9ka);
    res = m9call(x, ii, "asnn", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.type==ta && out.as.func==m9ka);
    arg = refv(tan, 0);
    res = m9call(x, ii, "asnn", &arg, 1, &out);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_NULLREF);
    unsigned long long slots[1] = {(unsigned long long)(size_t)m9other};
    swashm_Func *callref = exportfunc(ii, "callref");
    EXPECT(swashm_callraw(x, callref, slots, 1).status == SWASHM_BADCALL);
    slots[0] = (unsigned long long)(size_t)m9ka;
    res = swashm_callraw(x, callref, slots, 1);
    EXPECT(res.status==SWASHM_OK && (int)slots[0]==5);
    #endif

    // A host function taking and returning concrete references, of the
    // module's type exactly: functions are final, so no other matches
    swashm_FuncType *ht = swashm_newfunctype(s, &tan, 1, &ta, 1);
    swashm_FuncType *hn = swashm_newfunctype(s, &tan, 1, &tan, 1);
    EXPECT(ht && hn && ht!=hn);
    EXPECT(swashm_signature(ht).params[0] == tan);
    swashm_Extern hext;
    hext = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, hn, m9host, 0));
    res  = swashm_instantiate(x, mh, &hext, 1);
    EXPECT(res.status==SWASHM_LINKERR && res.import==0);
    hext = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, ht, m9host, 0));
    res = swashm_instantiate(x, mh, &hext, 1);
    EXPECT(res.status == SWASHM_OK);
    #if SWASHM_API_EXEC
    if (res.instance) {
        swashm_Instance *ih = res.instance;
        int want[] = {7, 5, -1, -1, 7};
        for (int i = 0; i < (int)COUNT(want); i++) {
            m9mode = i<2 ? 0 : i-1;
            arg = refv(tan, i ? 0 : m9kb);
            res = m9call(x, ih, "viahost", &arg, 1, &out);
            if (want[i] < 0) {
                EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
                EXPECT(streq(res.message,
                             "host function returned an invalid reference"));
            } else {
                EXPECT(res.status==SWASHM_OK && out.as.i32==want[i]);
            }
        }
    }
    #endif

    // Region sizes from too small upward: phase 2 never fails after its
    // one check, and every instance's table starts non-null
    static char sweep[48<<10];
    int done = 0;
    for (swashm_Size n = 1<<10; n <= (swashm_Size)sizeof(sweep); n += 256) {
        swashm_Arena  rs = {sweep, sweep + n};
        swashm_Store *ss = swashm_newstore(&rs, 0);
        swashm_ExecConfig sc;
        memset(&sc, 0, sizeof(sc));
        sc.stack  = 512;
        sc.frames = 4;
        swashm_Exec *xs = ss ? swashm_newexec(ss, &sc) : 0;
        if (!xs) {
            continue;
        }
        res = swashm_instantiate(xs, me, 0, 0);
        EXPECT(res.status==SWASHM_OK || res.status==SWASHM_OOM);
        if (!res.instance) {
            continue;
        }
        swashm_Extern imp[2];
        imp[0] = swashm_export(res.instance, S("kb"));
        imp[1] = swashm_export(res.instance, S("gb"));
        res = swashm_instantiate(xs, mi, imp, 2);
        EXPECT(res.status==SWASHM_OK || res.status==SWASHM_OOM);
        if (res.instance) {
            swashm_Table *st = swashm_export(res.instance, S("t")).as.table;
            EXPECT(swashm_tableget(st, 0).as.func == imp[0].as.func);
            EXPECT(swashm_tableget(st, 1).as.func == imp[0].as.func);
            done++;
        }
    }
    EXPECT(done > 0);
}

// (type $t (func (result i32))) (import "m" "g" (global (ref null $t))),
// with bytes M9NF_NULL (0x63, or 0x64 for (ref $t)) and M9NF_MUT
static unsigned char m9nfwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x02, 0x09, 0x01, 0x01, 0x6d, 0x01, 0x67, 0x03, 0x63,
    0x00, 0x00,
};
enum { M9NF_NULL = 23, M9NF_MUT = 25 };

// An immutable global of type nullfuncref matches an import of type
// (ref null $t) in a fresh store, before anything registers $t, and
// still after; never a (ref $t) or a mutable import
static void test_m9nofunc(void)
{
    struct { int null, mut, gmut, ok; } cases[] = {
        {0x63, 0, 0, 1}, {0x64, 0, 0, 0}, {0x63, 1, 1, 0},
    };
    for (int reg = 0; reg < 2; reg++) {
        for (int i = 0; i < (int)COUNT(cases); i++) {
            m9nfwasm[M9NF_NULL] = (unsigned char)cases[i].null;
            m9nfwasm[M9NF_MUT]  = (unsigned char)cases[i].mut;
            swashm_Arena      scratch = {0, 0};
            swashm_Str        in = {m9nfwasm, COUNT(m9nfwasm)};
            swashm_Load       ld = swashm_load(&perm, scratch, in, 0);
            EXPECT(ld.module);
            if (!ld.module) {
                printf("api: M9 nofunc fails to load: %.*s\n",
                       (int)ld.message.len, (char *)ld.message.data);
                return;
            }
            swashm_ExecConfig xc;
            memset(&xc, 0, sizeof(xc));
            xc.stack  = 4<<10;
            xc.frames = 4;
            swashm_Arena  r = region(64<<10);
            swashm_Store *s = swashm_newstore(&r, 0);
            swashm_Exec  *x = swashm_newexec(s, &xc);
            swashm_Type   i32 = SWASHM_I32;
            if (reg) {
                EXPECT(swashm_newfunctype(s, 0, 0, &i32, 1) != 0);
            }
            swashm_ExternType gt = limits(SWASHM_EXTERN_GLOBAL,
                                          SWASHM_NULLFUNCREF, 0, 0,
                                          cases[i].gmut ? SWASHM_MUTABLE : 0);
            swashm_Global *g = swashm_newglobal(s, &gt,
                                                typed(SWASHM_NULLFUNCREF));
            EXPECT(g != 0);
            swashm_Extern imp = ext(SWASHM_EXTERN_GLOBAL, g);
            swashm_Result res = swashm_instantiate(x, ld.module, &imp, 1);
            if (cases[i].ok) {
                EXPECT(res.status == SWASHM_OK);
            } else {
                EXPECT(res.status==SWASHM_LINKERR && res.import==0);
            }
        }
    }
    m9nfwasm[M9NF_NULL] = 0x63;
    m9nfwasm[M9NF_MUT]  = 0;
}


// M10: exceptions (3.0). Tags are objects, their own identity; host
// exceptions are exnref words, checked on every use; host functions
// throw with swashm_throw or pass on a nested call's SWASHM_EXCEPTION;
// an uncaught exception ends a call with it in swashm_Result.exn.
// SWASHM_F_EXCEPTIONS is implemented, so an exception heap that makes
// nothing, or a module that fails to load, is a failure. From
// wasm-tools 1.264 (parse, strip --all):
//   (import "env" "h" (func $h (param i32)))
//   (import "env" "t" (tag $t (param i32)))
//   (tag $e (export "e") (param i32))
//   (global $g (export "g") (mut exnref) (ref.null exn))
//   (table $tab (export "tab") 2 exnref)
//   (func (export "catchhost") (param i32) (result i32)
//     (block $c (result i32)
//       (try_table (catch $t $c) (call $h (local.get 0)))
//       (i32.const -1)))
//   (func (export "throw") (param i32) (throw $e (local.get 0)))
//   (func (export "keep") (param i32)
//     (global.set $g
//       (block $c (result exnref)
//         (try_table (catch_all_ref $c) (throw $e (local.get 0)))
//         (unreachable))))
//   (func (export "rethrow") (throw_ref (global.get $g)))
//   (func (export "tabrethrow") (param i32)
//     (throw_ref (table.get $tab (local.get 0))))
//   (func (export "id") (param exnref) (result exnref) (local.get 0))
static unsigned char m10wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x12, 0x04, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60,
    0x01, 0x69, 0x01, 0x69, 0x02, 0x12, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x68, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x74, 0x04, 0x00, 0x00,
    0x03, 0x07, 0x06, 0x01, 0x00, 0x00, 0x02, 0x00, 0x03, 0x04, 0x04, 0x01,
    0x69, 0x00, 0x02, 0x0d, 0x03, 0x01, 0x00, 0x00, 0x06, 0x06, 0x01, 0x69,
    0x01, 0xd0, 0x69, 0x0b, 0x07, 0x46, 0x09, 0x01, 0x65, 0x04, 0x01, 0x01,
    0x67, 0x03, 0x00, 0x03, 0x74, 0x61, 0x62, 0x01, 0x00, 0x09, 0x63, 0x61,
    0x74, 0x63, 0x68, 0x68, 0x6f, 0x73, 0x74, 0x00, 0x01, 0x05, 0x74, 0x68,
    0x72, 0x6f, 0x77, 0x00, 0x02, 0x04, 0x6b, 0x65, 0x65, 0x70, 0x00, 0x03,
    0x07, 0x72, 0x65, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x04, 0x0a, 0x74,
    0x61, 0x62, 0x72, 0x65, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x05, 0x02,
    0x69, 0x64, 0x00, 0x06, 0x0a, 0x41, 0x06, 0x12, 0x00, 0x02, 0x7f, 0x1f,
    0x40, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b, 0x41, 0x7f,
    0x0b, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x08, 0x01, 0x0b, 0x12, 0x00, 0x02,
    0x69, 0x1f, 0x40, 0x01, 0x03, 0x00, 0x20, 0x00, 0x08, 0x01, 0x0b, 0x00,
    0x0b, 0x24, 0x00, 0x0b, 0x05, 0x00, 0x23, 0x00, 0x0a, 0x0b, 0x07, 0x00,
    0x20, 0x00, 0x25, 0x00, 0x0a, 0x0b, 0x04, 0x00, 0x20, 0x00, 0x0b,
};

// A stale word for an exnref word: its slot at a later generation.
static unsigned long long m10stale(unsigned long long w)
{
    return w + (1ull<<32);
}

static swashm_Store    *m10store;
static swashm_Tag      *m10tag;         // env.t: (param i32)
static swashm_Tag      *m10other;       // another (param i32) tag
static swashm_Exec     *m10x2;          // another exec of the store
static swashm_Instance *m10inst;
static int              m10mode;
static unsigned long long m10made;      // the last exception m10host made

// env.h(i32), by m10mode: 0 throw a new env.t exception of the argument
// plus one; 1 the same of m10other; 2 return; 3 pass on a nested call
// of the export "throw" on this exec; 4 the same on m10x2, thrown on
// with swashm_throw; 5 throw a stale word; 6 run out of fuel, then
// throw, which the rethrow can't pay
static int m10host(swashm_Call *call)
{
    swashm_Val    arg = i32v((int)(unsigned)call->slots[0] + 1);
    swashm_Func  *f   = 0;
    swashm_Result r;
    switch (m10mode) {
    case 0:
    case 6:
        m10made = swashm_newexn(m10store, m10tag, &arg, 1);
        if (m10mode == 6) {
            swashm_setfuel(call->exec, 0);
        }
        return swashm_throw(call, m10made);
    case 1:
        m10made = swashm_newexn(m10store, m10other, &arg, 1);
        return swashm_throw(call, m10made);
    case 2:
        return SWASHM_OK;
    case 3:
        f = swashm_export(m10inst, S("throw")).as.func;
        r = swashm_call(call->exec, f, &arg, 1, 0, 0);
        m10made = r.exn;
        return r.status;
    case 4:
        f = swashm_export(m10inst, S("throw")).as.func;
        r = swashm_call(m10x2, f, &arg, 1, 0, 0);
        m10made = r.exn;
        return r.status==SWASHM_EXCEPTION ? swashm_throw(call, r.exn)
                                          : r.status;
    case 5:
        return swashm_throw(call, m10stale(m10made));
    }
    return SWASHM_OK;
}

// The tag of an exception and its one i32 argument, or -1.
static int m10arg(unsigned long long w, swashm_Tag *tag)
{
    swashm_Val v = typed(0);
    if (swashm_exntag(m10store, w)!=tag ||
        swashm_exnargs(m10store, w, &v, 1)!=1 || v.type!=SWASHM_I32) {
        return -1;
    }
    return v.as.i32;
}

static swashm_Val exnv(unsigned long long w)
{
    swashm_Val r = typed(SWASHM_EXNREF);
    r.as.ref = w;
    return r;
}

static void test_m10(void)
{
    swashm_Arena  r  = region(1<<20);
    swashm_Arena  r2 = region(1<<16);
    swashm_Store *s  = swashm_newstore(&r, 0);
    swashm_Store *s2 = swashm_newstore(&r2, 0);
    m10store = s;

    // Tags: no results, each its own identity
    swashm_Type      ti  = SWASHM_I32;
    swashm_Type      tx  = SWASHM_EXNREF;
    swashm_FuncType *fi  = swashm_newfunctype(s, &ti, 1, 0, 0);
    swashm_FuncType *fx  = swashm_newfunctype(s, &tx, 1, 0, 0);
    swashm_FuncType *fxx = swashm_newfunctype(s, &tx, 1, &tx, 1);
    EXPECT(fi && fx && fxx);
    m10tag   = swashm_newtag(s, fi);
    m10other = swashm_newtag(s, fi);
    swashm_Tag *tagx = swashm_newtag(s, fx);
    EXPECT(m10tag && m10other && m10tag!=m10other && tagx);
    EXPECT(!swashm_newtag(s, fxx) && !swashm_newtag(s2, fi));
    swashm_ExternType et = swashm_externtype(ext(SWASHM_EXTERN_TAG, m10tag));
    EXPECT(et.kind==SWASHM_EXTERN_TAG && et.sig.nparams==1);
    EXPECT(et.sig.params[0]==SWASHM_I32 && !et.sig.nresults);

    swashm_Val a = i32v(41);
    unsigned long long w = swashm_newexn(s, m10tag, &a, 1);
    EXPECT(w);
    if (!w) {
        printf("api: M10 swashm_newexn made nothing\n");
        return;
    }
    EXPECT(m10arg(w, m10tag) == 41);
    EXPECT(!swashm_newexn(s, m10tag, 0, 1) && !swashm_newexn(s, 0, &a, 1));
    EXPECT(!swashm_newexn(s, m10tag, &a, 0));
    EXPECT(!swashm_newexn(s2, m10tag, &a, 1));
    swashm_Val bad = typed(SWASHM_I64);
    EXPECT(!swashm_newexn(s, m10tag, &bad, 1));
    swashm_Val xv = exnv(w);
    unsigned long long wx = swashm_newexn(s, tagx, &xv, 1);
    swashm_Val got = typed(0);
    EXPECT(wx && wx!=w && swashm_exnargs(s, wx, &got, 1)==1);
    EXPECT(got.type==SWASHM_EXNREF && got.as.ref==w);
    xv.as.ref = m10stale(w);                // stale
    EXPECT(!swashm_newexn(s, tagx, &xv, 1));
    EXPECT(!swashm_exntag(s, m10stale(w)) && !swashm_exntag(s, 0));
    // A word means something only in its own store; s2 has made no
    // exception, so s's word names nothing there and is refused (where
    // s2 had one at that slot and generation, it would name that one).
    EXPECT(!swashm_exntag(s2, w) && !swashm_exntag(0, w));
    EXPECT(swashm_exnargs(s, m10stale(w), &got, 1) == -1);
    EXPECT(swashm_exnargs(s, w, 0, 0) == 1);

    // Words carry no store identity (swashm.h): another store's word
    // is checked in this store's heap, so here it names this store's
    // own exception, never s's (swashm_throw checks it the same way)
    {
        swashm_Arena  r3  = region(1<<16);
        swashm_Store *s3  = swashm_newstore(&r3, 0);
        swashm_Type   t3  = SWASHM_I32;
        swashm_Tag   *tg3 = swashm_newtag(s3,
                                swashm_newfunctype(s3, &t3, 1, 0, 0));
        swashm_Val    a3  = i32v(7);
        unsigned long long w3 = swashm_newexn(s3, tg3, &a3, 1);
        swashm_Val    g3  = typed(0);
        EXPECT(tg3 && w3==w);                   // both a fresh slot 0
        EXPECT(swashm_exntag(s3, w) == tg3);
        EXPECT(swashm_exnargs(s3, w, &g3, 1)==1 && g3.as.i32==7);
        EXPECT(m10arg(w, m10tag) == 41);        // s's is untouched
    }

    // Exnref globals and tables take live words of the store only
    swashm_ExternType gt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_EXNREF,
                                  0, 0, SWASHM_MUTABLE);
    swashm_Global *g = swashm_newglobal(s, &gt, exnv(w));
    EXPECT(g && swashm_globalget(g).as.ref==w);
    EXPECT(swashm_globalget(g).type == SWASHM_EXNREF);
    EXPECT(!swashm_newglobal(s, &gt, exnv(m10stale(w))));
    EXPECT(!swashm_newglobal(s2, &gt, exnv(w)));
    EXPECT(swashm_globalset(g, exnv(w & ~1ull)) == SWASHM_BADCALL);
    EXPECT(swashm_globalset(g, exnv(0))==SWASHM_OK &&
           !swashm_globalget(g).as.ref);
    gt.type = SWASHM_EXNREF | SWASHM_NONNULL;
    EXPECT(!swashm_newglobal(s, &gt, exnv(0)));
    swashm_Val nn = exnv(w);
    nn.type = gt.type;
    EXPECT(swashm_newglobal(s, &gt, nn) != 0);
    gt.type = SWASHM_NULLEXNREF;
    swashm_Val nv = exnv(w);
    nv.type = SWASHM_NULLEXNREF;
    EXPECT(!swashm_newglobal(s, &gt, nv));
    nv.as.ref = 0;
    EXPECT(swashm_newglobal(s, &gt, nv) != 0);

    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_EXNREF,
                                  1, 4, SWASHM_HASMAX);
    swashm_Table *t = swashm_newtable(s, &tt, exnv(w));
    EXPECT(t && swashm_tableget(t, 0).as.ref==w);
    EXPECT(!swashm_newtable(s, &tt, exnv(m10stale(w))));
    EXPECT(swashm_tableset(t, 0, exnv(m10stale(w))) == SWASHM_BADCALL);
    EXPECT(swashm_tableset(t, 0, exnv(wx)) == SWASHM_OK);
    EXPECT(swashm_tablegrow(t, 1, exnv(m10stale(w))) == -1);
    EXPECT(swashm_tablegrow(t, 1, exnv(w)) == 1);
    EXPECT(swashm_tableget(t, 1).as.ref == w);

    // A host function called directly throws; its exception comes back
    // in Result.exn
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 64<<10;
    xc.frames = 64;
    swashm_Exec *x = swashm_newexec(s, &xc);
    m10x2 = swashm_newexec(s, &xc);
    swashm_Func *h = swashm_newfunc(s, fi, m10host, 0);
    EXPECT(x && m10x2 && h);
    m10mode = 0;
    swashm_Result res = swashm_call(x, h, &a, 1, 0, 0);
    EXPECT(res.status==SWASHM_EXCEPTION && !res.resumable);
    EXPECT(res.exn==m10made && m10arg(res.exn, m10tag)==42);
    EXPECT(streq(res.message, "uncaught exception"));
    m10mode = 5;
    res = swashm_call(x, h, &a, 1, 0, 0);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST && !res.exn);
    EXPECT(streq(res.message, "host function threw an invalid exception"));

    #if SWASHM_API_EXEC
    // The module half
    swashm_Arena      scratch = {0, 0};
    swashm_LoadConfig lc;
    memset(&lc, 0, sizeof(lc));
    lc.features = SWASHM_F_V2;
    swashm_Str  in = {m10wasm, COUNT(m10wasm)};
    swashm_Load ld = swashm_load(&perm, scratch, in, &lc);
    EXPECT(ld.status == SWASHM_MALFORMED);
    ld = swashm_load(&perm, scratch, in, 0);
    EXPECT(ld.module);
    if (!ld.module) {
        printf("api: M10 module fails to load: %.*s\n",
               (int)ld.message.len, (char *)ld.message.data);
        return;
    }
    swashm_Module *m = ld.module;
    swashm_Port    p = swashm_importinfo(m, 1);
    EXPECT(p.type.kind==SWASHM_EXTERN_TAG && p.type.sig.nparams==1);
    EXPECT(p.type.sig.params[0]==SWASHM_I32 && streq(p.name, "t"));
    p = swashm_exportinfo(m, 0);
    EXPECT(p.type.kind==SWASHM_EXTERN_TAG && p.type.sig.nparams==1);
    EXPECT(streq(p.name, "e") && !p.type.sig.nresults);

    // Tags import by identical types
    swashm_Extern imp[2];
    imp[0] = ext(SWASHM_EXTERN_FUNC, h);
    imp[1] = ext(SWASHM_EXTERN_TAG, tagx);
    res = swashm_instantiate(x, m, imp, 2);
    EXPECT(res.status==SWASHM_LINKERR && res.import==1);
    EXPECT(streq(res.message, "incompatible import type"));
    imp[1] = ext(SWASHM_EXTERN_FUNC, h);
    res = swashm_instantiate(x, m, imp, 2);
    EXPECT(res.status==SWASHM_LINKERR && res.import==1);
    imp[1] = ext(SWASHM_EXTERN_TAG, m10tag);
    res = swashm_instantiate(x, m, imp, 2);
    EXPECT(res.status == SWASHM_OK);
    m10inst = res.instance;
    if (!m10inst) {
        return;
    }
    res = swashm_instantiate(x, m, imp, 2);
    EXPECT(res.status == SWASHM_OK);
    swashm_Tag *e  = swashm_export(m10inst, S("e")).as.tag;
    swashm_Tag *e2 = res.instance ? swashm_export(res.instance,
                                                  S("e")).as.tag : 0;
    EXPECT(e && e2 && e!=e2 && e!=m10tag);  // one per instance

    // A host exception caught by Wasm, or not
    swashm_Func *catchhost = exportfunc(m10inst, "catchhost");
    swashm_Val   v = typed(0);
    m10mode = 0;
    res = swashm_call(x, catchhost, &a, 1, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.as.i32==42 && !res.exn);
    m10mode = 2;
    res = swashm_call(x, catchhost, &a, 1, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.as.i32==-1);
    m10mode = 1;
    res = swashm_call(x, catchhost, &a, 1, &v, 1);
    EXPECT(res.status==SWASHM_EXCEPTION && res.exn==m10made);
    EXPECT(m10arg(res.exn, m10other) == 42);
    m10mode = 3;                            // a nested uncaught passes on
    res = swashm_call(x, catchhost, &a, 1, &v, 1);
    EXPECT(res.status==SWASHM_EXCEPTION && res.exn==m10made);
    EXPECT(m10arg(res.exn, e) == 42);
    m10mode = 4;                            // another exec's, rethrown
    res = swashm_call(x, catchhost, &a, 1, &v, 1);
    EXPECT(res.status==SWASHM_EXCEPTION && res.exn==m10made);
    EXPECT(m10arg(res.exn, e) == 42);
    m10mode = 5;
    res = swashm_call(x, catchhost, &a, 1, &v, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);

    // A rethrow at the host call that fuel can't pay goes on when resumed
    m10mode = 6;
    res = swashm_call(x, catchhost, &a, 1, &v, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    swashm_setfuel(x, SWASHM_FUELMAX);
    m10mode = 2;
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && v.as.i32==42);

    // Wasm's exceptions: identity kept through globals and tables
    res = swashm_call(x, exportfunc(m10inst, "throw"), &a, 1, 0, 0);
    EXPECT(res.status==SWASHM_EXCEPTION && m10arg(res.exn, e)==41);
    res = swashm_call(x, exportfunc(m10inst, "keep"), &a, 1, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Global     *mg = swashm_export(m10inst, S("g")).as.global;
    unsigned long long kw = mg ? swashm_globalget(mg).as.ref : 0;
    EXPECT(kw && m10arg(kw, e)==41);
    res = swashm_call(x, exportfunc(m10inst, "rethrow"), 0, 0, 0, 0);
    EXPECT(res.status==SWASHM_EXCEPTION && res.exn==kw);
    swashm_Table *mt = swashm_export(m10inst, S("tab")).as.table;
    EXPECT(mt && swashm_tableset(mt, 1, exnv(kw))==SWASHM_OK);
    EXPECT(swashm_tableset(mt, 1, exnv(m10stale(kw))) == SWASHM_BADCALL);
    swashm_Val one = i32v(1);
    res = swashm_call(x, exportfunc(m10inst, "tabrethrow"), &one, 1, 0, 0);
    EXPECT(res.status==SWASHM_EXCEPTION && res.exn==kw);
    swashm_Val zero = i32v(0);
    res = swashm_call(x, exportfunc(m10inst, "tabrethrow"), &zero, 1, 0, 0);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_NULLEXN);
    EXPECT(streq(res.message, "null exception reference"));
    swashm_Val in1 = exnv(kw);
    res = swashm_call(x, exportfunc(m10inst, "id"), &in1, 1, &v, 1);
    EXPECT(res.status==SWASHM_OK && v.type==SWASHM_EXNREF && v.as.ref==kw);
    in1.as.ref = m10stale(kw);
    res = swashm_call(x, exportfunc(m10inst, "id"), &in1, 1, &v, 1);
    EXPECT(res.status == SWASHM_BADCALL);
    #endif
}

#if SWASHM_API_EXEC
// M10 with GC off and on: local.tee of a nullexnref local's value to an
// exnref local gives null, not what the operand's slot held before: an
// i32, or the word of a dropped exception. tee.wat:
//   (tag $t (param i32))
//   (func $sink (param i32))
//   (func $drop (param exnref))
//   (func $make (result exnref)
//     (block $c (result i32 exnref)
//       (try_table (catch_ref $t $c) (throw $t (i32.const 42)))
//       (unreachable))
//     (return))
// and these, with locals $n nullexnref, $e exnref and, in the last,
// $z i32:
//   (func (export "isnull") (result i32)
//     (call $sink (i32.const 7))
//     (ref.is_null (local.tee $e (local.get $n))))
//   (func (export "rethrow")
//     (call $drop (call $make))
//     (throw_ref (local.tee $e (local.get $n))))
//   (func (export "valid") (result i32)
//     (call $sink (i32.const 7))
//     (block $null
//       (throw_ref (br_on_null $null (local.tee $e (local.get $n)))))
//     (i32.const 1))
//   (func (export "retyped") (result exnref)
//     (call $drop (call $make))
//     (br_if 0 (local.get $n) (local.get $z))   ;; an exnref from here
//     (local.tee $e))
static unsigned char m10teewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x19, 0x06, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x69, 0x00, 0x60, 0x00, 0x01, 0x69, 0x60,
    0x00, 0x02, 0x7f, 0x69, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x03,
    0x08, 0x07, 0x00, 0x01, 0x02, 0x04, 0x05, 0x04, 0x02, 0x0d, 0x03, 0x01,
    0x00, 0x00, 0x07, 0x26, 0x04, 0x06, 0x69, 0x73, 0x6e, 0x75, 0x6c, 0x6c,
    0x00, 0x03, 0x07, 0x72, 0x65, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x04,
    0x05, 0x76, 0x61, 0x6c, 0x69, 0x64, 0x00, 0x05, 0x07, 0x72, 0x65, 0x74,
    0x79, 0x70, 0x65, 0x64, 0x00, 0x06, 0x0a, 0x66, 0x07, 0x02, 0x00, 0x0b,
    0x02, 0x00, 0x0b, 0x12, 0x00, 0x02, 0x03, 0x1f, 0x40, 0x01, 0x01, 0x00,
    0x00, 0x41, 0x2a, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x0f, 0x0b, 0x0f, 0x02,
    0x01, 0x74, 0x01, 0x69, 0x41, 0x07, 0x10, 0x00, 0x20, 0x00, 0x22, 0x01,
    0xd1, 0x0b, 0x0f, 0x02, 0x01, 0x74, 0x01, 0x69, 0x10, 0x02, 0x10, 0x01,
    0x20, 0x00, 0x22, 0x01, 0x0a, 0x0b, 0x16, 0x02, 0x01, 0x74, 0x01, 0x69,
    0x41, 0x07, 0x10, 0x00, 0x02, 0x40, 0x20, 0x00, 0x22, 0x01, 0xd5, 0x00,
    0x0a, 0x0b, 0x41, 0x01, 0x0b, 0x14, 0x03, 0x01, 0x74, 0x01, 0x69, 0x01,
    0x7f, 0x10, 0x02, 0x10, 0x01, 0x20, 0x00, 0x20, 0x02, 0x0d, 0x00, 0x22,
    0x01, 0x0b,
};

static void test_m10tee(void)
{
    for (int gc = 0; gc < 2; gc++) {
        unsigned       f = gc ? SWASHM_F_V3 : SWASHM_F_V3 & ~SWASHM_F_GC;
        swashm_Module *m = loadf(m10teewasm, COUNT(m10teewasm), f);
        if (!m) {
            return;
        }
        swashm_ExecConfig xc;
        memset(&xc, 0, sizeof(xc));
        xc.stack  = 64<<10;
        xc.frames = 64;
        swashm_Arena  r = region(1<<18);
        swashm_Store *s = swashm_newstore(&r, 0);
        swashm_Exec  *x = swashm_newexec(s, &xc);
        EXPECT(s && x);
        if (!x) {
            return;
        }
        swashm_Result res = swashm_instantiate(x, m, 0, 0);
        EXPECT(res.status == SWASHM_OK);
        swashm_Instance *inst = res.instance;
        if (!inst) {
            return;
        }
        swashm_Val v = typed(0);
        res = swashm_call(x, exportfunc(inst, "isnull"), 0, 0, &v, 1);
        EXPECT(res.status==SWASHM_OK && v.as.i32==1);
        res = swashm_call(x, exportfunc(inst, "rethrow"), 0, 0, 0, 0);
        EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_NULLEXN);
        res = swashm_call(x, exportfunc(inst, "valid"), 0, 0, &v, 1);
        EXPECT(res.status==SWASHM_OK && v.as.i32==1);
        res = swashm_call(x, exportfunc(inst, "retyped"), 0, 0, &v, 1);
        EXPECT(res.status==SWASHM_OK && v.type==SWASHM_EXNREF && !v.as.ref);
    }
}

// A throw's search for its handler (§11.7) is paid as it goes, so fuel
// and interrupts can stop it anywhere, and it goes on from there.
// search.wat, whose f calls $deep n + 1 frames deep, where it throws x or
// calls h, which may; $t's clause in f returns x + 1000:
//   (import "env" "h" (func $h (param i32)))
//   (import "env" "t" (tag $t (param i32)))
//   (tag $u (param i32))
//   (func $deep (param $n i32) (param $x i32) (param $host i32)
//     (try_table (try_table (try_table
//       (try_table (catch_all 0) (try_table (nop)))
//       (if (local.get $n)
//         (then
//           (call $deep (i32.sub (local.get $n) (i32.const 1))
//                       (local.get $x) (local.get $host)))
//         (else
//           (if (local.get $host) (then (call $h (local.get $x))))
//           (throw $t (local.get $x))))))))
//   (func $id (param i32) (result i32) (local.get 0))
//   (func (export "f") (param $n i32) (param $x i32) (param $host i32)
//         (result i32)
//     (block $c (result i32)
//       (drop
//         (block $d (result i32)
//           (try_table (catch $u $d) (catch $t $c)
//             (call $deep (local.get $n) (local.get $x) (local.get $host)))
//           (return (i32.const -1))))
//       (return (i32.const -2)))
//     (i32.add (call $id) (i32.const 1000)))
static unsigned char searchwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x17, 0x04, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x03, 0x7f, 0x7f, 0x7f, 0x00, 0x60, 0x01, 0x7f,
    0x01, 0x7f, 0x60, 0x03, 0x7f, 0x7f, 0x7f, 0x01, 0x7f, 0x02, 0x12, 0x02,
    0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76,
    0x01, 0x74, 0x04, 0x00, 0x00, 0x03, 0x04, 0x03, 0x01, 0x02, 0x03, 0x0d,
    0x03, 0x01, 0x00, 0x00, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x03, 0x0a,
    0x66, 0x03, 0x37, 0x00, 0x1f, 0x40, 0x00, 0x1f, 0x40, 0x00, 0x1f, 0x40,
    0x00, 0x1f, 0x40, 0x01, 0x02, 0x00, 0x1f, 0x40, 0x00, 0x01, 0x0b, 0x0b,
    0x20, 0x00, 0x04, 0x40, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x20, 0x01, 0x20,
    0x02, 0x10, 0x01, 0x05, 0x20, 0x02, 0x04, 0x40, 0x20, 0x01, 0x10, 0x00,
    0x0b, 0x20, 0x01, 0x08, 0x00, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x04, 0x00,
    0x20, 0x00, 0x0b, 0x27, 0x00, 0x02, 0x7f, 0x02, 0x7f, 0x1f, 0x40, 0x02,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02,
    0x10, 0x01, 0x0b, 0x41, 0x7f, 0x0f, 0x0b, 0x1a, 0x41, 0x7e, 0x0f, 0x0b,
    0x10, 0x02, 0x41, 0xe8, 0x07, 0x6a, 0x0b,
};

// f(n)'s fuel: XS_RUN up to the throw, XS_SEARCH for its search, and then
// XS_LAND and XS_ID. When h throws instead, XS_HOST more, all before
enum {
    XS_FRAME = 6,                   // a $deep: two closed try_tables, three
                                    //   without clauses, the frame
    XS_LAST  = 2,                   // f: $u's clause, then $t's
    XS_LAND  = 3,                   // the landing, up to f's return
    XS_ID    = 1,                   // $id
    XS_HOST  = 2,                   // h's call, prepaid with what follows
};
#define XS_RUN(n)    (9*(n) + 13)
#define XS_SEARCH(n) (XS_FRAME*((n) + 1) + XS_LAST)
#define XS_CATCH(n)  (XS_SEARCH(n) + XS_LAND)
#define XS_TOTAL(n)  (XS_RUN(n) + XS_CATCH(n) + XS_ID)

enum {
    XS_THROW,                       // h throws $t
    XS_INTR,                        // requests an interrupt, then throws
    XS_PASS,                        // calls f, and passes on its status
    XS_SWALLOW,                     // calls f, and returns OK
    XS_NEST,                        //   which calls h, for XS_INTR
};

static struct {
    swashm_Store *s;
    swashm_Tag   *tag;
    swashm_Func  *f;
    swashm_Val    out;              // f's result
    int           mode;             // h's
    int           calls;            // of h
    int           n;                // f's argument in h's nested call
    swashm_Result nested;           // that call's outcome
    long long     fuel;             // and the exec's fuel after it
    int           nevents;          // the debug hook's
    int           events[64];
    long long     needs[64];
    long long     fuels[64];        // what it saw left
    int           abort;            // the call at this kind of event, or 0
    int           refill;           // at OUTOFFUEL: set the fuel to need
    long long     add;              //   and this, which may be negative
    int           interrupt;        // the event to request one at, or 0
} xs;

static int xshost(swashm_Call *call)
{
    swashm_Val args[3] = {i32v(xs.n), i32v(3), i32v(0)};
    swashm_Val v       = i32v((int)(unsigned)call->slots[0]);
    xs.calls++;
    if (xs.mode == XS_NEST) {
        xs.mode = XS_INTR;
        args[2] = i32v(1);
    } else if (xs.mode==XS_THROW || xs.mode==XS_INTR) {
        if (xs.mode == XS_INTR) {
            swashm_interrupt(call->exec);
        }
        return swashm_throw(call, swashm_newexn(xs.s, xs.tag, &v, 1));
    }
    xs.nested = swashm_call(call->exec, xs.f, args, 3, &v, 1);
    xs.fuel   = swashm_fuel(call->exec);
    return xs.mode==XS_PASS ? xs.nested.status : SWASHM_OK;
}

static int xshook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (xs.nevents < 64) {
        xs.events[xs.nevents] = e->event;
        xs.needs[xs.nevents]  = e->need;
        xs.fuels[xs.nevents]  = swashm_fuel(e->exec);
    }
    xs.nevents++;
    if (e->event==SWASHM_EV_OUTOFFUEL && xs.refill) {
        swashm_setfuel(e->exec, e->need + xs.add);
    }
    if (xs.nevents == xs.interrupt) {
        swashm_interrupt(e->exec);
    }
    return e->event==xs.abort ? SWASHM_DEBUG_ABORT : SWASHM_DEBUG_CONTINUE;
}

static void xsreset(int mode)
{
    xs.mode      = mode;
    xs.calls     = 0;
    xs.nevents   = 0;
    xs.abort     = 0;
    xs.refill    = 0;
    xs.add       = 0;
    xs.interrupt = 0;
}

// f(n, 7, host) on fuel units.
static swashm_Result xscall(swashm_Exec *x, int n, int host, long long fuel)
{
    swashm_Val args[3] = {i32v(n), i32v(7), i32v(host)};
    xs.out = i32v(0);
    swashm_setfuel(x, fuel);
    return swashm_call(x, xs.f, args, 3, &xs.out, 1);
}

// f returned the exception's x + 1000, with left units left.
static int xslanded(swashm_Exec *x, swashm_Result r, long long left)
{
    return r.status==SWASHM_OK && xs.out.as.i32==1007 && swashm_fuel(x)==left;
}

// How many of the hook's events were of this kind.
static int xscount(int event)
{
    int r = 0;
    for (int i = 0; i<xs.nevents && i<64; i++) {
        r += xs.events[i] == event;
    }
    return r;
}

// The need of f(n)'s stop if it has k units, too few, at its throw, and
// what it has left there: before each frame the fuel must cover the
// frames so far, and it goes to them first. The landing's charge is paid
// whole or not at all, so what is left there counts toward its need.
static long long xsneed(int n, long long k, long long *left)
{
    long long work = 0;
    *left = 0;
    for (int i = 0; i <= n+1; i++) {
        if (work > k) {
            return work - k;
        }
        work += i<=n ? XS_FRAME : XS_LAST;
    }
    if (k >= work+XS_LAND) {
        return XS_ID;                       // it landed
    }
    *left = k>work ? k-work : 0;
    return work + XS_LAND - (k - *left);
}

// f(n, 7, 0) on budget units, in grants of q, or what a stop lacks when
// that is more, until it ends or the budget does.
static swashm_Result xssliced(swashm_Exec *x, int n, long long q,
                              long long budget)
{
    long long     more = q<budget ? q : budget;
    long long     left = budget - more;
    swashm_Result r    = xscall(x, n, 0, more);
    while (r.status==SWASHM_OUTOFFUEL && r.resumable && left) {
        long long fuel = swashm_fuel(x);
        EXPECT(r.need > fuel);
        more  = r.need-fuel>q ? r.need-fuel : q;
        more  = more<left ? more : left;
        left -= more;
        swashm_setfuel(x, fuel + more);
        r = swashm_resume(x);
    }
    return r;
}

static void test_search(void)
{
    swashm_Module    *m = LOAD(searchwasm);
    swashm_Arena      r = region(1<<18);
    swashm_Store     *s = swashm_newstore(&r, 0);
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 16<<10;
    xc.frames = 64;
    swashm_Exec *x = swashm_newexec(s, &xc);
    xc.slice = 16;
    swashm_Exec     *x16 = swashm_newexec(s, &xc);
    swashm_Type      ti  = SWASHM_I32;
    swashm_FuncType *t   = swashm_newfunctype(s, &ti, 1, 0, 0);
    memset(&xs, 0, sizeof(xs));
    xs.s   = s;
    xs.tag = swashm_newtag(s, t);
    swashm_Extern imports[2];
    imports[0] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, t, xshost, 0));
    imports[1] = ext(SWASHM_EXTERN_TAG, xs.tag);
    swashm_Result res = swashm_instantiate(x, m, imports, 2);
    EXPECT(m && x16 && res.status==SWASHM_OK && res.instance);
    if (!x16 || !res.instance) {
        return;
    }
    xs.f = exportfunc(res.instance, "f");

    // The schedule. With less, a call stops with need exactly what is
    // still unpaid, and with its fuel brought to just that, each time, it
    // lands, having spent the same in all
    long long left;
    for (int n = 0; n <= 4; n += 2) {
        res = xscall(x, n, 0, 1000);
        EXPECT(xslanded(x, res, 1000-XS_TOTAL(n)));
        for (long long k = 0; k < XS_TOTAL(n)-XS_RUN(n); k++) {
            long long need = xsneed(n, k, &left);
            long long used = XS_RUN(n) + k;
            res = xscall(x, n, 0, used);
            EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
            EXPECT(res.need==need && swashm_fuel(x)==left);
            used -= left;
            for (int i = 0; res.status==SWASHM_OUTOFFUEL && i<16; i++) {
                swashm_setfuel(x, res.need);
                used += res.need;
                res   = swashm_resume(x);
                used -= swashm_fuel(x);
            }
            EXPECT(xslanded(x, res, 0) && used==XS_TOTAL(n));
        }
    }

    // In grants of any size: the same outcome as from one grant, also
    // where the budget ends, in the search or after it
    for (long long q = 1; q <= XS_TOTAL(4)+1; q++) {
        res = xssliced(x, 4, q, XS_TOTAL(4));
        EXPECT(xslanded(x, res, 0));
    }
    for (long long q = 1; q <= 8; q++) {
        for (long long k = 0; k < XS_TOTAL(2)-XS_RUN(2); k++) {
            long long need = xsneed(2, k, &left);
            res = xssliced(x, 2, q, XS_RUN(2)+k);
            EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
            EXPECT(res.need==need && swashm_fuel(x)==left);
            swashm_abandon(x);
        }
    }

    // A search given up halfway leaves nothing to the next call, though
    // its throw has the same frame
    res = xscall(x, 4, 0, XS_RUN(4)+XS_FRAME);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    swashm_abandon(x);
    EXPECT(xslanded(x, xscall(x, 4, 0, 1000), 1000-XS_TOTAL(4)));

    // An interrupt that finds the call suspended in a search stops the
    // resume before it searches or spends anything, then not again
    res = xscall(x, 4, 0, XS_RUN(4)+XS_FRAME);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.need==XS_FRAME);
    swashm_interrupt(x);
    swashm_setfuel(x, 1000);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
    EXPECT(swashm_fuel(x) == 1000);
    res = swashm_resume(x);
    EXPECT(xslanded(x, res, 1000 + XS_RUN(4)+XS_FRAME - XS_TOTAL(4)));

    // The debug hook sees every stop's OUTOFFUEL before it, with the
    // stop's need and balance, and the throw once, when its search is done
    swashm_debughook(x, xshook, 0);
    for (long long k = 0; k < XS_TOTAL(4)-XS_RUN(4); k++) {
        int       stops = 0;
        long long paid  = k;                // since the throw
        xsreset(XS_THROW);
        res = xscall(x, 4, 0, XS_RUN(4)+k);
        while (res.status==SWASHM_OUTOFFUEL && stops<16) {
            int last = xs.nevents - 1;
            EXPECT(last>=0 && xs.events[last]==SWASHM_EV_OUTOFFUEL);
            EXPECT(last>=0 && xs.needs[last]==res.need);
            EXPECT(last>=0 && xs.fuels[last]==swashm_fuel(x));
            stops++;
            paid += res.need - swashm_fuel(x);
            EXPECT(xscount(SWASHM_EV_OUTOFFUEL) == stops);
            EXPECT(xscount(SWASHM_EV_THROW) == (paid>XS_SEARCH(4)));
            swashm_setfuel(x, res.need);
            res = swashm_resume(x);
        }
        EXPECT(xslanded(x, res, 0));
        EXPECT(xs.nevents==stops+1 && xscount(SWASHM_EV_THROW)==1);
    }

    // At the THROW it sees the search paid, however the fuel came, and
    // so it is if it aborts the call there
    for (long long q = 1; q <= 2*XS_TOTAL(4); q++) {
        long long given = q;
        xsreset(XS_THROW);
        res = xscall(x, 4, 0, q);
        while (res.status==SWASHM_OUTOFFUEL && !xscount(SWASHM_EV_THROW)) {
            long long more = res.need - swashm_fuel(x);
            more   = more>q ? more : q;
            given += more;
            swashm_setfuel(x, swashm_fuel(x) + more);
            res = swashm_resume(x);
        }
        int       at    = 0;
        long long spare = given - XS_RUN(4) - XS_SEARCH(4);
        while (at<xs.nevents && at<64 && xs.events[at]!=SWASHM_EV_THROW) {
            at++;
        }
        EXPECT(at<xs.nevents && at<64);
        EXPECT(at<64 && xs.fuels[at]==(spare>0 ? spare : 0));
        swashm_abandon(x);
    }
    xsreset(XS_THROW);
    xs.abort = SWASHM_EV_THROW;
    res = xscall(x, 4, 0, 1000);
    EXPECT(res.status==SWASHM_INTERRUPTED && !res.resumable);
    EXPECT(swashm_fuel(x) == 1000-XS_RUN(4)-XS_SEARCH(4));

    // Likewise if it aborts where the fuel runs out, in the search or at
    // the landing, and nothing is left to the next call
    for (long long k = 0; k < XS_CATCH(4); k++) {
        xsneed(4, k, &left);
        xsreset(XS_THROW);
        xs.abort = SWASHM_EV_OUTOFFUEL;
        res = xscall(x, 4, 0, XS_RUN(4)+k);
        EXPECT(res.status==SWASHM_INTERRUPTED && !res.resumable);
        EXPECT(xscount(SWASHM_EV_OUTOFFUEL)==1 && swashm_fuel(x)==left);
    }
    xsreset(XS_THROW);
    EXPECT(xslanded(x, xscall(x, 4, 0, 1000), 1000-XS_TOTAL(4)));

    // Fuel that it adds pays as the host's would. With exactly need the
    // call never stops, though it runs short for each $deep, for f and
    // the landing, and for $id; one unit less, and it stops there
    xsreset(XS_THROW);
    xs.refill = 1;
    res = xscall(x, 4, 0, XS_RUN(4));
    EXPECT(xslanded(x, res, 0));
    EXPECT(xs.nevents==5+1+1+1 && xscount(SWASHM_EV_THROW)==1);
    EXPECT(xs.events[5]==SWASHM_EV_THROW && xs.fuels[5]==0);
    xsreset(XS_THROW);
    xs.refill = 1;
    xs.add    = -1;
    res = xscall(x, 4, 0, XS_RUN(4));
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(res.need==XS_FRAME && swashm_fuel(x)==XS_FRAME-1);
    xs.add = 0;
    swashm_setfuel(x, res.need);
    EXPECT(xslanded(x, swashm_resume(x), 0));

    // An interrupt in the middle of a search, here from the hook, stops
    // it before the next frame, whatever fuel there is: only the frames
    // up to there are paid, and nobody has heard of the throw yet
    for (int k = 0; k < 9; k++) {
        xsreset(XS_THROW);
        xs.refill    = 1;
        xs.add       = 1000;
        xs.interrupt = 1;
        res = xscall(x, 8, 0, XS_RUN(8)+XS_FRAME*k);
        EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
        EXPECT(swashm_fuel(x) == 1000);
        EXPECT(xs.nevents==1 && xs.events[0]==SWASHM_EV_OUTOFFUEL);
        res = swashm_resume(x);
        EXPECT(xslanded(x, res, 1000 + XS_RUN(8)+XS_FRAME*(k+1) -
                                XS_TOTAL(8)));
        EXPECT(xs.nevents==2 && xs.events[1]==SWASHM_EV_THROW);
    }

    // A host function's throw costs the same and stops as often, unless
    // the hook adds what is missing. The function isn't run again
    xsreset(XS_THROW);
    swashm_debughook(x, 0, 0);
    res = xscall(x, 4, 1, 1000);
    EXPECT(xslanded(x, res, 1000-XS_HOST-XS_TOTAL(4)));
    for (long long k = 0; k < XS_CATCH(4); k++) {
        long long need = xsneed(4, k, &left);
        xsreset(XS_THROW);
        res = xscall(x, 4, 1, XS_RUN(4)+XS_HOST+k);
        long long used = XS_RUN(4)+XS_HOST+k - left;
        EXPECT(res.need==need && swashm_fuel(x)==left);
        for (int i = 0; res.status==SWASHM_OUTOFFUEL && i<16; i++) {
            EXPECT(res.resumable && xs.calls==1);
            swashm_setfuel(x, res.need);
            used += res.need;
            res   = swashm_resume(x);
            used -= swashm_fuel(x);
        }
        EXPECT(xslanded(x, res, 0) && used==XS_HOST+XS_TOTAL(4));
        EXPECT(xs.calls == 1);
    }
    swashm_debughook(x, xshook, 0);
    xsreset(XS_THROW);
    xs.refill = 1;
    res = xscall(x, 4, 1, XS_RUN(4)+XS_HOST);
    EXPECT(xslanded(x, res, 0) && xs.calls==1);
    EXPECT(xs.nevents==5+1+1+1 && xscount(SWASHM_EV_THROW)==1);
    EXPECT(xs.events[5]==SWASHM_EV_THROW && xs.fuels[5]==0);
    xsreset(XS_THROW);
    res = xscall(x, 4, 1, 1000);
    EXPECT(xslanded(x, res, 1000-XS_HOST-XS_TOTAL(4)) && xs.nevents==1);
    EXPECT(xs.fuels[0] == 1000-XS_HOST-XS_RUN(4)-XS_SEARCH(4));
    swashm_debughook(x, 0, 0);

    // With an interrupt pending, it stops before it searches anything
    xsreset(XS_INTR);
    res = xscall(x, 8, 1, 1000);
    EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
    EXPECT(swashm_fuel(x) == 1000-XS_HOST-XS_RUN(8));
    res = swashm_resume(x);
    EXPECT(xslanded(x, res, 1000-XS_HOST-XS_TOTAL(8)) && xs.calls==1);

    // In a nested call, which can't resume, it goes on to the catch, and
    // the call ends at the next charge, $id's; but only for about a slice:
    // a longer search ends it
    for (int i = 0; i < 2; i++) {
        swashm_Exec *y     = i ? x16 : x;
        long long    above = XS_HOST + XS_RUN(0);
        long long    paid  = XS_HOST + XS_RUN(8) + (i ? 3*XS_FRAME
                                                      : XS_CATCH(8));
        xsreset(XS_NEST);
        xs.n = 8;
        res  = xscall(y, 0, 1, 1000);
        EXPECT(xs.nested.status==SWASHM_INTERRUPTED && xs.calls==2);
        EXPECT(!xs.nested.resumable && xs.fuel==1000-above-paid);
        EXPECT(xslanded(y, res, xs.fuel-XS_CATCH(0)-XS_ID));
    }
    xsreset(XS_THROW);
    res = xscall(x16, 8, 1, 1000);
    EXPECT(xslanded(x16, res, 1000-XS_HOST-XS_TOTAL(8)));

    // A nested call's throw pays the same. Its stop is final, so if the
    // host function passes it on, the resume runs all of that call again,
    // and needs what it cost, too, and if it doesn't, its caller goes on
    // with what is left, nothing. The resume first pays for what was
    // searched, and wasn't paid
    long long above = XS_RUN(0) + XS_HOST;
    long long after = XS_CATCH(0) + XS_ID;
    xs.n = 4;
    for (long long k = 0; k < XS_CATCH(4); k++) {
        long long need = xsneed(4, k, &left);
        long long owed = XS_SEARCH(4) - k;
        owed = owed<0 ? 0 : owed<need ? owed : need;
        xsreset(XS_PASS);
        res = xscall(x, 0, 1, above + XS_RUN(4)+k);
        EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
        EXPECT(res.need == need + XS_RUN(4)+k-left + owed);
        EXPECT(swashm_fuel(x)==left && xs.calls==1);
        EXPECT(xs.nested.status==SWASHM_OUTOFFUEL && !xs.nested.resumable);
        EXPECT(xs.nested.need==need && xs.fuel==left);
        swashm_setfuel(x, 1000);
        res = swashm_resume(x);
        EXPECT(xs.nested.status==SWASHM_OK && xs.calls==2);
        EXPECT(xs.fuel == 1000-owed-XS_TOTAL(4));
        EXPECT(xslanded(x, res, xs.fuel-after));
    }
    xsreset(XS_SWALLOW);
    res = xscall(x, 0, 1, above + XS_RUN(4)+XS_FRAME);
    EXPECT(xs.nested.status==SWASHM_OUTOFFUEL && xs.fuel==0);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(res.need==2*XS_FRAME && xs.calls==1);    // its own frame, too
    swashm_setfuel(x, 1000);
    EXPECT(xslanded(x, swashm_resume(x), 1000-XS_FRAME-after));
    EXPECT(xs.calls == 1);
}

// A host function's throw stops where the fuel runs out or an interrupt is
// pending, like Wasm's own, and the resume goes on with it: the function,
// which has returned, isn't called again. rethrow.wat, where h throws or
// passes on what "throw" does, how frames below f, in f itself (-2), or by
// a tail call (-1), and f returns x or, for $g, 2x + 1000:
//   (type $s (struct (field i32)))
//   (import "env" "h" (func $h (param i32)))
//   (import "env" "t" (tag $t (param i32)))
//   (tag $g (param i32 (ref $s)))
//   (func $deep (param $n i32) (param $x i32)
//     (if (local.get $n)
//       (then
//         (call $deep (i32.sub (local.get $n) (i32.const 1)) (local.get $x)))
//       (else (call $h (local.get $x)))))
//   (func $tail (param i32) (return_call $h (local.get 0)))
//   (func (export "throw") (param $x i32)
//     (throw $g (local.get $x)
//       (struct.new $s (i32.add (local.get $x) (i32.const 1000)))))
//   (func (export "bare") (param i32) (call $h (local.get 0)))
//   (func (export "f") (param $x i32) (param $how i32) (result i32)
//     (block $c (result i32)
//       (block $d (result i32 (ref $s))
//         (try_table (catch $t $c) (catch $g $d)
//           (if (i32.ge_s (local.get $how) (i32.const 0))
//             (then (call $deep (local.get $how) (local.get $x)))
//             (else
//               (if (i32.eq (local.get $how) (i32.const -1))
//                 (then (call $tail (local.get $x)))
//                 (else (call $h (local.get $x)))))))
//         (return (i32.const -1)))
//       (i32.add (struct.get $s 0))))
//   (func (export "loop") (param $n i32) (result i32) (local $sum i32)
//     (loop $l
//       (block $c (result i32)
//         (try_table (catch $t $c) (call $h (local.get $n)))
//         (return (i32.const -1)))
//       (local.set $sum (i32.add (local.get $sum)))
//       (br_if $l
//         (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
//     (local.get $sum))
//   (func (export "churn") (param $n i32)
//     (loop $l
//       (drop (struct.new $s (local.get $n)))
//       (block $c (result exnref)
//         (try_table (catch_all_ref $c) (throw $t (local.get $n)))
//         (unreachable))
//       (drop)
//       (br_if $l
//         (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
static unsigned char rethrowwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x25, 0x07, 0x5f,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x02, 0x7f, 0x64, 0x00,
    0x00, 0x60, 0x02, 0x7f, 0x7f, 0x00, 0x60, 0x02, 0x7f, 0x7f, 0x01, 0x7f,
    0x60, 0x00, 0x02, 0x7f, 0x64, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x02,
    0x12, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x01, 0x03, 0x65,
    0x6e, 0x76, 0x01, 0x74, 0x04, 0x00, 0x01, 0x03, 0x08, 0x07, 0x03, 0x01,
    0x01, 0x01, 0x04, 0x06, 0x01, 0x0d, 0x03, 0x01, 0x00, 0x02, 0x07, 0x23,
    0x05, 0x05, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x03, 0x04, 0x62, 0x61,
    0x72, 0x65, 0x00, 0x04, 0x01, 0x66, 0x00, 0x05, 0x04, 0x6c, 0x6f, 0x6f,
    0x70, 0x00, 0x06, 0x05, 0x63, 0x68, 0x75, 0x72, 0x6e, 0x00, 0x07, 0x0a,
    0xbd, 0x01, 0x07, 0x15, 0x00, 0x20, 0x00, 0x04, 0x40, 0x20, 0x00, 0x41,
    0x01, 0x6b, 0x20, 0x01, 0x10, 0x01, 0x05, 0x20, 0x01, 0x10, 0x00, 0x0b,
    0x0b, 0x06, 0x00, 0x20, 0x00, 0x12, 0x00, 0x0b, 0x0f, 0x00, 0x20, 0x00,
    0x20, 0x00, 0x41, 0xe8, 0x07, 0x6a, 0xfb, 0x00, 0x00, 0x08, 0x01, 0x0b,
    0x06, 0x00, 0x20, 0x00, 0x10, 0x00, 0x0b, 0x3a, 0x00, 0x02, 0x7f, 0x02,
    0x05, 0x1f, 0x40, 0x02, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x20, 0x01,
    0x41, 0x00, 0x4e, 0x04, 0x40, 0x20, 0x01, 0x20, 0x00, 0x10, 0x01, 0x05,
    0x20, 0x01, 0x41, 0x7f, 0x46, 0x04, 0x40, 0x20, 0x00, 0x10, 0x02, 0x05,
    0x20, 0x00, 0x10, 0x00, 0x0b, 0x0b, 0x0b, 0x41, 0x7f, 0x0f, 0x0b, 0xfb,
    0x02, 0x00, 0x00, 0x6a, 0x0b, 0x0b, 0x28, 0x01, 0x01, 0x7f, 0x03, 0x40,
    0x02, 0x7f, 0x1f, 0x40, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x10, 0x00,
    0x0b, 0x41, 0x7f, 0x0f, 0x0b, 0x20, 0x01, 0x6a, 0x21, 0x01, 0x20, 0x00,
    0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x20, 0x01, 0x0b, 0x23,
    0x00, 0x03, 0x40, 0x20, 0x00, 0xfb, 0x00, 0x00, 0x1a, 0x02, 0x69, 0x1f,
    0x40, 0x01, 0x03, 0x00, 0x20, 0x00, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x1a,
    0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x00,
    0x6a, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x10, 0x03, 0x00, 0x01, 0x68,
    0x01, 0x04, 0x64, 0x65, 0x65, 0x70, 0x02, 0x04, 0x74, 0x61, 0x69, 0x6c,
    0x02, 0x27, 0x05, 0x01, 0x02, 0x00, 0x01, 0x6e, 0x01, 0x01, 0x78, 0x03,
    0x01, 0x00, 0x01, 0x78, 0x05, 0x02, 0x00, 0x01, 0x78, 0x01, 0x03, 0x68,
    0x6f, 0x77, 0x06, 0x02, 0x00, 0x01, 0x6e, 0x01, 0x03, 0x73, 0x75, 0x6d,
    0x07, 0x01, 0x00, 0x01, 0x6e, 0x03, 0x19, 0x03, 0x05, 0x02, 0x00, 0x01,
    0x63, 0x01, 0x01, 0x64, 0x06, 0x02, 0x00, 0x01, 0x6c, 0x01, 0x01, 0x63,
    0x07, 0x02, 0x00, 0x01, 0x6c, 0x01, 0x01, 0x63, 0x04, 0x04, 0x01, 0x00,
    0x01, 0x73, 0x0b, 0x07, 0x02, 0x00, 0x01, 0x74, 0x01, 0x01, 0x67,
};

enum {
    RT_NEW,                         // h throws a new exception of $t
    RT_PASS,                        // calls "throw", passes on its status
    RT_SIDE,                        //   on another exec, by swashm_throw
    RT_OVER,                        // calls "throw", throws one of $t instead
};

static struct {
    swashm_Store      *s;
    swashm_Exec       *side;
    swashm_Tag        *tag;
    swashm_Func       *inner;       // "throw"
    swashm_Func       *churn;
    int                mode;
    int                interrupt;   // also request one before throwing
    int                rivals;      // collect both heaps at each stop
    int                calls;       // of h
    unsigned long long exn;         // the last that h threw, or for
                                    //   RT_OVER the nested call's
    int                stops;       // once h had returned
    long long          used;        // by the call and its resumes
} rt;

static int rthost(swashm_Call *call)
{
    swashm_Val x = i32v((int)(unsigned)call->slots[0]);
    rt.calls++;
    if (rt.interrupt) {
        swashm_interrupt(call->exec);
    }
    if (rt.mode == RT_NEW) {
        rt.exn = swashm_newexn(rt.s, rt.tag, &x, 1);
        return swashm_throw(call, rt.exn);
    }
    swashm_Exec  *y = rt.mode==RT_SIDE ? rt.side : call->exec;
    swashm_Result r = swashm_call(y, rt.inner, &x, 1, 0, 0);
    rt.exn = r.exn;
    if (rt.mode == RT_OVER) {
        return swashm_throw(call, swashm_newexn(rt.s, rt.tag, &x, 1));
    }
    return rt.mode==RT_SIDE && r.exn ? swashm_throw(call, r.exn) : r.status;
}

// Have both heaps collected, by Wasm on the other exec, whose throws and
// structs pass their thresholds, and by its call, for the host's garbage.
static void rtcollect(void)
{
    swashm_Val n = i32v(5000);
    for (int i = 0; i < 3000; i++) {
        EXPECT(swashm_newexn(rt.s, rt.tag, &n, 1) != 0);
    }
    swashm_setfuel(rt.side, SWASHM_FUELMAX);
    EXPECT(swashm_call(rt.side, rt.churn, &n, 1, 0, 0).status == SWASHM_OK);
}

// Resume x, whose call or resume ended with r, until it ends: with its
// need as fuel, if q is 0, else with q units more.
static swashm_Result rtresume(swashm_Exec *x, swashm_Result r, long long q)
{
    rt.stops = 0;
    for (int i = 0; i<10000 && r.resumable; i++) {
        int       calls = rt.calls;
        long long fuel  = swashm_fuel(x);
        EXPECT(r.status!=SWASHM_OUTOFFUEL || r.need>fuel);
        EXPECT(r.status==SWASHM_OUTOFFUEL || r.status==SWASHM_INTERRUPTED);
        rt.stops += calls == 1;
        if (rt.rivals) {
            rtcollect();
        }
        if (r.status == SWASHM_OUTOFFUEL) {
            swashm_setfuel(x, q ? fuel+q : r.need);
        }
        rt.used += swashm_fuel(x) - fuel;
        fuel     = swashm_fuel(x);
        r        = swashm_resume(x);
        // Its need is exactly enough, or it was for a part of the search
        EXPECT(q || swashm_fuel(x)==0 || r.status!=SWASHM_OUTOFFUEL ||
               r.need>swashm_fuel(x));
    }
    return r;
}

// The call f(arg, how) on fuel units, resumed until it ends.
static swashm_Result rtcall(swashm_Exec *x, swashm_Func *f, int how,
                            long long fuel, long long q, swashm_Val *out)
{
    swashm_Val args[2] = {i32v(7), i32v(how)};
    int        n       = swashm_signature(swashm_functypeof(f)).nparams;
    rt.calls = 0;
    rt.used  = fuel;
    *out     = i32v(0);
    swashm_setfuel(x, fuel);
    swashm_Result r = swashm_call(x, f, args, n, out, n-1);
    r = rtresume(x, r, q);
    rt.used -= swashm_fuel(x);
    swashm_abandon(x);              // if it hasn't ended, which fails
    return r;
}

static int rthook(void *ctx, swashm_DebugEvent *e)
{
    int *abort = (int *)ctx;
    xs.events[xs.nevents++ & 63] = e->event;
    return e->event==*abort ? SWASHM_DEBUG_ABORT : SWASHM_DEBUG_CONTINUE;
}

static void rethrows(unsigned flags)
{
    swashm_Arena      scratch = {0, 0};
    swashm_Str        input   = {rethrowwasm, COUNT(rethrowwasm)};
    swashm_LoadConfig lconf;
    memset(&lconf, 0, sizeof(lconf));
    lconf.flags = flags;
    swashm_Module *m = swashm_load(&perm, scratch, input, &lconf).module;
    swashm_Config  conf;
    memset(&conf, 0, sizeof(conf));
    conf.gcyoung = 4096;
    swashm_Arena  mem = heapregion(8<<20);
    swashm_Arena  reg = mem;
    swashm_Store *s   = swashm_newstore(&reg, &conf);
    swashm_Exec  *x   = s ? swashm_newexec(s, 0) : 0;
    memset(&rt, 0, sizeof(rt));
    rt.s    = s;
    rt.side = x ? swashm_newexec(s, 0) : 0;
    EXPECT(m && rt.side);
    if (!m || !rt.side) {
        free(mem.beg);
        return;
    }
    swashm_Type      ti = SWASHM_I32;
    swashm_FuncType *t  = swashm_newfunctype(s, &ti, 1, 0, 0);
    swashm_Func     *h  = swashm_newfunc(s, t, rthost, 0);
    rt.tag = swashm_newtag(s, t);
    swashm_Extern imports[2];
    imports[0] = ext(SWASHM_EXTERN_FUNC, h);
    imports[1] = ext(SWASHM_EXTERN_TAG, rt.tag);
    swashm_Result r = swashm_instantiate(x, m, imports, 2);
    EXPECT(r.status==SWASHM_OK && r.instance);
    if (!r.instance) {
        free(mem.beg);
        return;
    }
    swashm_Func *f    = exportfunc(r.instance, "f");
    swashm_Func *bare = exportfunc(r.instance, "bare");
    swashm_Func *loop = exportfunc(r.instance, "loop");
    rt.inner = exportfunc(r.instance, "throw");
    rt.churn = exportfunc(r.instance, "churn");
    swashm_Val v;

    // On any fuel to begin with, then in grants of need or of any size:
    // the outcome and the total are those of one grant. Collections of
    // both heaps while the call waits change nothing: the exception is a
    // root, and so is what its payload refers to, which moves. A nested
    // call that stops is run again, and pays for its own collections, so
    // its total varies, and slices too short for it would never end
    static long long quanta[] = {0, 1, 7, 1000};
    for (int mode = RT_NEW; mode <= RT_SIDE; mode++) {
        rt.mode = mode;
        for (int how = -2; how <= 6; how += how<1 ? 1 : 5) {
            r = rtcall(x, f, how, 100000, 0, &v);
            int       want = mode==RT_NEW ? 7 : 7+1007;
            long long cost = rt.used;
            EXPECT(r.status==SWASHM_OK && v.as.i32==want && rt.calls==1);
            int stops = 0;
            for (long long k = 0; k < cost; k++) {
                for (int q = 0; q < COUNT(quanta); q++) {
                    int before = failures;
                    if (mode==RT_PASS && quanta[q] && quanta[q]<1000) {
                        continue;
                    }
                    rt.rivals = q==0 && how>0;
                    r = rtcall(x, f, how, k, quanta[q], &v);
                    EXPECT(r.status==SWASHM_OK && v.as.i32==want);
                    EXPECT(mode==RT_PASS || rt.calls==1);
                    EXPECT(mode==RT_PASS || rt.used==cost);
                    stops += rt.stops;
                    if (failures != before) {
                        fprintf(stderr, "api: mode %d, how %d, fuel %d+%d\n",
                                mode, how, (int)k, (int)quanta[q]);
                        k = cost;
                        break;
                    }
                }
            }
            EXPECT(stops > 0);
            rt.rivals = 0;
        }
    }

    // Uncaught, also with h the function called: the exception is the
    // result's, and the backtrace shows where it came from, a nested call
    // or h. While the call waits, h is innermost, for the debugger too
    for (int i = 0; i < 4; i++) {
        swashm_Func      *g  = i&1 ? h : bare;
        swashm_Size       nb = i&1 ? 1 : 2;
        swashm_Frame      fr[4];
        swashm_DebugFrame df[4];
        swashm_Val        a  = i32v(7);
        char              space[1<<14];
        swashm_Arena      tmp = {space, space + sizeof(space)};
        rt.mode      = i&2 ? RT_PASS : RT_NEW;
        rt.interrupt = rt.mode==RT_NEW || g==h;
        rt.calls     = 0;
        swashm_setfuel(x, 1000);
        if (!rt.interrupt) {            // just what comes before the throw
            r = swashm_call(x, g, &a, 1, 0, 0);
            EXPECT(r.status == SWASHM_EXCEPTION);
            swashm_setfuel(x, 1000 - swashm_fuel(x) - 1);
            rt.calls = 0;
        } else if (rt.mode == RT_PASS) {
            rt.interrupt = 0;           // or it would stop the nested call
            r = swashm_call(x, g, &a, 1, 0, 0);
            EXPECT(r.status==SWASHM_EXCEPTION && rt.calls==1);
            continue;
        }
        r = swashm_call(x, g, &a, 1, 0, 0);
        EXPECT(r.resumable && rt.calls==1);
        EXPECT(r.status == (rt.interrupt ? SWASHM_INTERRUPTED
                                         : SWASHM_OUTOFFUEL));
        for (int k = 0; k < 2; k++) {   // stopped once more, the same
            EXPECT(swashm_backtrace(x, fr, 4)==nb && fr[0].func==h);
            EXPECT(swashm_debugframes(x, df, 4) == nb);
            EXPECT(df[0].frame.func==h && df[0].frame.funcidx==-1);
            EXPECT(nb<2 || (fr[1].func==bare && df[1].frame.func==bare));
            EXPECT(swashm_debugstack(x, 1, 0, 0, tmp) ==
                   (nb==2 && flags ? 0 : -1));
            if (!k) {
                swashm_interrupt(x);
                r = swashm_resume(x);
                EXPECT(r.status==SWASHM_INTERRUPTED && r.resumable);
            }
        }
        swashm_setfuel(x, 1000);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_EXCEPTION && !r.resumable && rt.calls==1);
        EXPECT(r.exn==rt.exn && swashm_exnargs(s, r.exn, &a, 1)>=1);
        EXPECT(a.as.i32 == 7);
        swashm_Size n = swashm_backtrace(x, fr, 4);
        if (rt.mode == RT_PASS) {
            EXPECT(n==3 && fr[0].func==rt.inner && fr[1].func==h);
            EXPECT(n==3 && fr[2].func==bare);
        } else {
            EXPECT(n==nb && fr[0].func==h && (nb<2 || fr[1].func==bare));
        }
    }
    rt.mode      = RT_NEW;
    rt.interrupt = 0;

    // Abandoned: the exception is garbage, though not a nested call's,
    // which is promised until the exec runs again, even if h threw another
    // instead, and the next call neither pays for the throw nor sees it
    r = rtcall(x, f, 6, 100000, 0, &v);
    long long whole = rt.used;
    for (int mode = RT_NEW; mode <= RT_OVER; mode++) {
        swashm_Val args[2] = {i32v(7), i32v(6)};
        rt.mode  = mode;
        rt.calls = 0;
        swashm_setfuel(x, 100000);
        r = swashm_call(x, f, args, 2, &v, 1);
        EXPECT(r.status == SWASHM_OK);
        swashm_setfuel(x, 100000 - swashm_fuel(x) - 5);
        r = swashm_call(x, f, args, 2, &v, 1);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && rt.calls==2);
        rtcollect();
        EXPECT(swashm_exntag(s, rt.exn) != 0);
        swashm_abandon(x);
        EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
        rtcollect();
        EXPECT(!swashm_exntag(s, rt.exn) ==
               (mode!=RT_PASS && mode!=RT_OVER));
        rt.mode = RT_NEW;
        r = rtcall(x, f, 6, 100000, 0, &v);
        EXPECT(r.status==SWASHM_OK && v.as.i32==7 && rt.used==whole);
    }

    // An interrupt before each of a loop's throws stops there each time,
    // with nothing lost and nothing spent. So does one beside a stop for
    // fuel
    for (int k = 0; k < 2; k++) {
        swashm_Val n = i32v(5);
        rt.mode      = RT_NEW;
        rt.interrupt = k;
        rt.calls     = 0;
        rt.used      = 0;
        swashm_setfuel(x, 1000);
        r = swashm_call(x, loop, &n, 1, &v, 1);
        int stops = 0;
        for (; r.status == SWASHM_INTERRUPTED; stops++) {
            EXPECT(r.resumable && rt.calls==stops+1);
            r = swashm_resume(x);
        }
        EXPECT(r.status==SWASHM_OK && v.as.i32==5+4+3+2+1);
        EXPECT(rt.calls==5 && stops==5*k);
        EXPECT(!k || whole==swashm_fuel(x));
        whole = swashm_fuel(x);
    }
    rt.interrupt = 0;

    // The debug hook hears of the throw once, however often it stops, and
    // may end the call there or where the fuel runs out
    r = rtcall(x, f, 1, 100000, 0, &v);
    whole = rt.used;
    for (int k = 0; k < 3; k++) {
        int abort = k==1 ? SWASHM_EV_THROW : k==2 ? SWASHM_EV_OUTOFFUEL : -1;
        int stops = 0;
        swashm_debughook(x, rthook, &abort);
        for (long long fuel = whole-1;; fuel--) {
            swashm_Val args[2] = {i32v(7), i32v(1)};
            xs.nevents = 0;
            rt.calls   = 0;
            swashm_setfuel(x, fuel);
            r = swashm_call(x, f, args, 2, &v, 1);
            if (!rt.calls) {            // it stops before h
                swashm_abandon(x);
                break;
            }
            stops++;
            EXPECT(k || r.resumable);
            r = rtresume(x, r, 1);
            int throws = 0;
            for (int i = 0; i<xs.nevents && i<64; i++) {
                throws += xs.events[i] == SWASHM_EV_THROW;
            }
            EXPECT(rt.calls==1 && xs.nevents<64);
            EXPECT(throws==1 || (k==2 && !throws));
            if (k) {
                EXPECT(r.status==SWASHM_INTERRUPTED && !r.resumable);
                EXPECT(xs.events[(xs.nevents-1)&63] == abort);
                EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
            } else {
                EXPECT(r.status==SWASHM_OK && v.as.i32==7);
            }
        }
        EXPECT(stops >= 3);
        swashm_debughook(x, 0, 0);
    }
    EXPECT(rtcall(x, f, 1, 100000, 0, &v).status == SWASHM_OK);
    free(mem.beg);
}

static void test_rethrow(void)
{
    if (swashm_gcbytes(0, 0, 0) > 0) {
        rethrows(0);
        rethrows(SWASHM_LOAD_DEBUG);
    }
}


// A collection where a host function returns is paid for by the Wasm that
// called it, on whatever exec that runs, and what the fuel can't pay is
// owed, for the host function has returned and isn't run again. It goes
// through the GC heap too, since $s has an exnref field. hostret.wat:
//   (type $s (struct (field (ref null $s)) (field exnref)))
//   (import "env" "h" (func $h (param i32)))
//   (global $list (mut (ref null $s)) (ref.null $s))
//   (func (export "keep") (param $n i32)
//     (loop $l
//       (global.set $list (struct.new $s (global.get $list) (ref.null exn)))
//       (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
//   (func (export "loop") (param $x i32) (param $n i32)
//     (loop $l
//       (call $h (local.get $x))
//       (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
//     (nop) (nop) (nop))
//   (func (export "catch") (param $x i32) (param $n i32)
//     (loop $l
//       (block $c
//         (try_table (catch_all $c) (call $h (local.get $x)))
//         (unreachable))
//       (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
//     (nop) (nop) (nop))
//   (func (export "last") (param $x i32) (param $n i32)
//     (call $h (local.get $x)))
//   (func (export "trap") (param $x i32) (param $n i32)
//     (call $h (local.get $x))
//     (unreachable))
static unsigned char hostretwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x11, 0x03, 0x5f,
    0x02, 0x63, 0x00, 0x00, 0x69, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x02,
    0x7f, 0x7f, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68,
    0x00, 0x01, 0x03, 0x06, 0x05, 0x01, 0x02, 0x02, 0x02, 0x02, 0x06, 0x07,
    0x01, 0x63, 0x00, 0x01, 0xd0, 0x00, 0x0b, 0x07, 0x25, 0x05, 0x04, 0x6b,
    0x65, 0x65, 0x70, 0x00, 0x01, 0x04, 0x6c, 0x6f, 0x6f, 0x70, 0x00, 0x02,
    0x05, 0x63, 0x61, 0x74, 0x63, 0x68, 0x00, 0x03, 0x04, 0x6c, 0x61, 0x73,
    0x74, 0x00, 0x04, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00, 0x05, 0x0a, 0x5e,
    0x05, 0x17, 0x00, 0x03, 0x40, 0x23, 0x00, 0xd0, 0x69, 0xfb, 0x00, 0x00,
    0x24, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b,
    0x0b, 0x15, 0x00, 0x03, 0x40, 0x20, 0x00, 0x10, 0x00, 0x20, 0x01, 0x41,
    0x01, 0x6b, 0x22, 0x01, 0x0d, 0x00, 0x0b, 0x01, 0x01, 0x01, 0x0b, 0x1f,
    0x00, 0x03, 0x40, 0x02, 0x40, 0x1f, 0x40, 0x01, 0x02, 0x00, 0x20, 0x00,
    0x10, 0x00, 0x0b, 0x00, 0x0b, 0x20, 0x01, 0x41, 0x01, 0x6b, 0x22, 0x01,
    0x0d, 0x00, 0x0b, 0x01, 0x01, 0x01, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10,
    0x00, 0x0b, 0x07, 0x00, 0x20, 0x00, 0x10, 0x00, 0x00, 0x0b, 0x00, 0x57,
    0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x04, 0x01, 0x00, 0x01, 0x68, 0x02,
    0x26, 0x05, 0x01, 0x01, 0x00, 0x01, 0x6e, 0x02, 0x02, 0x00, 0x01, 0x78,
    0x01, 0x01, 0x6e, 0x03, 0x02, 0x00, 0x01, 0x78, 0x01, 0x01, 0x6e, 0x04,
    0x02, 0x00, 0x01, 0x78, 0x01, 0x01, 0x6e, 0x05, 0x02, 0x00, 0x01, 0x78,
    0x01, 0x01, 0x6e, 0x03, 0x13, 0x03, 0x01, 0x01, 0x00, 0x01, 0x6c, 0x02,
    0x01, 0x00, 0x01, 0x6c, 0x03, 0x02, 0x00, 0x01, 0x6c, 0x01, 0x01, 0x63,
    0x04, 0x04, 0x01, 0x00, 0x01, 0x73, 0x07, 0x07, 0x01, 0x00, 0x04, 0x6c,
    0x69, 0x73, 0x74,
};

enum {
    HR_NONE,                        // h does nothing
    HR_DROP,                        // makes enough exceptions to collect
    HR_THROW,                       //   and throws one
    HR_NEST,                        // calls "last" to have it make them
    HR_SIDE,                        //   on another exec
    HR_CHARGE,                      // makes them, then charges HR_WORK
    HR_OWE,                         // HR_NEST, then charges HR_WORK
    HR_WORK  = 50,
    HR_KEEP  = 20000,               // structs
    HR_ALONE = 635,                 // a collection's price
    HR_FULL  = 8447,                //   with those structs
    HR_OUTER = 2,                   //   and for the outer call's frame
};

static struct {
    swashm_Store *s;
    swashm_Exec  *side;
    swashm_Tag   *tag;
    swashm_Func  *last;
    int           calls;            // of h
    long long     used;             // by the call, its resumes and its hook
} hr;

static int hrhost(swashm_Call *call)
{
    int        how = (int)call->slots[0];
    swashm_Val v   = i32v(how);
    hr.calls++;
    if (how==HR_NEST || how==HR_SIDE || how==HR_OWE) {
        swashm_Exec *y       = how==HR_SIDE ? hr.side : call->exec;
        swashm_Val   args[2] = {i32v(HR_DROP), i32v(1)};
        int          status  = swashm_call(y, hr.last, args, 2, 0, 0).status;
        return status || how!=HR_OWE ? status : swashm_charge(call, HR_WORK);
    }
    unsigned long long exn = 0;
    for (int i = 0; how && i<2500; i++) {
        exn = swashm_newexn(hr.s, hr.tag, &v, 1);
        EXPECT(exn);
    }
    return how==HR_THROW  ? swashm_throw(call, exn) :
           how==HR_CHARGE ? swashm_charge(call, HR_WORK) : SWASHM_OK;
}

static int hrhook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event == SWASHM_EV_OUTOFFUEL) {
        hr.used += e->need - swashm_fuel(e->exec);
        swashm_setfuel(e->exec, e->need);
    }
    return SWASHM_DEBUG_CONTINUE;
}

// f(how, n) on fuel units, resumed with its need as fuel if q is 0, else
// with q units more, until it ends.
static swashm_Result hrcall(swashm_Exec *x, swashm_Func *f, int how, int n,
                            long long fuel, long long q)
{
    swashm_Val args[2] = {i32v(how), i32v(n)};
    hr.calls = 0;
    hr.used  = fuel;
    swashm_setfuel(x, fuel);
    swashm_Result r = swashm_call(x, f, args, 2, 0, 0);
    while (r.status==SWASHM_OUTOFFUEL && r.resumable && q>=0) {
        long long left = swashm_fuel(x);
        EXPECT(r.need > left);
        swashm_setfuel(x, q ? left+q : r.need);
        hr.used += swashm_fuel(x) - left;
        r        = swashm_resume(x);
    }
    hr.used -= swashm_fuel(x);
    return r;
}

static void hostrets(unsigned flags)
{
    swashm_Arena      scratch = {0, 0};
    swashm_Str        input   = {hostretwasm, COUNT(hostretwasm)};
    swashm_LoadConfig lconf;
    memset(&lconf, 0, sizeof(lconf));
    lconf.flags = flags;
    swashm_Module *m   = swashm_load(&perm, scratch, input, &lconf).module;
    swashm_Arena   mem = heapregion(8<<20);
    swashm_Arena   reg = mem;
    swashm_Store  *s   = swashm_newstore(&reg, 0);
    swashm_Exec   *x   = s ? swashm_newexec(s, 0) : 0;
    memset(&hr, 0, sizeof(hr));
    hr.s    = s;
    hr.side = x ? swashm_newexec(s, 0) : 0;
    EXPECT(m && hr.side);
    if (!m || !hr.side) {
        free(mem.beg);
        return;
    }
    swashm_Type      ti = SWASHM_I32;
    swashm_FuncType *t  = swashm_newfunctype(s, &ti, 1, 0, 0);
    swashm_Extern    h  = ext(SWASHM_EXTERN_FUNC,
                              swashm_newfunc(s, t, hrhost, 0));
    hr.tag = swashm_newtag(s, t);
    swashm_Result r = swashm_instantiate(x, m, &h, 1);
    EXPECT(r.status == SWASHM_OK);
    if (r.status) {
        free(mem.beg);
        return;
    }
    swashm_Func *keep = exportfunc(r.instance, "keep");
    swashm_Func *loop = exportfunc(r.instance, "loop");
    swashm_Func *fcat = exportfunc(r.instance, "catch");
    swashm_Func *trap = exportfunc(r.instance, "trap");
    hr.last = exportfunc(r.instance, "last");
    long long plenty = 1000000;

    // The price goes with the heap, and is the same with plain
    // translation and for a debugger
    long long due = 0;
    for (int full = 0; full < 2; full++) {
        swashm_Val n = i32v(HR_KEEP);
        swashm_setfuel(x, SWASHM_FUELMAX);
        if (full) {
            r = swashm_call(x, keep, &n, 1, 0, 0);
            EXPECT(r.status == SWASHM_OK);
        }
        due = full ? HR_FULL : HR_ALONE;
        r   = hrcall(x, loop, HR_NONE, 3, plenty, 0);
        long long none = hr.used;
        r   = hrcall(x, loop, HR_DROP, 3, plenty, 0);
        EXPECT(r.status==SWASHM_OK && hr.calls==3);
        EXPECT(hr.used == none+3*due);
        r   = hrcall(x, hr.last, HR_NONE, 1, plenty, 0);
        long long nested = hr.used + due + HR_OUTER;
        r   = hrcall(x, loop, HR_NEST, 3, plenty, 0);
        EXPECT(r.status==SWASHM_OK && hr.used==none+3*nested);

        // The exec that runs the Wasm pays
        swashm_setfuel(hr.side, plenty);
        r = hrcall(x, loop, HR_SIDE, 3, plenty, 0);
        EXPECT(r.status==SWASHM_OK && hr.used==none);
        EXPECT(plenty-swashm_fuel(hr.side) == 3*nested);
    }

    // In slices it costs what it does at once, and h isn't run again
    static int hows[] = {HR_DROP, HR_THROW, HR_NEST};
    static long long quanta[] = {0, 1, 7, 1000};
    for (int i = 0; i < COUNT(hows); i++) {
        swashm_Func *f = hows[i]==HR_THROW ? fcat : loop;
        r = hrcall(x, f, hows[i], 3, plenty, 0);
        long long whole = hr.used;
        EXPECT(r.status==SWASHM_OK && whole>3*due);
        for (int q = 0; q < COUNT(quanta); q++) {
            long long step = 1 + (quanta[q]==1 ? whole/2 : whole/60);
            for (long long k = 0; k < whole; k += step) {
                r = hrcall(x, f, hows[i], 3, k, quanta[q]);
                EXPECT(r.status==SWASHM_OK && hr.used==whole);
                EXPECT(hows[i]==HR_NEST || hr.calls==3);
            }
        }
        swashm_debughook(x, hrhook, 0);
        r = hrcall(x, f, hows[i], 3, 0, 0);
        EXPECT(r.status==SWASHM_OK && hr.used==whole);
        EXPECT(hows[i]==HR_NEST || hr.calls==3);
        swashm_debughook(x, 0, 0);
    }

    // A call that is over doesn't stop for what it owes, and no later one
    // pays that
    for (int i = 0; i < 2; i++) {
        swashm_Func *f    = i ? trap : hr.last;
        int          want = i ? SWASHM_TRAP : SWASHM_OK;
        EXPECT(hrcall(x, f, HR_NONE, 1, plenty, 0).status == want);
        long long none = hr.used;
        EXPECT(hrcall(x, f, HR_DROP, 1, plenty, 0).status == want);
        EXPECT(hr.used == none+due);
        EXPECT(hrcall(x, f, HR_DROP, 1, none+due-1, 0).status == want);
        EXPECT(hr.used == none+due-1);
        EXPECT(hrcall(x, f, HR_DROP, 1, none, 0).status == want);
        EXPECT(hr.used==none && hr.calls==1);
        EXPECT(hrcall(x, f, HR_NONE, 1, plenty, 0).status == want);
        EXPECT(hr.used == none);
    }

    // A host function that stops after making them has had them collected,
    // too, and need has the rest of that, then what lets it go on
    r = hrcall(x, loop, HR_NONE, 1, plenty, 0);
    long long entry = hr.used - 3;          // the last three units are past
    r = hrcall(x, loop, HR_CHARGE, 1, entry+20, -1);    //   the loop
    EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && !swashm_fuel(x));
    EXPECT(r.need==due-20+HR_WORK && hr.calls==1);
    swashm_setfuel(x, r.need-1);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OUTOFFUEL && !swashm_fuel(x) && hr.calls==2);
    EXPECT(r.need == due-(HR_WORK-1)+HR_WORK);
    swashm_setfuel(x, r.need);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OUTOFFUEL && !swashm_fuel(x) && hr.calls==3);
    EXPECT(r.need == due+3);
    swashm_setfuel(x, r.need);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OK && !swashm_fuel(x) && hr.calls==3);
    swashm_abandon(x);

    // So it has when a nested call's host function made them: the function
    // that a resume runs again is the outer one, and need has the whole
    // nested call, though that didn't stop
    r = hrcall(x, hr.last, HR_NONE, 1, plenty, 0);
    long long again = hr.used + HR_OUTER + due + HR_WORK;
    r = hrcall(x, loop, HR_OWE, 1, entry+20, -1);
    EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && !swashm_fuel(x));
    EXPECT(r.need==again-20+again-HR_WORK && hr.calls==2);
    swashm_setfuel(x, r.need);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OUTOFFUEL && !swashm_fuel(x) && hr.calls==4);
    EXPECT(r.need == 3);
    swashm_setfuel(x, r.need);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OK && !swashm_fuel(x) && hr.calls==4);
    swashm_abandon(x);
    free(mem.beg);
}

static void test_hostret(void)
{
    if (swashm_gcbytes(0, 0, 0) > 0) {
        hostrets(0);
        hostrets(SWASHM_LOAD_DEBUG);
    }
}

// A collection of the exceptions that the host made and dropped comes as
// a host function returns and as an outermost call starts, when what the
// function returns or the call is passed is in no frame yet. Each is a
// root by its type there, here an exnref and an object whose exnref field
// alone holds the exception, of a type in the function type's own rec
// group. exnroots.wat, from wasm-tools 1.264 (parse, strip --all):
//  (rec
//    (type $g (struct (field (mut exnref))))
//    (type $f (func (result (ref null $g) v128 exnref)))
//    (type $p (func (param (ref null $g) v128 exnref) (result i32))))
//  (import "env" "h" (func $h (type $f)))
//  (tag $t (export "t") (param i32))
//  (func $code (param exnref) (result i32)
//    (block $c (result i32)
//      (try_table (catch $t $c) (throw_ref (local.get 0)))
//      (unreachable)))
//  (func $sum (export "sum") (type $p)
//    (i32.add (call $code (struct.get $g 0 (local.get 0)))
//             (call $code (local.get 2))))
//  (func (export "run") (result i32)
//    (call $sum (call $h)))
//  (func (export "make") (param i32) (result (ref null $g))
//    (struct.new $g
//      (block $c (result exnref)
//        (try_table (catch_all_ref $c) (throw $t (local.get 0)))
//        (unreachable))))
static unsigned char exnrootswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x29, 0x05, 0x4e,
    0x03, 0x5f, 0x01, 0x69, 0x01, 0x60, 0x00, 0x03, 0x63, 0x00, 0x7b, 0x69,
    0x60, 0x03, 0x63, 0x00, 0x7b, 0x69, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x00,
    0x60, 0x01, 0x69, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x01, 0x7f,
    0x01, 0x63, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68,
    0x00, 0x01, 0x03, 0x05, 0x04, 0x04, 0x02, 0x05, 0x06, 0x0d, 0x03, 0x01,
    0x00, 0x03, 0x07, 0x18, 0x04, 0x01, 0x74, 0x04, 0x00, 0x03, 0x73, 0x75,
    0x6d, 0x00, 0x02, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x03, 0x04, 0x6d, 0x61,
    0x6b, 0x65, 0x00, 0x04, 0x0a, 0x3d, 0x04, 0x10, 0x00, 0x02, 0x7f, 0x1f,
    0x40, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x0a, 0x0b, 0x00, 0x0b, 0x0b,
    0x0f, 0x00, 0x20, 0x00, 0xfb, 0x02, 0x00, 0x00, 0x10, 0x01, 0x20, 0x02,
    0x10, 0x01, 0x6a, 0x0b, 0x06, 0x00, 0x10, 0x00, 0x10, 0x02, 0x0b, 0x13,
    0x00, 0x02, 0x69, 0x1f, 0x40, 0x01, 0x03, 0x00, 0x20, 0x00, 0x08, 0x00,
    0x0b, 0x00, 0x0b, 0xfb, 0x00, 0x00, 0x0b,
};

static struct {
    swashm_Store      *s;
    swashm_Tag        *tag;
    swashm_Func       *make;
    unsigned long long dropped;     // the last of them
    int                drops;
} er;

// An object that holds an exception of 7, a v128, and an exception of 9,
// then er.drops exceptions that nothing keeps.
static void ermake(swashm_Exec *x, swashm_Val *vals)
{
    swashm_Val seven = i32v(7);
    swashm_Val nine  = i32v(9);
    EXPECT(swashm_call(x, er.make, &seven, 1, vals, 1).status == SWASHM_OK);
    vals[1] = typed(SWASHM_V128);
    vals[2] = typed(SWASHM_EXNREF);
    vals[2].as.ref = swashm_newexn(er.s, er.tag, &nine, 1);
    EXPECT(vals[0].as.ref && vals[2].as.ref);
    for (int i = 0; i < er.drops; i++) {
        er.dropped = swashm_newexn(er.s, er.tag, &nine, 1);
        EXPECT(er.dropped);
    }
}

static int erhost(swashm_Call *call)
{
    swashm_Val vals[3];
    ermake(call->exec, vals);
    call->slots[0] = vals[0].as.ref;
    call->slots[1] = 0;
    call->slots[2] = 0;
    call->slots[3] = vals[2].as.ref;
    return SWASHM_OK;
}

static void exnroots(unsigned flags)
{
    swashm_Arena      scratch = {0, 0};
    swashm_Str        input   = {exnrootswasm, COUNT(exnrootswasm)};
    swashm_LoadConfig lconf;
    memset(&lconf, 0, sizeof(lconf));
    lconf.flags = flags;
    swashm_Module *m   = swashm_load(&perm, scratch, input, &lconf).module;
    swashm_Arena   mem = heapregion(8<<20);
    swashm_Arena   reg = mem;
    swashm_Store  *s   = swashm_newstore(&reg, 0);
    swashm_Exec   *x   = s ? swashm_newexec(s, 0) : 0;
    EXPECT(m && x);
    if (!m || !x) {
        free(mem.beg);
        return;
    }
    swashm_Extern h = ext(SWASHM_EXTERN_FUNC,
                          swashm_newfunc(s, swashm_importtype(s, m, 0),
                                         erhost, 0));
    swashm_Result r = swashm_instantiate(x, m, &h, 1);
    EXPECT(r.status == SWASHM_OK);
    if (r.status) {
        free(mem.beg);
        return;
    }
    memset(&er, 0, sizeof(er));
    er.s    = s;
    er.tag  = swashm_export(r.instance, S("t")).as.tag;
    er.make = exportfunc(r.instance, "make");
    swashm_Func *run = exportfunc(r.instance, "run");
    swashm_Func *sum = exportfunc(r.instance, "sum");
    for (int k = 0; k < 4; k++) {
        swashm_Val vals[3];
        swashm_Val v = i32v(0);
        er.drops = k&1 ? 2500 : 1;      // enough to collect, or not
        if (k < 2) {
            r = swashm_call(x, run, 0, 0, &v, 1);
        } else {
            ermake(x, vals);
            vals[0].type = swashm_signature(swashm_functypeof(sum)).params[0];
            r = swashm_call(x, sum, vals, 3, &v, 1);
        }
        EXPECT(r.status==SWASHM_OK && v.as.i32==7+9);
        EXPECT((swashm_exntag(s, er.dropped) == 0) == (k&1));
    }
    free(mem.beg);
}

static void test_exnroots(void)
{
    if (swashm_gcbytes(0, 0, 0) > 0) {
        exnroots(0);
        exnroots(SWASHM_LOAD_DEBUG);
    }
}
#endif

#if SWASHM_API_EXEC
// M11 (GC): roots, i31 words, gckind, GC globals and tables, eager
// segments, the store's mode and OOM in an initializer. gc.wat:
//   (type $pt (struct (field i32) (field (mut i64))))
//   (type $bytes (array (mut i8)))  (type $parr (array (ref null $pt)))
//   (import "env" "h" (func $h (param anyref) (result anyref)))
//   (import "env" "hx" (global $hx externref))
//   (global "g" (ref $pt) (struct.new $pt (i32.const 7) (i64.const -2)))
//   (global "a" (mut anyref) (ref.i31 (i32.const -5)))
//   (global "e" externref (extern.convert_any (ref.i31 (i32.const 3))))
//   (global "b" (ref $bytes) (array.new_fixed $bytes 3 (1) (2) (300)))
//   (global "bx" anyref (any.convert_extern (global.get $hx)))
//   (global "ub" externref (extern.convert_any (global.get $bx)))
//   (table "t" 4 anyref)
//   (elem $p (ref null $pt) (struct.new $pt (1) (2)) (ref.null $pt))
//   (elem (table $t) (i32.const 0) anyref (struct.new_default $pt)
//                                         (ref.i31 (i32.const 9)))
//   "x" and "y" read $pt's fields, "byte" reads b, "make" makes a $pt,
//   "alloc" a $bytes, "churn" n times a 1000-byte $bytes, "id" passes
//   its anyref through $h, "segsame" compares $p's first item taken
//   twice by array.new_elem: one object, evaluated once (eager).
// big.wat: (global "g" (ref $big) (array.new_default $big 16000000)),
// $big an array of i8.
static unsigned char m11gcwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x38, 0x0b, 0x5f,
    0x02, 0x7f, 0x00, 0x7e, 0x01, 0x5e, 0x78, 0x01, 0x5e, 0x63, 0x00, 0x00,
    0x60, 0x01, 0x6e, 0x01, 0x6e, 0x60, 0x01, 0x64, 0x00, 0x01, 0x7f, 0x60,
    0x01, 0x64, 0x00, 0x01, 0x7e, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x01,
    0x7f, 0x01, 0x64, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x64, 0x01, 0x60, 0x01,
    0x7f, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x02, 0x13, 0x02, 0x03, 0x65, 0x6e,
    0x76, 0x01, 0x68, 0x00, 0x03, 0x03, 0x65, 0x6e, 0x76, 0x02, 0x68, 0x78,
    0x03, 0x6f, 0x00, 0x03, 0x09, 0x08, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
    0x03, 0x0a, 0x04, 0x04, 0x01, 0x6e, 0x00, 0x04, 0x06, 0x39, 0x06, 0x64,
    0x00, 0x00, 0x41, 0x07, 0x42, 0x7e, 0xfb, 0x00, 0x00, 0x0b, 0x6e, 0x01,
    0x41, 0x7b, 0xfb, 0x1c, 0x0b, 0x6f, 0x00, 0x41, 0x03, 0xfb, 0x1c, 0xfb,
    0x1b, 0x0b, 0x64, 0x01, 0x00, 0x41, 0x01, 0x41, 0x02, 0x41, 0xac, 0x02,
    0xfb, 0x08, 0x01, 0x03, 0x0b, 0x6e, 0x00, 0x23, 0x00, 0xfb, 0x1a, 0x0b,
    0x6f, 0x00, 0x23, 0x05, 0xfb, 0x1b, 0x0b, 0x07, 0x54, 0x0f, 0x01, 0x67,
    0x03, 0x01, 0x01, 0x61, 0x03, 0x02, 0x01, 0x65, 0x03, 0x03, 0x01, 0x62,
    0x03, 0x04, 0x02, 0x62, 0x78, 0x03, 0x05, 0x02, 0x75, 0x62, 0x03, 0x06,
    0x01, 0x74, 0x01, 0x00, 0x01, 0x78, 0x00, 0x01, 0x01, 0x79, 0x00, 0x02,
    0x04, 0x62, 0x79, 0x74, 0x65, 0x00, 0x03, 0x04, 0x6d, 0x61, 0x6b, 0x65,
    0x00, 0x04, 0x05, 0x61, 0x6c, 0x6c, 0x6f, 0x63, 0x00, 0x05, 0x05, 0x63,
    0x68, 0x75, 0x72, 0x6e, 0x00, 0x06, 0x02, 0x69, 0x64, 0x00, 0x07, 0x07,
    0x73, 0x65, 0x67, 0x73, 0x61, 0x6d, 0x65, 0x00, 0x08, 0x09, 0x20, 0x02,
    0x05, 0x63, 0x00, 0x02, 0x41, 0x01, 0x42, 0x02, 0xfb, 0x00, 0x00, 0x0b,
    0xd0, 0x00, 0x0b, 0x06, 0x00, 0x41, 0x00, 0x0b, 0x6e, 0x02, 0xfb, 0x01,
    0x00, 0x0b, 0x41, 0x09, 0xfb, 0x1c, 0x0b, 0x0a, 0x6a, 0x08, 0x08, 0x00,
    0x20, 0x00, 0xfb, 0x02, 0x00, 0x00, 0x0b, 0x08, 0x00, 0x20, 0x00, 0xfb,
    0x02, 0x00, 0x01, 0x0b, 0x09, 0x00, 0x23, 0x04, 0x20, 0x00, 0xfb, 0x0d,
    0x01, 0x0b, 0x09, 0x00, 0x20, 0x00, 0x42, 0x00, 0xfb, 0x00, 0x00, 0x0b,
    0x07, 0x00, 0x20, 0x00, 0xfb, 0x07, 0x01, 0x0b, 0x15, 0x00, 0x03, 0x40,
    0x41, 0xe8, 0x07, 0xfb, 0x07, 0x01, 0x1a, 0x20, 0x00, 0x41, 0x01, 0x6b,
    0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x00,
    0x0b, 0x1d, 0x00, 0x41, 0x00, 0x41, 0x01, 0xfb, 0x0a, 0x02, 0x00, 0x41,
    0x00, 0xfb, 0x0b, 0x02, 0x41, 0x00, 0x41, 0x01, 0xfb, 0x0a, 0x02, 0x00,
    0x41, 0x00, 0xfb, 0x0b, 0x02, 0xd3, 0x0b,
};

static unsigned char m11bigwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x5e,
    0x78, 0x00, 0x06, 0x0d, 0x01, 0x64, 0x00, 0x00, 0x41, 0x80, 0xc8, 0xd0,
    0x07, 0xfb, 0x07, 0x00, 0x0b, 0x07, 0x05, 0x01, 0x01, 0x67, 0x03, 0x00,
};

static int                m11mode;
static unsigned long long m11seen;

static int m11host(swashm_Call *call)
{
    m11seen = call->slots[0];
    if (m11mode) {
        call->slots[0] = 8;                 // no object of the cage
    }
    return SWASHM_OK;
}

static swashm_Val m11ref(swashm_Type t, unsigned long long w)
{
    swashm_Val v = typed(t);
    v.as.ref = w;
    return v;
}

static unsigned long long m11global(swashm_Instance *inst, char const *name)
{
    swashm_Extern e = swashm_export(inst, S(name));
    EXPECT(e.kind == SWASHM_EXTERN_GLOBAL);
    return e.kind==SWASHM_EXTERN_GLOBAL ? swashm_globalget(e.as.global).as.ref
                                        : 0;
}

// The cage comes when a store first needs one (fix design r1, §11.8):
// "rt" any.convert_extern then extern.convert_any, "len" array.len,
// "test" ref.i31 then ref.test (ref struct); no struct or array type
static unsigned char m11nocagewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x10, 0x03, 0x60,
    0x01, 0x6f, 0x01, 0x6f, 0x60, 0x01, 0x6a, 0x01, 0x7f, 0x60, 0x01, 0x7f,
    0x01, 0x7f, 0x03, 0x04, 0x03, 0x00, 0x01, 0x02, 0x07, 0x13, 0x03, 0x02,
    0x72, 0x74, 0x00, 0x00, 0x03, 0x6c, 0x65, 0x6e, 0x00, 0x01, 0x04, 0x74,
    0x65, 0x73, 0x74, 0x00, 0x02, 0x0a, 0x1b, 0x03, 0x08, 0x00, 0x20, 0x00,
    0xfb, 0x1a, 0xfb, 0x1b, 0x0b, 0x06, 0x00, 0x20, 0x00, 0xfb, 0x0f, 0x0b,
    0x09, 0x00, 0x20, 0x00, 0xfb, 0x1c, 0xfb, 0x14, 0x6b, 0x0b,
};

// (type $s (struct (field i32))), "get" struct.new $s then struct.get
static unsigned char m11structwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x5f,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x01,
    0x07, 0x07, 0x01, 0x03, 0x67, 0x65, 0x74, 0x00, 0x00, 0x0a, 0x0d, 0x01,
    0x0b, 0x00, 0x20, 0x00, 0xfb, 0x00, 0x00, 0xfb, 0x02, 0x00, 0x00, 0x0b,
};

// A module without records instantiates in a region far below the
// cage's (about 87 KB) and runs its array, cast and conversion ops
// against no cage; its first allocation, a box, makes the cage when
// the region has room and is SWASHM_OOM otherwise, the store usable. A
// module with a struct type takes the cage at instantiation. M12: the
// cage claims min(T + Y, room) (embedding.md, "Region and limits"), so
// a 256 KiB region, which fit M11's cage and the second module, now
// goes to the cage whole and the second module is SWASHM_OOM.
static void test_m11cage(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Arena scratch = {0, 0};
    swashm_Str   ina = {m11nocagewasm, COUNT(m11nocagewasm)};
    swashm_Str   inb = {m11structwasm, COUNT(m11structwasm)};
    swashm_Load  la  = swashm_load(&perm, scratch, ina, 0);
    swashm_Load  lb  = swashm_load(&perm, scratch, inb, 0);
    EXPECT(la.module && lb.module);
    if (!la.module || !lb.module) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 4<<10;
    xc.frames = 8;
    unsigned long long narrow = swashm_externref(42);
    unsigned long long wide   = swashm_externref(1ull<<40);
    swashm_Size sizes[3] = {48<<10, 256<<10, 512<<10};  // M12: + Y
    for (int i = 0; i < 3; i++) {
        int           big = i > 0;
        swashm_Arena  r   = region(sizes[i]);
        swashm_Store *s = swashm_newstore(&r, 0);
        swashm_Exec  *x = s ? swashm_newexec(s, &xc) : 0;
        EXPECT(x != 0);
        if (!x) {
            return;
        }
        swashm_Result res = swashm_instantiate(x, la.module, 0, 0);
        EXPECT(res.status == SWASHM_OK);
        if (!res.instance) {
            return;
        }
        swashm_Instance *ia = res.instance;
        swashm_Val arg = m11ref(SWASHM_ARRAYREF, 0);
        swashm_Val out;
        res = m9call(x, ia, "len", &arg, 1, &out);
        EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_NULLARRAY);
        arg = typed(SWASHM_I32);
        arg.as.i32 = 5;
        res = m9call(x, ia, "test", &arg, 1, &out);
        EXPECT(res.status==SWASHM_OK && out.as.i32==0);
        arg = m11ref(SWASHM_EXTERNREF, narrow);
        res = m9call(x, ia, "rt", &arg, 1, &out);
        EXPECT(res.status==SWASHM_OK && out.as.ref==narrow);
        arg = m11ref(SWASHM_EXTERNREF, wide);
        res = m9call(x, ia, "rt", &arg, 1, &out);
        if (big) {
            EXPECT(res.status==SWASHM_OK && out.as.ref==wide);
        } else {
            EXPECT(res.status == SWASHM_OOM);
        }
        arg = m11ref(SWASHM_EXTERNREF, narrow);
        res = m9call(x, ia, "rt", &arg, 1, &out);
        EXPECT(res.status==SWASHM_OK && out.as.ref==narrow);

        res = swashm_instantiate(x, lb.module, 0, 0);
        if (i < 2) {
            EXPECT(res.status==SWASHM_OOM && !res.instance);
            continue;
        }
        EXPECT(res.status==SWASHM_OK && res.instance);
        if (res.instance) {
            arg = typed(SWASHM_I32);
            arg.as.i32 = 7;
            res = m9call(x, res.instance, "get", &arg, 1, &out);
            EXPECT(res.status==SWASHM_OK && out.as.i32==7);
        }
    }
}

// M12 (§11.8): a small young generation, so that Wasm's allocations run
// many minor collections, and a struct held only where the host put it
// with the API (a global, a table element, a grown table's elements, a
// new global's and a new table's initial values, an element of the
// instance's own table): each store remembers it while it is young, so
// every collection keeps it and updates the word. The region is the
// bounds' sum with gcyoung's own swashm_gcbytes.
static void test_m12(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Arena  scratch = {0, 0};
    swashm_Str    in      = {m11gcwasm, COUNT(m11gcwasm)};
    swashm_Module *m      = swashm_load(&perm, scratch, in, 0).module;
    EXPECT(m != 0);
    if (!m) {
        return;
    }
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.gcyoung = 4096;
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Type       any = SWASHM_ANYREF;
    swashm_ExternType hgt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_EXTERNREF,
                                   0, 0, 0);
    swashm_ExternType hft = limits(SWASHM_EXTERN_FUNC, 0, 0, 0, 0);
    swashm_ExternType agt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_ANYREF,
                                   0, 0, SWASHM_MUTABLE);
    swashm_ExternType att = limits(SWASHM_EXTERN_TABLE, SWASHM_ANYREF,
                                   2, 0, 0);
    hft.sig.params   = &any;
    hft.sig.results  = &any;
    hft.sig.nparams  = 1;
    hft.sig.nresults = 1;
    swashm_Size need = swashm_storebytes() + swashm_execbytes(&xc, &c) +
                       swashm_instancebytes(m, &c) +
                       swashm_externbytes(&hft, &c) +
                       swashm_externbytes(&hgt, &c) +
                       3*swashm_externbytes(&agt, &c) +
                       2*swashm_externbytes(&att, &c) +
                       6*8 + 8 +                    // tablegrow's block
                       swashm_gcbytes(4096, 4096, 256);
    swashm_Arena  r = region(need);
    swashm_Store *s = swashm_newstore(&r, &c);
    swashm_Exec  *x = s ? swashm_newexec(s, &xc) : 0;
    EXPECT(x != 0);
    if (!x) {
        return;
    }
    swashm_Val hxv = m11ref(SWASHM_EXTERNREF, swashm_externref(1ull<<40));
    swashm_Extern imports[2];
    imports[0] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s,
                     swashm_newfunctype(s, &any, 1, &any, 1), m11host, 0));
    imports[1] = ext(SWASHM_EXTERN_GLOBAL, swashm_newglobal(s, &hgt, hxv));
    swashm_Result res = swashm_instantiate(x, m, imports, 2);
    EXPECT(res.status==SWASHM_OK && res.instance);
    swashm_Global *ga = swashm_newglobal(s, &agt, typed(SWASHM_ANYREF));
    swashm_Table  *ta = swashm_newtable(s, &att, typed(SWASHM_ANYREF));
    EXPECT(ga && ta);
    if (!res.instance || !ga || !ta) {
        return;
    }
    swashm_Instance *inst = res.instance;
    swashm_Table    *own  = swashm_export(inst, S("t")).as.table;
    swashm_Func     *make = exportfunc(inst, "make");
    swashm_Func     *fx   = exportfunc(inst, "x");
    swashm_Func     *churn = exportfunc(inst, "churn");
    swashm_FuncType *ft   = swashm_functypeof(fx);
    swashm_Type      pt   = ft ? swashm_signature(ft).params[0] : 0;
    EXPECT(own && make && fx && churn && pt);
    if (!own || !make || !fx || !churn || !pt) {
        return;
    }

    // Each a fresh struct, young: made since the last collection
    swashm_Val obj[7];
    for (int i = 0; i < 7; i++) {
        swashm_Val v = i32v(100 + i);
        res = swashm_call(x, make, &v, 1, obj+i, 1);
        EXPECT(res.status == SWASHM_OK);
        EXPECT(swashm_gckind(s, obj[i].as.ref) == SWASHM_GC_STRUCT);
        obj[i] = m11ref(SWASHM_ANYREF, obj[i].as.ref);
    }
    EXPECT(swashm_globalset(ga, obj[0]) == SWASHM_OK);
    EXPECT(swashm_tableset(ta, 1, obj[1]) == SWASHM_OK);
    EXPECT(swashm_tablegrow(ta, 4, obj[2]) == 2);
    EXPECT(swashm_tableset(own, 3, obj[3]) == SWASHM_OK);
    swashm_Global *gn = swashm_newglobal(s, &agt, obj[4]);
    swashm_Table  *tn = swashm_newtable(s, &att, obj[5]);
    swashm_Global *gs = swashm_newglobal(s, &agt, typed(SWASHM_ANYREF));
    EXPECT(gn && tn && gs);
    if (!gn || !tn || !gs) {
        return;
    }
    EXPECT(swashm_globalset(gs, obj[6]) == SWASHM_OK);  // then made old
    swashm_Val i31 = m11ref(SWASHM_ANYREF, swashm_i31(-4));
    EXPECT(swashm_globalset(gs, i31) == SWASHM_OK);     //   by i31, so
    EXPECT(swashm_globalset(gs, obj[6]) == SWASHM_OK);  //   twice

    // About 2 MB of garbage: hundreds of minor collections, and majors
    for (int round = 0; round < 3; round++) {
        swashm_Val n = i32v(700);
        res = swashm_call(x, churn, &n, 1, 0, 0);
        EXPECT(res.status == SWASHM_OK);
        unsigned long long w[8] = {
            swashm_globalget(ga).as.ref, swashm_tableget(ta, 1).as.ref,
            swashm_tableget(ta, 2).as.ref, swashm_tableget(ta, 5).as.ref,
            swashm_tableget(own, 3).as.ref, swashm_globalget(gn).as.ref,
            swashm_tableget(tn, 1).as.ref, swashm_globalget(gs).as.ref,
        };
        int want[8] = {100, 101, 102, 102, 103, 104, 105, 106};
        for (int i = 0; i < 8; i++) {
            swashm_Val arg = m11ref(pt, w[i]);
            swashm_Val out;
            EXPECT(swashm_gckind(s, w[i]) == SWASHM_GC_STRUCT);
            res = swashm_call(x, fx, &arg, 1, &out, 1);
            EXPECT(res.status==SWASHM_OK && out.as.i32==want[i]);
        }
        EXPECT(w[2] == w[3]);               // one object, moved once
    }
}

// M12 (embedding.md §5): a bulk op on an old array whose young words
// won't fit the store buffer collects first and stops once more, for the
// collection. A host that grants exactly need each time still finishes,
// and no stop after such a grant has spent nothing: the second pays for
// the collection with the fuel there was. need.wat:
//   (type $s (struct (field i32)))  (type $bytes (array (mut i8)))
//   (type $refs (array (mut anyref)))
//   "mkarr" n: array.new_default $refs n; "make" v: struct.new $s v;
//   "churn" n: n times a 1000-byte $bytes; "afill" a v: array.fill a
//   with v over its whole length; "first" a: a[0]'s field.
static unsigned char m12needwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x1e, 0x07, 0x5f,
    0x01, 0x7f, 0x00, 0x5e, 0x78, 0x01, 0x5e, 0x6e, 0x01, 0x60, 0x01, 0x7f,
    0x01, 0x6e, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x02, 0x6e, 0x6e, 0x00, 0x60,
    0x01, 0x6e, 0x01, 0x7f, 0x03, 0x06, 0x05, 0x03, 0x03, 0x04, 0x05, 0x06,
    0x07, 0x28, 0x05, 0x05, 0x6d, 0x6b, 0x61, 0x72, 0x72, 0x00, 0x00, 0x04,
    0x6d, 0x61, 0x6b, 0x65, 0x00, 0x01, 0x05, 0x63, 0x68, 0x75, 0x72, 0x6e,
    0x00, 0x02, 0x05, 0x61, 0x66, 0x69, 0x6c, 0x6c, 0x00, 0x03, 0x05, 0x66,
    0x69, 0x72, 0x73, 0x74, 0x00, 0x04, 0x0a, 0x57, 0x05, 0x07, 0x00, 0x20,
    0x00, 0xfb, 0x07, 0x02, 0x0b, 0x07, 0x00, 0x20, 0x00, 0xfb, 0x00, 0x00,
    0x0b, 0x17, 0x00, 0x03, 0x40, 0x41, 0xe8, 0x07, 0xfb, 0x07, 0x01, 0x1a,
    0x20, 0x00, 0x41, 0x01, 0x6b, 0x21, 0x00, 0x20, 0x00, 0x0d, 0x00, 0x0b,
    0x0b, 0x19, 0x01, 0x01, 0x64, 0x02, 0x20, 0x00, 0xfb, 0x16, 0x02, 0x21,
    0x02, 0x20, 0x02, 0x41, 0x00, 0x20, 0x01, 0x20, 0x02, 0xfb, 0x0f, 0xfb,
    0x10, 0x02, 0x0b, 0x13, 0x00, 0x20, 0x00, 0xfb, 0x16, 0x02, 0x41, 0x00,
    0xfb, 0x0b, 0x02, 0xfb, 0x16, 0x00, 0xfb, 0x02, 0x00, 0x00, 0x0b, 0x00,
    0x28, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x02, 0x06, 0x01, 0x03, 0x01, 0x02,
    0x01, 0x61, 0x03, 0x06, 0x01, 0x02, 0x01, 0x00, 0x01, 0x6c, 0x04, 0x11,
    0x03, 0x00, 0x01, 0x73, 0x01, 0x05, 0x62, 0x79, 0x74, 0x65, 0x73, 0x02,
    0x04, 0x72, 0x65, 0x66, 0x73,
};

static void test_m12need(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Module *m = load(m12needwasm, COUNT(m12needwasm));
    if (!m) {
        return;
    }
    swashm_Arena  r = region(8<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = s ? swashm_newexec(s, 0) : 0;
    EXPECT(x != 0);
    if (!x) {
        return;
    }
    swashm_Result res = swashm_instantiate(x, m, 0, 0);
    EXPECT(res.status==SWASHM_OK && res.instance);
    if (!res.instance) {
        return;
    }
    swashm_Instance *inst = res.instance;

    // An array of 20,000 references, made old by a minor collection
    swashm_Val arg = i32v(20000);
    swashm_Val arr;
    res = m9call(x, inst, "mkarr", &arg, 1, &arr);
    EXPECT(res.status == SWASHM_OK);
    int root = swashm_root(s, arr.as.ref);
    EXPECT(root != 0);
    arg = i32v(600);                        // 600 KB > gcyoung's default
    res = swashm_call(x, exportfunc(inst, "churn"), &arg, 1, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Val obj;                         // young
    arg = i32v(5);
    res = m9call(x, inst, "make", &arg, 1, &obj);
    EXPECT(res.status == SWASHM_OK);

    swashm_Val args[2] = {
        m11ref(SWASHM_ANYREF, swashm_rootget(s, root)),
        m11ref(SWASHM_ANYREF, obj.as.ref),
    };
    swashm_setfuel(x, 3);
    res = swashm_call(x, exportfunc(inst, "afill"), args, 2, 0, 0);
    int       stops   = 0;
    long long granted = 0;
    while (res.status==SWASHM_OUTOFFUEL && res.resumable && stops<16) {
        EXPECT(res.need > 0);
        EXPECT(!stops || swashm_fuel(x)<granted);
        granted = res.need;
        swashm_setfuel(x, granted);
        res = swashm_resume(x);
        stops++;
    }
    EXPECT(res.status==SWASHM_OK && stops>=3);

    swashm_setfuel(x, SWASHM_FUELMAX);

    swashm_Val out;
    arg = m11ref(SWASHM_ANYREF, swashm_rootget(s, root));
    res = m9call(x, inst, "first", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5);
    swashm_unroot(s, root);
}

// Values of a function type that refers to its own rec group (the review
// of 2026-12-23): GC references that wait in a call stopped at its
// entry, in a host call that yields, and in an exception the host made,
// while other calls collect. ownrec.wat:
//   (rec (type $s (struct (field i32)))
//        (type $f (func (param (ref null $s)) (result i32)))
//        (type $e (func (param (ref null $s)))))
//   (type $junk (array i32))
//   (import "env" "h" (func $h (type $f)))  (tag (export "e") (type $e))
//   "make" v: a dead $junk, then struct.new $s v; "churn": 1.25 MiB of
//   $junk, every element 0x55555, so that a stale word reads that;
//   "get" (type $f): its argument's field; "via": $h of its argument.
static unsigned char ownrecwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x24, 0x05, 0x4e,
    0x03, 0x5f, 0x01, 0x7f, 0x00, 0x60, 0x01, 0x63, 0x00, 0x01, 0x7f, 0x60,
    0x01, 0x63, 0x00, 0x00, 0x5e, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x63,
    0x00, 0x60, 0x00, 0x00, 0x60, 0x01, 0x63, 0x00, 0x01, 0x7f, 0x02, 0x09,
    0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x01, 0x03, 0x05, 0x04,
    0x04, 0x05, 0x01, 0x06, 0x0d, 0x03, 0x01, 0x00, 0x02, 0x07, 0x20, 0x05,
    0x01, 0x65, 0x04, 0x00, 0x04, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x01, 0x05,
    0x63, 0x68, 0x75, 0x72, 0x6e, 0x00, 0x02, 0x03, 0x67, 0x65, 0x74, 0x00,
    0x03, 0x03, 0x76, 0x69, 0x61, 0x00, 0x04, 0x0a, 0x44, 0x04, 0x12, 0x00,
    0x41, 0xd5, 0xaa, 0x15, 0x41, 0xe4, 0x00, 0xfb, 0x06, 0x03, 0x1a, 0x20,
    0x00, 0xfb, 0x00, 0x00, 0x0b, 0x1f, 0x01, 0x01, 0x7f, 0x03, 0x40, 0x41,
    0xd5, 0xaa, 0x15, 0x41, 0xe8, 0x07, 0xfb, 0x06, 0x03, 0x1a, 0x20, 0x00,
    0x41, 0x01, 0x6a, 0x22, 0x00, 0x41, 0xc0, 0x02, 0x49, 0x0d, 0x00, 0x0b,
    0x0b, 0x08, 0x00, 0x20, 0x00, 0xfb, 0x02, 0x00, 0x00, 0x0b, 0x06, 0x00,
    0x20, 0x00, 0x10, 0x00, 0x0b,
};

static swashm_Store    *ownrecstore;
static swashm_Exec     *ownrecx2;       // another exec
static swashm_Instance *ownrecinst;
static swashm_Tag      *ownrectag;
static swashm_Val       ownrecarg;      // $h's argument when called
static int              ownrecwant;     // and its field

static int ownrecget(swashm_Exec *x, swashm_Val v)
{
    swashm_Val    out = i32v(0);
    swashm_Result r   = m9call(x, ownrecinst, "get", &v, 1, &out);
    EXPECT(r.status == SWASHM_OK);
    return out.as.i32;
}

static void ownrecchurn(swashm_Exec *x)
{
    swashm_Result r = swashm_call(x, exportfunc(ownrecinst, "churn"),
                                  0, 0, 0, 0);
    EXPECT(r.status == SWASHM_OK);
}

// Collects under its argument and an exception that holds it, yields,
// and when resumed returns the argument's field.
static int ownrechost(swashm_Call *call)
{
    swashm_Val v = ownrecarg;
    if (call->resumed) {
        v.as.ref = call->slots[0];
        call->slots[0] = (unsigned)ownrecget(call->exec, v);
        return SWASHM_OK;
    }
    unsigned long long e = swashm_newexn(ownrecstore, ownrectag, &v, 1);
    ownrecchurn(call->exec);
    EXPECT(e && swashm_exnargs(ownrecstore, e, &v, 1)==1);
    EXPECT(ownrecget(call->exec, v) == ownrecwant);
    return SWASHM_YIELDED;
}

static void test_ownrec(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Module *m = load(ownrecwasm, COUNT(ownrecwasm));
    if (!m) {
        return;
    }
    swashm_Arena  r = region(8<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = s ? swashm_newexec(s, 0) : 0;
    ownrecstore = s;
    ownrecx2    = s ? swashm_newexec(s, 0) : 0;
    EXPECT(x && ownrecx2);
    if (!x || !ownrecx2) {
        return;
    }
    swashm_FuncType *t   = swashm_importtype(s, m, 0);
    swashm_Func     *h   = swashm_newfunc(s, t, ownrechost, 0);
    swashm_Extern    imp = ext(SWASHM_EXTERN_FUNC, h);
    swashm_Result    res = swashm_instantiate(x, m, &imp, 1);
    EXPECT(h && res.status==SWASHM_OK && res.instance);
    if (!res.instance) {
        return;
    }
    ownrecinst = res.instance;
    ownrectag  = swashm_export(ownrecinst, S("e")).as.tag;

    // Three calls that stop with the argument in their hands: at the
    // entry of a Wasm function, and in $h, called by Wasm and by us
    swashm_Func *funcs[3] = {
        exportfunc(ownrecinst, "get"), exportfunc(ownrecinst, "via"), h,
    };
    for (int i = 0; i < 3; i++) {
        ownrecwant = 42 + i;
        swashm_Val v   = i32v(ownrecwant);
        swashm_Val out = i32v(0);
        res = m9call(x, ownrecinst, "make", &v, 1, &ownrecarg);
        EXPECT(res.status == SWASHM_OK);
        swashm_setfuel(x, i ? SWASHM_FUELMAX : 0);
        res = swashm_call(x, funcs[i], &ownrecarg, 1, &out, 1);
        EXPECT(res.status == (i ? SWASHM_YIELDED : SWASHM_OUTOFFUEL));
        EXPECT(res.resumable);
        ownrecchurn(ownrecx2);
        swashm_setfuel(x, SWASHM_FUELMAX);
        res = swashm_resume(x);
        EXPECT(res.status==SWASHM_OK && out.as.i32==ownrecwant);
    }
}

// Only a module that can make GC words fixes a store's mode (fix design
// v1, §11.8): one loaded with features 0 that has no struct or array
// type and no GC instruction shares a store with one loaded without GC,
// either way round, as in 0.1.1 (§2.5). A GC instruction or a struct
// type fixes the GC mode, and a module without GC then fixes the plain
// one: the other kind is refused, changing nothing.
static void test_m11mix(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Module *dflt = loadf(addwasm, COUNT(addwasm), 0);
    swashm_Module *v2   = loadf(addwasm, COUNT(addwasm), SWASHM_F_V2);
    swashm_Module *ops  = loadf(m11nocagewasm, COUNT(m11nocagewasm), 0);
    swashm_Module *recs = loadf(m11structwasm, COUNT(m11structwasm), 0);
    if (!dflt || !v2 || !ops || !recs) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 4<<10;
    xc.frames = 8;
    for (int k = 0; k < 4; k++) {
        swashm_Arena   r  = region(1<<20);
        swashm_Store  *s  = swashm_newstore(&r, 0);
        swashm_Exec   *x  = s ? swashm_newexec(s, &xc) : 0;
        swashm_Module *gc = k&2 ? recs : ops;
        EXPECT(x != 0);
        if (!x) {
            return;
        }
        EXPECT(swashm_instantiate(x, dflt, 0, 0).status == SWASHM_OK);
        if (k & 1) {
            EXPECT(swashm_instantiate(x, v2, 0, 0).status == SWASHM_OK);
            EXPECT(swashm_instantiate(x, dflt, 0, 0).status == SWASHM_OK);
            EXPECT(swashm_instantiate(x, gc, 0, 0).status == SWASHM_BADCALL);
        } else {
            EXPECT(swashm_instantiate(x, gc, 0, 0).status == SWASHM_OK);
            EXPECT(swashm_instantiate(x, dflt, 0, 0).status == SWASHM_OK);
            EXPECT(swashm_instantiate(x, v2, 0, 0).status == SWASHM_BADCALL);
        }
    }
}

static void test_m11(void)
{
    // i31 words are pure; null, i31 and host words need no heap
    EXPECT(swashm_i31(5)==11 && swashm_i31(-1)==0xffffffffu);
    EXPECT(swashm_i31value(swashm_i31(-5), 1) == -5);
    EXPECT(swashm_i31value(swashm_i31(-5), 0) == 0x7ffffffb);
    EXPECT(swashm_i31value(swashm_i31(1<<30), 1) == -(1<<30));
    swashm_Arena  r0 = region(1<<16);
    swashm_Store *s0 = swashm_newstore(&r0, 0);
    EXPECT(s0);
    EXPECT(swashm_gckind(s0, 0) == SWASHM_GC_NULL);
    EXPECT(swashm_gckind(s0, swashm_i31(7)) == SWASHM_GC_I31);
    EXPECT(swashm_gckind(s0, swashm_externref(42)) == SWASHM_GC_HOST);
    EXPECT(swashm_gckind(s0, 8) == -1 && swashm_gckind(0, 0) == -1);
    EXPECT(!swashm_root(s0, 8) && !swashm_root(0, 0));
    EXPECT(!swashm_rootget(s0, 1) && !swashm_rootget(s0, -1));
    swashm_unroot(s0, 1);                   // not a root: nothing
    EXPECT(swashm_gcbytes(-1, 0, 0)==-1 && swashm_gcbytes(0, -1, 0)==-1);
    EXPECT(swashm_gcbytes(0, 0, -1) == -1);
    {
        // The header's sizing: a 64 KiB pad, twice the live bytes and
        // the young generation, then about 1/13 of that cage (1/26 with
        // M11's 8-byte granules) and 16 KiB for the collector
        swashm_Size live = (swashm_Size)1 << 24;
        swashm_Size cage = 65536 + 2*live + 8;
        swashm_Size extra = swashm_gcbytes(live, 8, 0) - cage - 16384;
        EXPECT((extra>cage/14 && extra<cage/12) ||
               (extra>cage/27 && extra<cage/25));
    }
    {
        // gcyoung (M12) adds its bytes and their share of the reserve,
        // rounded up as the config's is; 0 is the default, more than 4
        // KiB
        swashm_Size y = (swashm_Size)1 << 19;
        swashm_Size d = swashm_gcbytes(4096, 2*y, 64) -
                        swashm_gcbytes(4096, y, 64);
        EXPECT(d>y+y/27 && d<y+y/12);
        EXPECT(swashm_gcbytes(0, 1, 0) == swashm_gcbytes(0, 8, 0));
        EXPECT(swashm_gcbytes(0, 1, 0) < swashm_gcbytes(0, 9, 0));
        EXPECT(swashm_gcbytes(0, 0, 0) > swashm_gcbytes(0, 4096, 0));
        EXPECT(swashm_gcbytes(0, (swashm_Size)((size_t)-1 >> 1), 0) > 0);
    }

    // gcyoung sizes the young generation (M12): any value is accepted
    swashm_Config yc;
    memset(&yc, 0, sizeof(yc));
    yc.gcyoung = 1;
    swashm_Arena ry = region(swashm_storebytes());
    EXPECT(swashm_newstore(&ry, &yc) && ry.beg==ry.end);
    EXPECT(swashm_execbytes(0, &yc) > 0);

    // GC types on host globals and tables, in any store
    swashm_ExternType ga = limits(SWASHM_EXTERN_GLOBAL, SWASHM_ANYREF, 0, 0,
                                  SWASHM_MUTABLE);
    swashm_Global *hg = swashm_newglobal(s0, &ga, typed(SWASHM_ANYREF));
    EXPECT(hg && !swashm_globalget(hg).as.ref);
    EXPECT(swashm_globalset(hg, m11ref(SWASHM_ANYREF, 8)) == SWASHM_BADCALL);
    swashm_ExternType gs = limits(SWASHM_EXTERN_GLOBAL,
                                  SWASHM_STRUCTREF|SWASHM_NONNULL, 0, 0, 0);
    EXPECT(!swashm_newglobal(s0, &gs, typed(gs.type)));
    swashm_ExternType ta = limits(SWASHM_EXTERN_TABLE, SWASHM_EQREF, 3, 0, 0);
    swashm_Table *ht = swashm_newtable(s0, &ta, typed(SWASHM_EQREF));
    EXPECT(ht && swashm_tablesize(ht)==3 && !swashm_tableget(ht, 2).as.ref);

    EXPECT(swashm_gcbytes(0, 0, 0) > 0);
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        printf("api: M11 GC heap absent: GC instantiation not tested\n");
        return;
    }
    EXPECT(swashm_globalset(hg, m11ref(SWASHM_ANYREF, swashm_i31(-3))) ==
           SWASHM_OK);
    EXPECT(swashm_globalget(hg).as.ref == swashm_i31(-3));
    int ri = swashm_root(s0, swashm_i31(4));
    int rn = swashm_root(s0, 0);
    EXPECT(ri>=1 && rn>=1 && ri!=rn);
    EXPECT(swashm_rootget(s0, ri) == swashm_i31(4));
    EXPECT(!swashm_rootget(s0, rn));
    swashm_unroot(s0, ri);
    swashm_unroot(s0, rn);

    swashm_Arena      scratch = {0, 0};
    swashm_Str        in      = {m11gcwasm, COUNT(m11gcwasm)};
    swashm_Load       ld      = swashm_load(&perm, scratch, in, 0);
    EXPECT(ld.module);
    if (!ld.module) {
        printf("api: M11 GC modules fail to load: %.*s\n",
               (int)ld.message.len, (char *)ld.message.data);
        return;
    }
    swashm_Module *m = ld.module;

    // A region of the bounds' sum (§3.8): the heap's at 4 KiB live
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Type       any = SWASHM_ANYREF;
    swashm_ExternType hgt = limits(SWASHM_EXTERN_GLOBAL, SWASHM_EXTERNREF,
                                   0, 0, 0);
    swashm_ExternType hft = limits(SWASHM_EXTERN_FUNC, 0, 0, 0, 0);
    hft.sig.params   = &any;
    hft.sig.results  = &any;
    hft.sig.nparams  = 1;
    hft.sig.nresults = 1;
    swashm_Size need = swashm_storebytes() + swashm_execbytes(&xc, 0) +
                       swashm_instancebytes(m, 0) +
                       swashm_externbytes(&hft, 0) +   // with its type
                       swashm_externbytes(&hgt, 0) +
                       swashm_gcbytes(4096, 0, 256);
    swashm_Arena  r = region(need);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    EXPECT(s && x);
    if (!x) {
        return;
    }
    swashm_Val hxv = m11ref(SWASHM_EXTERNREF, swashm_externref(1ull<<40));
    swashm_Extern imports[2];
    imports[0] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s,
                     swashm_newfunctype(s, &any, 1, &any, 1), m11host, 0));
    imports[1] = ext(SWASHM_EXTERN_GLOBAL, swashm_newglobal(s, &hgt, hxv));
    EXPECT(imports[0].as.ptr && imports[1].as.ptr);
    swashm_Result res = swashm_instantiate(x, m, imports, 2);
    EXPECT(res.status==SWASHM_OK && res.instance);
    if (!res.instance) {
        printf("api: M11 instantiate: %.*s\n", (int)res.message.len,
               (char *)res.message.data);
        return;
    }
    swashm_Instance *inst = res.instance;

    // Globals made by constant expressions at instantiation
    unsigned long long g = m11global(inst, "g");
    EXPECT(swashm_gckind(s, g) == SWASHM_GC_STRUCT);
    EXPECT(swashm_gckind(s, m11global(inst, "b")) == SWASHM_GC_ARRAY);
    EXPECT(m11global(inst, "a") == swashm_i31(-5));
    EXPECT(m11global(inst, "e") == swashm_i31(3));
    EXPECT(swashm_gckind(s, m11global(inst, "bx")) == SWASHM_GC_HOST);
    EXPECT(m11global(inst, "ub") == hxv.as.ref);
    swashm_Table *t = swashm_export(inst, S("t")).as.table;
    EXPECT(t && swashm_gckind(s, swashm_tableget(t, 0).as.ref) ==
                SWASHM_GC_STRUCT);
    EXPECT(t && swashm_tableget(t, 1).as.ref==swashm_i31(9));
    EXPECT(t && !swashm_tableget(t, 3).as.ref);

    swashm_Func *fx = exportfunc(inst, "x");
    swashm_Func *fy = exportfunc(inst, "y");
    swashm_Val   arg = m11ref(SWASHM_ANYREF, g), out;
    swashm_FuncType *ft = swashm_functypeof(fx);
    arg.type = ft ? swashm_signature(ft).params[0] : 0;
    swashm_Type pt = arg.type;
    res = swashm_call(x, fx, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
    res = swashm_call(x, fy, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i64==-2);
    swashm_Val i = i32v(2);
    res = swashm_call(x, exportfunc(inst, "byte"), &i, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==44);
    res = swashm_call(x, exportfunc(inst, "segsame"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);

    // Checked at the boundary: not an object, or not of the type
    swashm_Val bad = m11ref(pt, 8);
    EXPECT(swashm_call(x, fx, &bad, 1, &out, 1).status == SWASHM_BADCALL);
    bad.as.ref = m11global(inst, "b");      // an array for a struct
    EXPECT(swashm_call(x, fx, &bad, 1, &out, 1).status == SWASHM_BADCALL);
    bad.as.ref = 0;                         // null for (ref $pt)
    EXPECT(swashm_call(x, fx, &bad, 1, &out, 1).status == SWASHM_BADCALL);

    // A result is valid until Wasm next runs; a root keeps it for good
    swashm_Val seven = i32v(77);
    res = swashm_call(x, exportfunc(inst, "make"), &seven, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && swashm_gckind(s, out.as.ref)==
                                    SWASHM_GC_STRUCT);
    int rm = swashm_root(s, out.as.ref);
    int rg = swashm_root(s, g);
    EXPECT(rm>=1 && rg>=1 && rm!=rg);
    swashm_Val n = i32v(20000);             // 20 MB made: collections
    res = swashm_call(x, exportfunc(inst, "churn"), &n, 1, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    arg.as.ref = swashm_rootget(s, rm);
    res = swashm_call(x, fx, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==77);
    arg.as.ref = swashm_rootget(s, rg);
    EXPECT(arg.as.ref == m11global(inst, "g"));     // moved together
    res = swashm_call(x, fy, &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i64==-2);
    swashm_unroot(s, rm);
    EXPECT(!swashm_rootget(s, rm));
    swashm_unroot(s, rg);
    EXPECT(swashm_call(x, exportfunc(inst, "x"), &arg, 1, &out, 1).status
           == SWASHM_OK);

    // A host function's GC results are checked
    swashm_Func *fid = exportfunc(inst, "id");
    swashm_Val   av  = m11ref(SWASHM_ANYREF, m11global(inst, "g"));
    res = swashm_call(x, fid, &av, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.ref==m11seen);
    EXPECT(swashm_gckind(s, out.as.ref) == SWASHM_GC_STRUCT);
    m11mode = 1;
    res = swashm_call(x, fid, &av, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
    m11mode = 0;

    // The store is a GC store now: a module without GC is refused
    swashm_Module *plain = loadf(addwasm, COUNT(addwasm),
                                 SWASHM_F_V3 & ~SWASHM_F_GC);
    EXPECT(swashm_instantiate(x, plain, 0, 0).status == SWASHM_BADCALL);

    // OOM in an initializer traps, past gcmax
    swashm_Str    bin = {m11bigwasm, COUNT(m11bigwasm)};
    swashm_Module *mb = swashm_load(&perm, scratch, bin, 0).module;
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.gcmax = 1<<20;
    swashm_Arena  rb = region(4<<20);
    swashm_Store *sb = swashm_newstore(&rb, &c);
    swashm_Exec  *xb = swashm_newexec(sb, &xc);
    EXPECT(mb && xb);
    if (mb && xb) {
        res = swashm_instantiate(xb, mb, 0, 0);
        EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_HOST);
        EXPECT(streq(res.message, "out of memory in an initializer"));
    }
}
#endif

#if SWASHM_API_EXEC
// Region sizing (§3.8), through the header alone: a region of exactly
// the bounds' sum holds a store, an exec, the host's externs made at
// importswasm's import types, a linker defining them, and two
// instances, the second made after a thousand calls, which take nothing.
// M13: the host's GC API: module type shapes, store types for host
// signatures, import types, numeric array views, host-made arrays, and
// the cage hook. m13.wat:
//   (type $bytes (array (mut i8)))  (type $ints (array i32))
//   (type $refs (array (mut anyref)))  (type $nn (array (ref $bytes)))
//   (rec (type $pair (struct (field i32) (field i64)))
//        (type $cb (func (param (ref null $bytes)) (result i32))))
//   (type $vecs (array (mut v128)))  (type $shorts (array i16))
//   (import "env" "fill" (func $fill (type $cb)))
//   (import "env" "make" (func $make (param i32) (result (ref $bytes))))
//   "sum" adds a $bytes' elements, unsigned; "mk" makes a $bytes of n
//   zeros; "callfill" passes its $bytes to $fill; "summake" sums what
//   $make makes; "ints" makes the $ints [10 20 30] and "intat" reads
//   one; "pair" makes a $pair; "churn" makes n 1000-byte $bytes.
static unsigned char m13wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x48, 0x0e, 0x5e,
    0x78, 0x01, 0x5e, 0x7f, 0x00, 0x5e, 0x6e, 0x01, 0x5e, 0x64, 0x00, 0x00,
    0x4e, 0x02, 0x5f, 0x02, 0x7f, 0x00, 0x7e, 0x00, 0x60, 0x01, 0x63, 0x00,
    0x01, 0x7f, 0x5e, 0x7b, 0x01, 0x5e, 0x77, 0x00, 0x60, 0x01, 0x7f, 0x01,
    0x64, 0x00, 0x60, 0x01, 0x63, 0x00, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x01,
    0x7f, 0x60, 0x00, 0x01, 0x64, 0x01, 0x60, 0x02, 0x64, 0x01, 0x7f, 0x01,
    0x7f, 0x60, 0x00, 0x01, 0x64, 0x04, 0x60, 0x01, 0x7f, 0x00, 0x02, 0x17,
    0x02, 0x03, 0x65, 0x6e, 0x76, 0x04, 0x66, 0x69, 0x6c, 0x6c, 0x00, 0x05,
    0x03, 0x65, 0x6e, 0x76, 0x04, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x08, 0x03,
    0x09, 0x08, 0x09, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x07, 0x3f,
    0x08, 0x03, 0x73, 0x75, 0x6d, 0x00, 0x02, 0x02, 0x6d, 0x6b, 0x00, 0x03,
    0x08, 0x63, 0x61, 0x6c, 0x6c, 0x66, 0x69, 0x6c, 0x6c, 0x00, 0x04, 0x07,
    0x73, 0x75, 0x6d, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x05, 0x04, 0x69, 0x6e,
    0x74, 0x73, 0x00, 0x06, 0x05, 0x69, 0x6e, 0x74, 0x61, 0x74, 0x00, 0x07,
    0x04, 0x70, 0x61, 0x69, 0x72, 0x00, 0x08, 0x05, 0x63, 0x68, 0x75, 0x72,
    0x6e, 0x00, 0x09, 0x0a, 0x7b, 0x08, 0x2a, 0x01, 0x02, 0x7f, 0x02, 0x40,
    0x03, 0x40, 0x20, 0x01, 0x20, 0x00, 0xfb, 0x0f, 0x4f, 0x0d, 0x01, 0x20,
    0x02, 0x20, 0x00, 0x20, 0x01, 0xfb, 0x0d, 0x00, 0x6a, 0x21, 0x02, 0x20,
    0x01, 0x41, 0x01, 0x6a, 0x21, 0x01, 0x0c, 0x00, 0x0b, 0x0b, 0x20, 0x02,
    0x0b, 0x07, 0x00, 0x20, 0x00, 0xfb, 0x07, 0x00, 0x0b, 0x06, 0x00, 0x20,
    0x00, 0x10, 0x00, 0x0b, 0x08, 0x00, 0x20, 0x00, 0x10, 0x01, 0x10, 0x02,
    0x0b, 0x0c, 0x00, 0x41, 0x0a, 0x41, 0x14, 0x41, 0x1e, 0xfb, 0x08, 0x01,
    0x03, 0x0b, 0x09, 0x00, 0x20, 0x00, 0x20, 0x01, 0xfb, 0x0b, 0x01, 0x0b,
    0x09, 0x00, 0x41, 0x01, 0x42, 0x02, 0xfb, 0x00, 0x04, 0x0b, 0x15, 0x00,
    0x03, 0x40, 0x41, 0xe8, 0x07, 0xfb, 0x07, 0x00, 0x1a, 0x20, 0x00, 0x41,
    0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x00, 0x6f, 0x04, 0x6e,
    0x61, 0x6d, 0x65, 0x01, 0x0d, 0x02, 0x00, 0x04, 0x66, 0x69, 0x6c, 0x6c,
    0x01, 0x04, 0x6d, 0x61, 0x6b, 0x65, 0x02, 0x11, 0x02, 0x02, 0x03, 0x00,
    0x01, 0x61, 0x01, 0x01, 0x69, 0x02, 0x01, 0x73, 0x09, 0x01, 0x00, 0x01,
    0x6e, 0x03, 0x14, 0x02, 0x02, 0x02, 0x00, 0x04, 0x64, 0x6f, 0x6e, 0x65,
    0x01, 0x04, 0x6e, 0x65, 0x78, 0x74, 0x09, 0x01, 0x00, 0x01, 0x6c, 0x04,
    0x30, 0x08, 0x00, 0x05, 0x62, 0x79, 0x74, 0x65, 0x73, 0x01, 0x04, 0x69,
    0x6e, 0x74, 0x73, 0x02, 0x04, 0x72, 0x65, 0x66, 0x73, 0x03, 0x02, 0x6e,
    0x6e, 0x04, 0x04, 0x70, 0x61, 0x69, 0x72, 0x05, 0x02, 0x63, 0x62, 0x06,
    0x04, 0x76, 0x65, 0x63, 0x73, 0x07, 0x06, 0x73, 0x68, 0x6f, 0x72, 0x74,
    0x73,
};

static swashm_Store *m13store;
static swashm_Type   m13bytes;          // (ref $bytes) in m13store
static int           m13root;           // make roots its array when set
static int           m13status;         // newarray's last status
static int           m13calls;

// $fill: write 1, 2, 3, ... into the array, return its length.
static int m13fill(swashm_Call *call)
{
    swashm_ArrayView v = swashm_arrayview(m13store, call->slots[0]);
    EXPECT(v.data && v.size==1 && v.mut);
    for (swashm_Size i = 0; v.data && i < v.len; i++) {
        ((unsigned char *)v.data)[i] = (unsigned char)(i + 1);
    }
    call->slots[0] = (unsigned)v.len;
    return SWASHM_OK;
}

// $make: a new $bytes of n elements, each i & 0x7f.
static int m13make(swashm_Call *call)
{
    m13calls++;
    swashm_Size   n = (int)(unsigned)call->slots[0];
    swashm_Object o = swashm_newarray(call, m13bytes, n);
    m13status = o.status;
    if (o.status) {
        EXPECT(!o.word);
        return o.status;
    }
    swashm_ArrayView v = swashm_arrayview(m13store, o.word);
    EXPECT(v.data && v.len==n && v.size==1 && v.mut);
    for (swashm_Size i = 0; v.data && i < v.len; i++) {
        EXPECT(!((unsigned char *)v.data)[i]);          // zeroed
        ((unsigned char *)v.data)[i] = (unsigned char)(i & 0x7f);
    }
    if (m13root) {
        m13root = swashm_root(m13store, o.word);
        EXPECT(m13root > 0);
    }
    call->slots[0] = o.word;
    return SWASHM_OK;
}

static int m13sum(swashm_Size n)
{
    int s = 0;
    for (swashm_Size i = 0; i < n; i++) {
        s += (int)(i & 0x7f);
    }
    return s;
}

// The cage hook: reserves with malloc, marks what isn't committed, and
// refuses commits past m13hooklimit (when set).
static unsigned char *m13block;
static swashm_Size    m13blocklen;
static swashm_Size    m13committed;
static swashm_Size    m13hooklimit;
static int            m13hookfrees;
static int            m13hookrefuse;     // refuse the reservation

static void *m13hook(void *ctx, void *ptr, swashm_Size old,
                     swashm_Size size, swashm_Size max)
{
    EXPECT(ctx == &m13hookfrees);
    if (!ptr) {
        EXPECT(!old && size>0 && size<=max);
        if (m13hookrefuse) {
            return 0;
        }
        unsigned char *b = (unsigned char *)malloc((size_t)max);
        if (!b) {
            return 0;
        }
        memset(b, 0xa5, (size_t)(max - size));
        memset(b + (max - size), 0, (size_t)size);
        m13block     = b;
        m13blocklen  = max;
        m13committed = size;
        return b;
    }
    EXPECT(ptr==m13block && max==m13blocklen && old==m13committed);
    if (!size) {
        free(ptr);
        m13block = 0;
        m13hookfrees++;
        return 0;
    }
    EXPECT(size>old && size<=max);
    if (m13hooklimit && size>m13hooklimit) {
        return 0;
    }
    memset(m13block + (max - size), 0, (size_t)(size - old));
    m13committed = size;
    return ptr;
}

// Have the cage's bytes below the committed top stayed untouched?
static int m13untouched(void)
{
    for (swashm_Size i = 0; i < m13blocklen-m13committed; i++) {
        if (m13block[i] != 0xa5) {
            return 0;
        }
    }
    return 1;
}

// Instantiate m13 in s with fill and make, the latter typed with
// swashm_storetype; 0 on failure, with the status in *status.
static swashm_Instance *m13inst(swashm_Exec *x, swashm_Module *m,
                                int *status)
{
    swashm_Store    *s    = m13store;
    swashm_FuncType *cb   = swashm_importtype(s, m, 0);
    swashm_Type      p    = SWASHM_I32;
    m13bytes = swashm_storetype(s, m, 0, 0);
    swashm_FuncType *mt   = swashm_newfunctype(s, &p, 1, &m13bytes, 1);
    swashm_Func     *fill = swashm_newfunc(s, cb, m13fill, 0);
    swashm_Func     *make = swashm_newfunc(s, mt, m13make, 0);
    EXPECT(cb && m13bytes && mt && fill && make);
    EXPECT(mt == swashm_importtype(s, m, 1));      // equivalent: one type
    swashm_Extern imports[2] = {ext(SWASHM_EXTERN_FUNC, fill),
                                ext(SWASHM_EXTERN_FUNC, make)};
    swashm_Result r = swashm_instantiate(x, m, imports, 2);
    *status = r.status;
    return r.instance;
}

// A module of n distinct function types, type i taking i+1 i32s and
// nothing else, built in buf: its type registry is most of its
// instancebytes, for test_m13's sizing.
static swashm_Str m13types(unsigned char *buf, int n)
{
    int len = 0, body = 1;              // the vector's count, one byte
    for (int i = 0; i < n; i++) {
        body += 4 + i;                  // 0x60, count, params, results
    }
    unsigned char head[] = {0, 'a', 's', 'm', 1, 0, 0, 0, 1};
    memcpy(buf, head, sizeof(head));
    len = (int)sizeof(head);
    for (unsigned v = (unsigned)body;; v >>= 7) {   // the section's size
        buf[len++] = (unsigned char)(v>=0x80 ? (v & 0x7f) | 0x80 : v);
        if (v < 0x80) {
            break;
        }
    }
    buf[len++] = (unsigned char)n;
    for (int i = 0; i < n; i++) {
        buf[len++] = 0x60;
        buf[len++] = (unsigned char)(i + 1);
        memset(buf+len, 0x7f, (size_t)(i + 1));
        len += i + 1;
        buf[len++] = 0;
    }
    swashm_Str r = {buf, len};
    return r;
}

static void test_m13(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Arena  scratch = {0, 0};
    swashm_Str    in      = {m13wasm, COUNT(m13wasm)};
    swashm_Module *m      = swashm_load(&perm, scratch, in, 0).module;
    EXPECT(m != 0);
    if (!m) {
        return;
    }

    // Module type shapes
    swashm_TypeInfo ti = swashm_moduletype(m, 0);
    EXPECT(ti.kind==SWASHM_DEF_ARRAY && ti.mut && ti.elem==SWASHM_I8);
    ti = swashm_moduletype(m, 1);
    EXPECT(ti.kind==SWASHM_DEF_ARRAY && !ti.mut && ti.elem==SWASHM_I32);
    ti = swashm_moduletype(m, 2);
    EXPECT(ti.kind==SWASHM_DEF_ARRAY && ti.elem==SWASHM_ANYREF);
    ti = swashm_moduletype(m, 3);
    EXPECT(ti.elem == (SWASHM_CONCRETE | 1 | SWASHM_NONNULL));  // $bytes: 0
    ti = swashm_moduletype(m, 4);
    EXPECT(ti.kind==SWASHM_DEF_STRUCT && ti.nfields==2 && !ti.elem);
    EXPECT(ti.final && ti.ngroup==2 && ti.super==-1);
    ti = swashm_moduletype(m, 5);
    EXPECT(ti.kind==SWASHM_DEF_FUNC && !ti.nfields);
    EXPECT(ti.final && ti.ngroup==2 && ti.super==-1);  // newfunctype: no
    ti = swashm_moduletype(m, 0);
    EXPECT(ti.final && ti.ngroup==1 && ti.super==-1);
    // Imports name their types: fill's in the rec group, make's alone
    swashm_Port ip = swashm_importinfo(m, 0);
    EXPECT(ip.typeidx == 5);
    ip = swashm_importinfo(m, 1);
    ti = swashm_moduletype(m, ip.typeidx);
    EXPECT(ip.typeidx>7 && ti.kind==SWASHM_DEF_FUNC && ti.ngroup==1);
    EXPECT(ti.final && ti.super==-1);
    EXPECT(swashm_importinfo(m, 9).typeidx == 0);   // out of range: zero
    for (swashm_Size i = 0; i < swashm_exportcount(m); i++) {
        swashm_Port ep = swashm_exportinfo(m, i);
        ti = swashm_moduletype(m, ep.typeidx);
        EXPECT(ep.type.kind==SWASHM_EXTERN_FUNC && ti.kind==SWASHM_DEF_FUNC);
        EXPECT(swashm_modulesig(m, ep.typeidx).nparams ==
               ep.type.sig.nparams);
    }
    EXPECT(swashm_modulesig(m, 5).nparams == 1);
    ti = swashm_moduletype(m, 6);
    EXPECT(ti.elem==SWASHM_V128 && ti.mut);
    ti = swashm_moduletype(m, 7);
    EXPECT(ti.elem==SWASHM_I16 && !ti.mut);
    EXPECT(!swashm_moduletype(m, -1).kind && !swashm_moduletype(m, 99).kind);
    EXPECT(!swashm_moduletype(0, 0).kind);

    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 64;
    swashm_Arena  r = region(4<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = s ? swashm_newexec(s, &xc) : 0;
    EXPECT(x != 0);
    if (!x) {
        return;
    }
    m13store = s;

    // Sizing: all of a module's storetype and importtype calls, however
    // many, in either order, fit in one instancebytes of it
    for (int k = 0; k < 4; k++) {
        swashm_Size   need = swashm_storebytes() + swashm_instancebytes(m, 0);
        swashm_Arena  rk   = region(need);
        swashm_Store *sk   = swashm_newstore(&rk, 0);
        EXPECT(sk != 0);
        for (int rep = 0; sk && rep < 20; rep++) {
            for (swashm_Size t = 0; t < 14; t++) {
                swashm_Size u = k&1 ? 13-t : t;
                EXPECT(swashm_storetype(sk, m, u, rep&1));
            }
            EXPECT(swashm_importtype(sk, m, k>1));
        }
    }

    // The same where the registry is most of the bound: a plain module
    // of 100 types, every one registered 3 times
    {
        static unsigned char tb[6000];
        swashm_Str     ts = m13types(tb, 100);
        swashm_Module *tm = swashm_load(&perm, scratch, ts, 0).module;
        EXPECT(tm != 0);
        swashm_Size   need = swashm_storebytes() + swashm_instancebytes(tm, 0);
        swashm_Arena  rk   = region(need);
        swashm_Store *sk   = tm ? swashm_newstore(&rk, 0) : 0;
        for (int rep = 0; sk && rep < 3; rep++) {
            for (swashm_Size t = 0; t < 100; t++) {
                EXPECT(swashm_storetype(sk, tm, rep&1 ? 99-t : t, 1));
            }
        }
    }

    // Store types: concrete, nullable or not, one id per type
    swashm_Type tb  = swashm_storetype(s, m, 0, 0);
    swashm_Type tbn = swashm_storetype(s, m, 0, 1);
    EXPECT((tb & 0x3ff) == (SWASHM_CONCRETE | 1 | SWASHM_NONNULL));
    EXPECT(tbn == (tb & ~(swashm_Type)SWASHM_NONNULL));
    EXPECT(swashm_storetype(s, m, 0, 0) == tb);
    EXPECT(!swashm_storetype(s, m, 99, 0) && !swashm_storetype(s, m, -1, 0));
    EXPECT(!swashm_storetype(0, m, 0, 0) && !swashm_storetype(s, 0, 0, 0));
    EXPECT(!swashm_importtype(s, m, 2) && !swashm_importtype(s, m, -1));
    // The import's type sits in a rec group: no host-built type is it
    swashm_Type pb = tbn, ri = SWASHM_I32;
    swashm_FuncType *alike = swashm_newfunctype(s, &pb, 1, &ri, 1);
    EXPECT(alike && alike!=swashm_importtype(s, m, 0));

    int status = -1;
    swashm_Instance *inst = m13inst(x, m, &status);
    EXPECT(status==SWASHM_OK && inst);
    if (!inst) {
        return;
    }

    // Wasm's array, filled by the host
    swashm_Val arg = typed(SWASHM_I32), out;
    arg.as.i32 = 5;
    swashm_Result res = m9call(x, inst, "mk", &arg, 1, &out);
    EXPECT(res.status == SWASHM_OK);
    swashm_Val arr = m11ref(tbn, out.as.ref);
    res = m9call(x, inst, "callfill", &arr, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5);
    res = m9call(x, inst, "sum", &arr, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==15);

    // The host's array, read by Wasm
    arg.as.i32 = 300;
    res = m9call(x, inst, "summake", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==m13sum(300));
    arg.as.i32 = 0;
    res = m9call(x, inst, "summake", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==0);

    // Views: an immutable i32 array; not a struct, references or junk
    res = m9call(x, inst, "ints", 0, 0, &out);
    EXPECT(res.status == SWASHM_OK);
    swashm_ArrayView v = swashm_arrayview(s, out.as.ref);
    EXPECT(v.data && v.len==3 && v.size==4 && !v.mut);
    if (v.data) {
        int e[3];
        memcpy(e, v.data, sizeof(e));
        EXPECT(e[0]==10 && e[1]==20 && e[2]==30);
    }
    unsigned long long ints = out.as.ref;
    res = m9call(x, inst, "pair", 0, 0, &out);
    EXPECT(res.status==SWASHM_OK && !swashm_arrayview(s, out.as.ref).data);
    EXPECT(!swashm_arrayview(s, 0).data);
    EXPECT(!swashm_arrayview(s, swashm_i31(4)).data);
    EXPECT(!swashm_arrayview(s, swashm_externref(4)).data);
    EXPECT(!swashm_arrayview(s, ~0ull).data && !swashm_arrayview(0, ints).data);

    // Between calls: a call with only exec set
    swashm_Call c;
    memset(&c, 0, sizeof(c));
    c.exec = x;
    swashm_Type trefs = swashm_storetype(s, m, 2, 0);
    swashm_Type tnn   = swashm_storetype(s, m, 3, 0);
    swashm_Type tpair = swashm_storetype(s, m, 4, 0);
    swashm_Object o = swashm_newarray(&c, trefs, 3);
    EXPECT(o.status==SWASHM_OK && o.word);
    EXPECT(swashm_gckind(s, o.word) == SWASHM_GC_ARRAY);
    EXPECT(!swashm_arrayview(s, o.word).data);      // references: no view
    o = swashm_newarray(&c, tnn, 0);                // no element: fine
    EXPECT(o.status==SWASHM_OK && o.word);
    o = swashm_newarray(&c, tnn, 1);                // no default element
    EXPECT(o.status==SWASHM_BADCALL && !o.word);
    EXPECT(swashm_newarray(&c, tpair, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_newarray(&c, SWASHM_ARRAYREF, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_newarray(&c, tb, -1).status == SWASHM_BADCALL);
    swashm_Size big  = (swashm_Size)((size_t)-1 >> 1);  // past any cage
    swashm_Size half = (swashm_Size)1 << (8*sizeof(swashm_Size) - 2);
    EXPECT(swashm_newarray(&c, tb, big).status == SWASHM_OOM);
    EXPECT(swashm_newarray(&c, tb, half).status == SWASHM_OOM);
    EXPECT(swashm_newarray(0, tb, 1).status == SWASHM_BADCALL);
    o = swashm_newarray(&c, tb, 4);
    v = swashm_arrayview(s, o.word);
    EXPECT(o.status==SWASHM_OK && v.data && v.len==4);
    arr = m11ref(tbn, o.word);
    res = m9call(x, inst, "sum", &arr, 1, &out);    // a host-made argument
    EXPECT(res.status==SWASHM_OK && out.as.i32==0);

    // A rooted host array survives collections, moved, contents intact
    m13root = 1;
    arg.as.i32 = 200;
    res = m9call(x, inst, "summake", &arg, 1, &out);
    EXPECT(res.status == SWASHM_OK);
    int root = m13root;
    m13root = 0;
    arg.as.i32 = 4000;
    res = swashm_call(x, exportfunc(inst, "churn"), &arg, 1, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    v = swashm_arrayview(s, swashm_rootget(s, root));
    EXPECT(v.data && v.len==200);
    for (swashm_Size i = 0; v.data && i < v.len; i++) {
        EXPECT(((unsigned char *)v.data)[i] == (unsigned char)(i & 0x7f));
    }
    swashm_unroot(s, root);

    // Fuel: newarray stops the call, which reruns make on resume
    swashm_setfuel(x, 1000);
    m13calls = 0;
    arg.as.i32 = 100000;                            // 3126 fuel
    res = m9call(x, inst, "summake", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    EXPECT(m13status==SWASHM_OUTOFFUEL && m13calls==1);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==m13sum(100000));
    EXPECT(m13status==SWASHM_OK && m13calls==2);

    // A store in plain mode has no GC types; one in GC mode takes no
    // plain module
    static unsigned char emptywasm[8] = {0, 'a', 's', 'm', 1, 0, 0, 0};
    swashm_Str        es  = {emptywasm, 8};
    swashm_LoadConfig lc  = {SWASHM_F_V2, 0};
    swashm_Module    *pm  = swashm_load(&perm, scratch, es, &lc).module;
    swashm_Arena      r2  = region(1<<20);
    swashm_Store     *s2  = swashm_newstore(&r2, 0);
    swashm_Exec      *x2  = s2 ? swashm_newexec(s2, &xc) : 0;
    EXPECT(pm && x2);
    if (pm && x2) {
        c.exec = x2;
        EXPECT(swashm_newarray(&c, SWASHM_ARRAYREF, 1).status ==
               SWASHM_BADCALL);
        EXPECT(swashm_instantiate(x2, pm, 0, 0).status == SWASHM_OK);
        EXPECT(!swashm_storetype(s2, m, 0, 0));
        EXPECT(!swashm_importtype(s2, m, 0));
        EXPECT(swashm_instantiate(x, pm, 0, 0).status == SWASHM_BADCALL);
    }

    // The cage hook: no cage in the region, collections within gcmax,
    // nothing touched below the committed top, refusals as OOM
    swashm_Config hc;
    memset(&hc, 0, sizeof(hc));
    hc.gcalloc    = m13hook;
    hc.gcallocctx = &m13hookfrees;
    hc.gcmax      = 1<<20;
    swashm_Arena  r3 = region(1<<20);
    swashm_Store *s3 = swashm_newstore(&r3, &hc);
    swashm_Exec  *x3 = s3 ? swashm_newexec(s3, &xc) : 0;
    EXPECT(x3 != 0);
    if (!x3) {
        return;
    }
    m13store      = s3;
    m13hookrefuse = 1;
    inst = m13inst(x3, m, &status);
    EXPECT(status==SWASHM_OOM && !inst && !m13block);
    m13hookrefuse = 0;
    inst = m13inst(x3, m, &status);
    EXPECT(status==SWASHM_OK && inst && m13block);
    if (!inst) {
        return;
    }
    EXPECT(m13blocklen > (1<<20) && m13committed < m13blocklen);
    arg.as.i32 = 300;
    res = m9call(x3, inst, "summake", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==m13sum(300));
    arg.as.i32 = 5000;                              // 5 MB through 1 MiB
    res = swashm_call(x3, exportfunc(inst, "churn"), &arg, 1, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    EXPECT(m13untouched());
    m13hooklimit = m13committed;
    arg.as.i32 = 900000;
    res = m9call(x3, inst, "mk", &arg, 1, &out);
    EXPECT(res.status == SWASHM_OOM);
    res = m9call(x3, inst, "summake", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OOM && m13status==SWASHM_OOM);
    arg.as.i32 = 2000000;                           // past gcmax
    m13hooklimit = 0;
    res = m9call(x3, inst, "mk", &arg, 1, &out);
    EXPECT(res.status == SWASHM_OOM);
    arg.as.i32 = 10;
    res = m9call(x3, inst, "summake", &arg, 1, &out);
    EXPECT(res.status==SWASHM_OK && out.as.i32==m13sum(10));
    EXPECT(m13untouched());
    swashm_release(s3);
    EXPECT(m13hookfrees==1 && !m13block);
}

static void test_region(void)
{
    swashm_Module *m = LOAD(importswasm);
    if (!m) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Size n     = swashm_importcount(m);
    swashm_Size names = 0;
    swashm_Size need  = swashm_storebytes() + swashm_execbytes(&xc, 0) +
                        2*swashm_instancebytes(m, 0);
    for (swashm_Size i = 0; i < n; i++) {
        swashm_Port p = swashm_importinfo(m, i);
        need  += swashm_externbytes(&p.type, 0);
        names += p.module.len + p.name.len;
    }
    need += swashm_linkerbytes(n, names);

    swashm_Arena   r = region(need);
    swashm_Store  *s = swashm_newstore(&r, 0);
    swashm_Exec   *x = swashm_newexec(s, &xc);
    swashm_Linker *l = swashm_newlinker(s);
    EXPECT(s && x && l && n==5);
    if (!l || n!=5) {
        return;
    }
    for (swashm_Size i = 0; i < n; i++) {
        swashm_Port       p = swashm_importinfo(m, i);
        swashm_ExternType t = p.type;
        swashm_Signature  g = t.sig;
        swashm_Extern     e = ext(t.kind, 0);
        switch (t.kind) {
        case SWASHM_EXTERN_FUNC:
            e.as.func = swashm_newfunc(s, swashm_newfunctype(s, g.params,
                                       g.nparams, g.results, g.nresults),
                                       nop, 0);
            break;
        case SWASHM_EXTERN_TABLE:
            e.as.table = swashm_newtable(s, &t, typed(t.type));
            break;
        case SWASHM_EXTERN_MEMORY:
            e.as.memory = swashm_newmemory(s, &t);
            break;
        case SWASHM_EXTERN_GLOBAL:
            e.as.global = swashm_newglobal(s, &t, typed(t.type));
            break;
        }
        EXPECT(e.as.ptr && swashm_define(l, p.module, p.name, e)==SWASHM_OK);
    }
    swashm_Extern imports[5];
    EXPECT(swashm_resolve(l, m, imports, 5).status == SWASHM_OK);
    swashm_Result res = swashm_instantiate(x, m, imports, 5);
    EXPECT(res.status==SWASHM_OK && res.instance);
    swashm_Func *callf = res.instance ? exportfunc(res.instance, "callf") : 0;
    int failed = 0;
    for (int i = 0; callf && i < 1000; i++) {
        swashm_Val arg = i32v(i);
        swashm_Val out;
        failed += swashm_call(x, callf, &arg, 1, &out, 1).status != SWASHM_OK;
    }
    EXPECT(callf && !failed);
    EXPECT(swashm_instantiate(x, m, imports, 5).status == SWASHM_OK);

    // Refusals
    swashm_ExecConfig neg = xc;
    neg.frames = -1;
    EXPECT(swashm_execbytes(&neg, 0) == -1);
    EXPECT(swashm_instancebytes(0, 0) == -1);
    EXPECT(swashm_externbytes(0, 0) == -1);
    EXPECT(swashm_linkerbytes(-1, 0) == -1);
    EXPECT(swashm_exnbytes(-1, 0, 0) == -1);
    EXPECT(swashm_exnbytes(1024, 1, 0) > 0);
}
#endif



// M14: debugging. m14.wat, loaded with SWASHM_LOAD_DEBUG (offsets in
// parentheses; funcs 0 and 1 are the imports):
//   (import "env" "cb" (func $cb (param i32) (result i32)))
//   (import "env" "boom" (func $boom))
//   (tag $e (export "e") (param i32 i64))
//   (global $g (export "g") (mut i32) (i32.const 7))  (memory 1)
//   2 "add" (d8): local.get 0, local.get 1, i32.add
//   3 "sum" (e2): n + ... + 1 in a block and loop, local.get $s at eb
//   4 "outer" (102): 100 + inner(x), its call at 107, i32.add at 109
//   5 "inner" (10d): x*2, i32.const 2 at 10f
//   6 "viahost" (115): 1000 + cb(x), its call at 11a, i32.add at 11c
//   7 "t1" (120): calls t2 at 122; 8 t2 (128): unreachable, then dead
//     code from 129 to 12c
//   9 "rec" (12f): calls itself
//   10 "thrower" (134): throws $e (x, -3) at 138
//   11 "catcher" (13d): catches thrower(42)'s $e; returns its i32
//   12 "hostthrow" (152): calls $boom
//   13 "types" (157): params i32 i64 f32 f64 v128 funcref externref,
//     local f64 $l; sets $l to 2.5, pushes 11, 22, local 6, $g and 3,
//     drops them from 16e, returns 1
// mix.wat, loaded normally: "callf" calls its import env.f at 31.
static unsigned char m14wasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x2c, 0x08, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x02, 0x7f, 0x7e, 0x00,
    0x60, 0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x01,
    0x7f, 0x00, 0x60, 0x00, 0x02, 0x7f, 0x7e, 0x60, 0x07, 0x7f, 0x7e, 0x7d,
    0x7c, 0x7b, 0x70, 0x6f, 0x01, 0x7f, 0x02, 0x15, 0x02, 0x03, 0x65, 0x6e,
    0x76, 0x02, 0x63, 0x62, 0x00, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x04, 0x62,
    0x6f, 0x6f, 0x6d, 0x00, 0x00, 0x03, 0x0d, 0x0c, 0x03, 0x01, 0x01, 0x01,
    0x01, 0x04, 0x04, 0x00, 0x05, 0x04, 0x00, 0x07, 0x05, 0x03, 0x01, 0x00,
    0x01, 0x0d, 0x03, 0x01, 0x00, 0x02, 0x06, 0x06, 0x01, 0x7f, 0x01, 0x41,
    0x07, 0x0b, 0x07, 0x62, 0x0d, 0x01, 0x65, 0x04, 0x00, 0x01, 0x67, 0x03,
    0x00, 0x03, 0x61, 0x64, 0x64, 0x00, 0x02, 0x03, 0x73, 0x75, 0x6d, 0x00,
    0x03, 0x05, 0x6f, 0x75, 0x74, 0x65, 0x72, 0x00, 0x04, 0x05, 0x69, 0x6e,
    0x6e, 0x65, 0x72, 0x00, 0x05, 0x07, 0x76, 0x69, 0x61, 0x68, 0x6f, 0x73,
    0x74, 0x00, 0x06, 0x02, 0x74, 0x31, 0x00, 0x07, 0x03, 0x72, 0x65, 0x63,
    0x00, 0x09, 0x07, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x65, 0x72, 0x00, 0x0a,
    0x07, 0x63, 0x61, 0x74, 0x63, 0x68, 0x65, 0x72, 0x00, 0x0b, 0x09, 0x68,
    0x6f, 0x73, 0x74, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x0c, 0x05, 0x74,
    0x79, 0x70, 0x65, 0x73, 0x00, 0x0d, 0x0a, 0xa1, 0x01, 0x0c, 0x07, 0x00,
    0x20, 0x00, 0x20, 0x01, 0x6a, 0x0b, 0x21, 0x01, 0x01, 0x7f, 0x02, 0x40,
    0x03, 0x40, 0x20, 0x00, 0x45, 0x0d, 0x01, 0x20, 0x01, 0x20, 0x00, 0x6a,
    0x21, 0x01, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x21, 0x00, 0x0c, 0x00, 0x0b,
    0x0b, 0x20, 0x01, 0x0b, 0x0a, 0x00, 0x41, 0xe4, 0x00, 0x20, 0x00, 0x10,
    0x05, 0x6a, 0x0b, 0x07, 0x00, 0x20, 0x00, 0x41, 0x02, 0x6c, 0x0b, 0x0a,
    0x00, 0x41, 0xe8, 0x07, 0x20, 0x00, 0x10, 0x00, 0x6a, 0x0b, 0x07, 0x00,
    0x41, 0x05, 0x10, 0x08, 0x1a, 0x0b, 0x06, 0x00, 0x00, 0x41, 0x09, 0x6a,
    0x0b, 0x04, 0x00, 0x10, 0x09, 0x0b, 0x08, 0x00, 0x20, 0x00, 0x42, 0x7d,
    0x08, 0x00, 0x0b, 0x14, 0x00, 0x02, 0x06, 0x1f, 0x40, 0x01, 0x00, 0x00,
    0x00, 0x41, 0x2a, 0x10, 0x0a, 0x0b, 0x41, 0x00, 0x0f, 0x0b, 0x1a, 0x0b,
    0x04, 0x00, 0x10, 0x01, 0x0b, 0x20, 0x01, 0x01, 0x7c, 0x44, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x40, 0x21, 0x07, 0x41, 0x0b, 0x42, 0x16,
    0x20, 0x06, 0x23, 0x00, 0x41, 0x03, 0x1a, 0x1a, 0x1a, 0x1a, 0x1a, 0x41,
    0x01, 0x0b, 0x00, 0x9f, 0x01, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x5d,
    0x0e, 0x00, 0x02, 0x63, 0x62, 0x01, 0x04, 0x62, 0x6f, 0x6f, 0x6d, 0x02,
    0x03, 0x61, 0x64, 0x64, 0x03, 0x03, 0x73, 0x75, 0x6d, 0x04, 0x05, 0x6f,
    0x75, 0x74, 0x65, 0x72, 0x05, 0x05, 0x69, 0x6e, 0x6e, 0x65, 0x72, 0x06,
    0x07, 0x76, 0x69, 0x61, 0x68, 0x6f, 0x73, 0x74, 0x07, 0x02, 0x74, 0x31,
    0x08, 0x02, 0x74, 0x32, 0x09, 0x03, 0x72, 0x65, 0x63, 0x0a, 0x07, 0x74,
    0x68, 0x72, 0x6f, 0x77, 0x65, 0x72, 0x0b, 0x07, 0x63, 0x61, 0x74, 0x63,
    0x68, 0x65, 0x72, 0x0c, 0x09, 0x68, 0x6f, 0x73, 0x74, 0x74, 0x68, 0x72,
    0x6f, 0x77, 0x0d, 0x05, 0x74, 0x79, 0x70, 0x65, 0x73, 0x02, 0x26, 0x0e,
    0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x02, 0x00, 0x01, 0x6e, 0x01,
    0x01, 0x73, 0x04, 0x00, 0x05, 0x00, 0x06, 0x00, 0x07, 0x00, 0x08, 0x00,
    0x09, 0x00, 0x0a, 0x00, 0x0b, 0x00, 0x0c, 0x00, 0x0d, 0x01, 0x07, 0x01,
    0x6c, 0x04, 0x05, 0x01, 0x00, 0x02, 0x76, 0x76, 0x07, 0x04, 0x01, 0x00,
    0x01, 0x67, 0x0b, 0x04, 0x01, 0x00, 0x01, 0x65,
};

static unsigned char mixwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x66, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x07, 0x09, 0x01, 0x05, 0x63,
    0x61, 0x6c, 0x6c, 0x66, 0x00, 0x01, 0x0a, 0x08, 0x01, 0x06, 0x00, 0x20,
    0x00, 0x10, 0x00, 0x0b,
};

enum {
    M14_LOG,                // record events only
    M14_INTO,               // record, then step into
    M14_OVER,               // record, then step over
    M14_OUT,                // record, then step out
    M14_ABORT,              // abort at the first BREAK
    M14_INSPECT,            // record frames, locals and the stack
};

static struct {
    int                mode;
    int                n;
    int                events[64];
    swashm_Size        offsets[64];
    int                funcs[64];
    swashm_Size        nframes[64];
    int                refill;      // OUTOFFUEL: add what it needs, or
                                    //   decline
    int                fuelstep;    // OUTOFFUEL: then step so, once
    swashm_Func       *callee;      // cb's nested callee, or 0
    swashm_DebugFrame  frames[8];
    swashm_Val         locals[16];
    swashm_Size        nlocals;
    swashm_Val         stack[16];
    swashm_Size        nstack;
    swashm_Val         stack1[16];  // frame 1's
    swashm_Size        nstack1;
    swashm_Val         payload[4];
    swashm_Size        npayload;
    swashm_DebugEvent  last;
    int                locked;      // swashm_call refused in the hook
} m14;

static char m14scratch[1<<20];

static int m14hook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    swashm_Exec *x = e->exec;
    int          i = m14.n++;
    m14.last = *e;
    swashm_Size n = swashm_debugframes(x, m14.frames, 8);
    if (i < 64) {
        m14.events[i]  = e->event;
        m14.nframes[i] = n;
        m14.offsets[i] = n ? m14.frames[0].frame.offset : -2;
        m14.funcs[i]   = n ? m14.frames[0].frame.funcidx : -2;
    }
    m14.locked = swashm_call(x, m14.callee ? m14.callee : 0, 0, 0, 0, 0)
                     .status == SWASHM_BADCALL;

    swashm_Arena scratch = {m14scratch, m14scratch + sizeof(m14scratch)};
    m14.nlocals  = swashm_debuglocals(x, 0, m14.locals, 16);
    m14.nstack   = swashm_debugstack(x, 0, m14.stack, 16, scratch);
    m14.nstack1  = swashm_debugstack(x, 1, m14.stack1, 16, scratch);
    m14.npayload = swashm_debugpayload(x, m14.payload, 4);

    if (e->event == SWASHM_EV_OUTOFFUEL) {
        if (m14.refill) {                   // exactly: the next runs out
            swashm_setfuel(x, e->need);
        }
        if (m14.fuelstep) {
            swashm_debugstep(x, m14.fuelstep, 0);
            m14.fuelstep = 0;
        }
        return SWASHM_DEBUG_CONTINUE;
    }
    switch (m14.mode) {
    case M14_INTO: swashm_debugstep(x, SWASHM_STEP_INTO, 0); break;
    case M14_OVER: swashm_debugstep(x, SWASHM_STEP_OVER, 0); break;
    case M14_OUT:  swashm_debugstep(x, SWASHM_STEP_OUT, 0);  break;
    case M14_ABORT:
        if (e->event == SWASHM_EV_BREAK) {
            return SWASHM_DEBUG_ABORT;
        }
    }
    return SWASHM_DEBUG_CONTINUE;
}

static void m14reset(int mode)
{
    memset(&m14, 0, sizeof(m14));
    m14.mode = mode;
}

static swashm_Func  *m14inner;
static swashm_Store *m14store;

static int m14cb(swashm_Call *call)
{
    swashm_Val arg = i32v((int)call->slots[0]);
    swashm_Val out;
    swashm_Result r = swashm_call(call->exec, m14inner, &arg, 1, &out, 1);
    if (r.status != SWASHM_OK) {
        call->slots[0] = 0xdead;            // swallow the failure
        return SWASHM_OK;
    }
    call->slots[0] = (unsigned)out.as.i32;
    return SWASHM_OK;
}

static swashm_Tag *m14tag;

static int m14boom(swashm_Call *call)
{
    swashm_Val args[2] = {i32v(-1), i64v(99)};
    unsigned long long exn = swashm_newexn(m14store, m14tag, args, 2);
    return swashm_throw(call, exn);
}

static void test_m14(void)
{
    // Loading: the perm bound, the module's debug data
    swashm_Size len  = COUNT(m14wasm);
    swashm_Size need = SWASHM_LOAD_PERM_PER_BYTE_DEBUG*len +
                       SWASHM_LOAD_PERM_FIXED;
    static char m14perm[SWASHM_LOAD_PERM_PER_BYTE_DEBUG*COUNT(m14wasm) +
                        SWASHM_LOAD_PERM_FIXED];
    EXPECT((swashm_Size)sizeof(m14perm) == need);
    swashm_Arena      mp      = {m14perm, m14perm + sizeof(m14perm)};
    swashm_Arena      scratch = {0, 0};
    swashm_LoadConfig conf;
    memset(&conf, 0, sizeof(conf));
    conf.flags = SWASHM_LOAD_DEBUG | SWASHM_LOAD_NAMES;
    swashm_Str  input = {m14wasm, len};
    swashm_Load ld    = swashm_load(&mp, scratch, input, &conf);
    EXPECT(ld.module != 0);
    swashm_Module *m = ld.module;
    if (!m) {
        fprintf(stderr, "api: m14: %.*s\n", (int)ld.message.len,
                (char *)ld.message.data);
        return;
    }
    swashm_Module *mix = LOAD(mixwasm);
    swashm_Module *add = LOAD(addwasm);
    EXPECT(!swashm_debuginfo(add).debug);
    EXPECT(swashm_debugsite(add, 0) == -1);
    EXPECT(swashm_debugfunc(add, 0).funcidx == -1);

    swashm_DebugInfo info = swashm_debuginfo(m);
    EXPECT(info.debug && info.nsites>40 && info.bytes.len==len);
    EXPECT(info.bytes.data && !memcmp(info.bytes.data, m14wasm, len));

    // No code section: for debugging still, without sites
    static unsigned char nocode[] = {0x00, 0x61, 0x73, 0x6d, 1, 0, 0, 0};
    static char ncperm[SWASHM_LOAD_PERM_PER_BYTE_DEBUG*8 +
                       SWASHM_LOAD_PERM_FIXED];
    swashm_Arena ncp = {ncperm, ncperm + sizeof(ncperm)};
    swashm_Str   ncs = {nocode, 8};
    swashm_Load  ncl = swashm_load(&ncp, scratch, ncs, &conf);
    EXPECT(ncl.module != 0);
    info = swashm_debuginfo(ncl.module);
    EXPECT(info.debug && !info.nsites && info.bytes.len==8);
    EXPECT(swashm_debugsite(ncl.module, 0) == -1);
    info = swashm_debuginfo(m);

    swashm_DebugFunc df = swashm_debugfunc(m, 2);
    EXPECT(df.funcidx==2 && streq(df.name, "add"));
    EXPECT(df.body==0xd7 && df.size==7 && df.start==0xd8);
    EXPECT(df.nparams==2 && df.nlocals==2);
    df = swashm_debugfunc(m, 3);
    EXPECT(df.start==0xe2 && df.nparams==1 && df.nlocals==2);
    df = swashm_debugfunc(m, 13);
    EXPECT(df.nparams==7 && df.nlocals==8);
    EXPECT(swashm_debugfunc(m, 0).funcidx == -1);       // an import
    EXPECT(swashm_debugfunc(m, 14).funcidx == -1);

    EXPECT(swashm_debugsite(m, 0) == 0xd8);
    EXPECT(swashm_debugsite(m, 0xd9) == 0xda);
    EXPECT(swashm_debugsite(m, 0x128) == 0x128);
    EXPECT(swashm_debugsite(m, 0x129) == 0x12f);        // dead code
    EXPECT(swashm_debugsite(m, len) == -1);

    // An instance: cb calls inner (nested), boom throws $e
    swashm_Arena     r  = region(2<<20);
    swashm_Store    *s  = swashm_newstore(&r, 0);
    swashm_Exec     *x  = swashm_newexec(s, 0);
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Func     *cb = swashm_newfunc(s, ii, m14cb, 0);
    swashm_Extern    imp[2] = {
        ext(SWASHM_EXTERN_FUNC, cb),
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, m14boom, 0)),
    };
    swashm_debughook(x, m14hook, 0);
    swashm_Result res = swashm_instantiate(x, m, imp, 2);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    swashm_Func *inner = exportfunc(inst, "inner");
    m14inner = inner;
    m14store = s;
    m14tag = swashm_export(inst, S("e")).as.tag;

    // Marks
    EXPECT(swashm_debugmark(inst, 0x129, 1) == -1);      // no site
    EXPECT(swashm_debugmark(inst, 0xeb, SWASHM_MARK_BREAK) == 0);
    EXPECT(swashm_debugmark(inst, 0xeb, SWASHM_MARK_BREAK) == 1);
    EXPECT(swashm_debugmark(inst, 0xeb, 256) == -1);

    // Breaks: the loop's body, every iteration; none outside the hook
    m14reset(M14_LOG);
    swashm_Val args[7];
    swashm_Val out;
    args[0] = i32v(5);
    res = swashm_call(x, exportfunc(inst, "sum"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==15);
    EXPECT(m14.n == 5);
    EXPECT(m14.events[0]==SWASHM_EV_BREAK && m14.offsets[0]==0xeb);
    EXPECT(m14.funcs[4]==3 && m14.nframes[4]==1);
    EXPECT(m14.locked);
    EXPECT(m14.nlocals==2 && m14.locals[0].as.i32==1 &&
           m14.locals[1].as.i32==14);
    EXPECT(m14.nstack == 0);
    EXPECT(swashm_debugmark(inst, 0xeb, 0) == 1);
    swashm_DebugFrame dfr[2];
    EXPECT(swashm_debugframes(x, dfr, 2) == 0);
    EXPECT(swashm_debuglocals(x, 0, args, 7) == -1);
    EXPECT(swashm_debugpayload(x, args, 7) == -1);
    swashm_Arena sc = {m14scratch, m14scratch + sizeof(m14scratch)};
    EXPECT(swashm_debugstack(x, 0, args, 7, sc) == -1);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_BADCALL);
    EXPECT(swashm_debugstep(x, 9, 0) == SWASHM_BADCALL);

    // Stepping into every instruction, from the first
    m14reset(M14_INTO);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_INTO, 0) == SWASHM_OK);
    args[0] = i32v(2);
    args[1] = i32v(3);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5);
    EXPECT(m14.n == 4);
    EXPECT(m14.offsets[0]==0xd8 && m14.offsets[1]==0xda);
    EXPECT(m14.offsets[2]==0xdc && m14.offsets[3]==0xdd);
    EXPECT(m14.events[0]==SWASHM_EV_STEP && m14.events[3]==SWASHM_EV_STEP);

    // Into a callee and back
    m14reset(M14_INTO);
    swashm_debugstep(x, SWASHM_STEP_INTO, 0);
    args[0] = i32v(4);
    res = swashm_call(x, exportfunc(inst, "outer"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==108);
    static swashm_Size const intoouter[] = {
        0x102, 0x105, 0x107, 0x10d, 0x10f, 0x111, 0x112, 0x109, 0x10a,
    };
    EXPECT(m14.n == COUNT(intoouter));
    for (int i = 0; i<m14.n && i<COUNT(intoouter); i++) {
        EXPECT(m14.offsets[i] == intoouter[i]);
    }
    EXPECT(m14.nframes[4]==2 && m14.funcs[4]==5);

    // Over a call: a break at the call, then the instruction after it
    m14reset(M14_OVER);
    swashm_debugmark(inst, 0x107, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "outer"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==108);
    EXPECT(m14.n==3 && m14.offsets[0]==0x107 && m14.offsets[1]==0x109);
    EXPECT(m14.events[1]==SWASHM_EV_STEP && m14.offsets[2]==0x10a);
    swashm_debugmark(inst, 0x107, 0);

    // Out of a callee, with the views of both frames
    m14reset(M14_OUT);
    swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "outer"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==108);
    EXPECT(m14.n==2 && m14.offsets[0]==0x10f && m14.offsets[1]==0x109);
    EXPECT(m14.nframes[0]==2 && m14.nframes[1]==1);
    EXPECT(m14.funcs[1] == 4);
    swashm_debugmark(inst, 0x10f, 0);

    m14reset(M14_INSPECT);
    swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "outer"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && m14.n==1);
    EXPECT(m14.frames[0].debug && m14.frames[0].nlocals==1);
    EXPECT(m14.frames[1].frame.funcidx==4 &&
           m14.frames[1].frame.offset==0x107);
    EXPECT(streq(m14.frames[1].frame.name, "outer"));
    EXPECT(m14.nlocals==1 && m14.locals[0].as.i32==4);
    EXPECT(m14.nstack==1 && m14.stack[0].type==SWASHM_I32 &&
           m14.stack[0].as.i32==4);
    EXPECT(m14.nstack1==1 && m14.stack1[0].as.i32==100);

    // A nested activation: frames through the host, stepping over it
    m14reset(M14_INSPECT);
    args[0] = i32v(6);
    res = swashm_call(x, exportfunc(inst, "viahost"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012);
    EXPECT(m14.n==1 && m14.nframes[0]==3);
    EXPECT(m14.frames[1].frame.func==cb && m14.frames[1].frame.funcidx==-1);
    EXPECT(!m14.frames[1].debug && m14.frames[1].nlocals==-1);
    EXPECT(m14.frames[2].frame.funcidx==6 &&
           m14.frames[2].frame.offset==0x11a);
    EXPECT(m14.nstack1 == -1);                          // a host frame
    swashm_debugmark(inst, 0x10f, 0);

    m14reset(M14_OVER);
    swashm_debugmark(inst, 0x11a, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "viahost"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012);
    EXPECT(m14.n==3 && m14.offsets[1]==0x11c && m14.offsets[2]==0x11d);
    swashm_debugmark(inst, 0x11a, 0);

    // Faults: before the frames drop, as the backtrace has them after
    m14reset(M14_LOG);
    res = swashm_call(x, exportfunc(inst, "t1"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(m14.n==1 && m14.events[0]==SWASHM_EV_FAULT);
    EXPECT(m14.last.status==SWASHM_TRAP &&
           m14.last.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(m14.offsets[0]==0x128 && m14.nframes[0]==2);
    swashm_Frame bt[8];
    EXPECT(swashm_backtrace(x, bt, 8) == 2);
    EXPECT(bt[0].offset==0x128 && bt[1].offset==0x122);
    EXPECT(m14.frames[1].frame.offset == 0x122);

    m14reset(M14_LOG);
    res = swashm_call(x, exportfunc(inst, "rec"), 0, 0, 0, 0);
    EXPECT(res.status == SWASHM_EXHAUSTED);
    EXPECT(m14.n==1 && m14.last.status==SWASHM_EXHAUSTED);
    EXPECT(m14.nframes[0] == swashm_backtrace(x, bt, 8));
    EXPECT(m14.offsets[0] == bt[0].offset);

    // Throws: caught, uncaught, and from the host
    m14reset(M14_LOG);
    res = swashm_call(x, exportfunc(inst, "catcher"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==42);
    EXPECT(m14.n==1 && m14.events[0]==SWASHM_EV_THROW);
    EXPECT(m14.last.caught && m14.last.tag==m14tag);
    EXPECT(m14.offsets[0]==0x138 && m14.nframes[0]==2);
    EXPECT(m14.npayload==2 && m14.payload[0].as.i32==42 &&
           m14.payload[1].as.i64==-3);
    EXPECT(m14.nstack==2 && m14.stack[1].as.i64==-3);

    m14reset(M14_LOG);
    args[0] = i32v(7);
    res = swashm_call(x, exportfunc(inst, "thrower"), args, 1, 0, 0);
    EXPECT(res.status == SWASHM_EXCEPTION);
    EXPECT(m14.n==1 && !m14.last.caught && m14.payload[0].as.i32==7);

    m14reset(M14_LOG);
    res = swashm_call(x, exportfunc(inst, "hostthrow"), 0, 0, 0, 0);
    EXPECT(res.status == SWASHM_EXCEPTION);
    EXPECT(m14.n==1 && m14.events[0]==SWASHM_EV_THROW && !m14.last.caught);
    EXPECT(m14.nframes[0]==2 && m14.frames[0].frame.funcidx==-1);
    EXPECT(m14.frames[1].frame.offset == 0x152);
    EXPECT(m14.npayload==2 && m14.payload[1].as.i64==99);

    // Fuel: refills continue to the unlimited result, also nested
    args[0] = i32v(1000);
    res = swashm_call(x, exportfunc(inst, "sum"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==500500);
    m14reset(M14_LOG);
    m14.refill = 1;
    swashm_setfuel(x, 10);
    res = swashm_call(x, exportfunc(inst, "sum"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==500500);
    EXPECT(m14.n>100 && m14.events[0]==SWASHM_EV_OUTOFFUEL);
    EXPECT(m14.last.need > 0);
    m14reset(M14_LOG);
    m14.refill = 1;
    swashm_setfuel(x, 1);
    args[0] = i32v(6);
    res = swashm_call(x, exportfunc(inst, "viahost"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012);
    int nested = 0;
    for (int i = 0; i<m14.n && i<64; i++) {
        nested |= m14.funcs[i]==5 && m14.nframes[i]==3;
    }
    EXPECT(nested);
    m14reset(M14_LOG);                                  // declined
    swashm_setfuel(x, 10);
    args[0] = i32v(1000);
    res = swashm_call(x, exportfunc(inst, "sum"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable && m14.n==1);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==500500);

    // OVER from a callee not yet entered, its entry unpaid: its first
    // site, one frame deeper than the stub's record
    m14reset(M14_LOG);
    m14.refill   = 1;
    m14.fuelstep = SWASHM_STEP_OVER;
    swashm_setfuel(x, 0);
    args[0] = i32v(2);
    args[1] = i32v(3);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5 && m14.n>=2);
    EXPECT(m14.events[0]==SWASHM_EV_OUTOFFUEL && m14.offsets[0]==-1);
    EXPECT(m14.events[1]==SWASHM_EV_STEP && m14.offsets[1]==0xd8);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // Abort: sticky through the host function that swallows it
    m14reset(M14_ABORT);
    swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK);
    swashm_debugmark(inst, 0x11c, SWASHM_MARK_BREAK);
    args[0] = i32v(6);
    res = swashm_call(x, exportfunc(inst, "viahost"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_INTERRUPTED && !res.resumable);
    EXPECT(m14.n == 1);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    m14reset(M14_ABORT);                    // cb called directly: no site
    res = swashm_call(x, cb, args, 1, &out, 1);     //   after its return
    EXPECT(res.status==SWASHM_INTERRUPTED && !res.resumable);
    EXPECT(m14.n == 1);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    m14reset(M14_LOG);
    res = swashm_call(x, exportfunc(inst, "viahost"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012 && m14.n==2);
    swashm_debugmark(inst, 0x10f, 0);
    swashm_debugmark(inst, 0x11c, 0);

    // Pause: the next site
    m14reset(M14_LOG);
    swashm_debugpause(x);
    args[0] = i32v(2);
    args[1] = i32v(3);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && m14.n==1);
    EXPECT(m14.events[0]==SWASHM_EV_PAUSE && m14.offsets[0]==0xd8);

    // Every value type, in locals, the stack and a global
    m14reset(M14_INSPECT);
    swashm_debugmark(inst, 0x16e, SWASHM_MARK_BREAK);
    swashm_Val targs[7];
    memset(targs, 0, sizeof(targs));
    targs[0] = i32v(-1);
    targs[1] = i64v(-2);
    targs[2].type = SWASHM_F32;  targs[2].as.f32 = 0x7fc00001;     // NaN
    targs[3].type = SWASHM_F64;  targs[3].as.f64 = 0x8000000000000000;
    targs[4].type = SWASHM_V128;
    for (int i = 0; i < 16; i++) {
        targs[4].as.v128.bytes[i] = (unsigned char)(i + 1);
    }
    targs[5].type = SWASHM_FUNCREF;    targs[5].as.func = cb;
    targs[6].type = SWASHM_EXTERNREF;  targs[6].as.ref = swashm_externref(5);
    res = swashm_call(x, exportfunc(inst, "types"), targs, 7, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1 && m14.n==1);
    EXPECT(m14.nlocals == 8);
    for (int i = 0; i < 7; i++) {
        EXPECT(m14.locals[i].type == targs[i].type);
    }
    EXPECT(m14.locals[0].as.i32==-1 && m14.locals[1].as.i64==-2);
    EXPECT(m14.locals[2].as.f32==0x7fc00001);
    EXPECT(m14.locals[3].as.f64==0x8000000000000000);
    EXPECT(!memcmp(&m14.locals[4].as.v128, &targs[4].as.v128, 16));
    EXPECT(m14.locals[5].as.func==cb);
    EXPECT(m14.locals[6].as.ref==swashm_externref(5));
    EXPECT(m14.locals[7].type==SWASHM_F64 &&
           m14.locals[7].as.f64==0x4004000000000000);
    EXPECT(m14.nstack == 5);
    EXPECT(m14.stack[0].as.i32==11 && m14.stack[1].as.i64==22);
    EXPECT(m14.stack[2].type==SWASHM_EXTERNREF &&
           m14.stack[2].as.ref==swashm_externref(5));
    EXPECT(m14.stack[3].as.i32==7 && m14.stack[4].as.i32==3);
    swashm_Global *g = swashm_globalof(inst, 0);
    EXPECT(g && swashm_globalget(g).as.i32==7);
    EXPECT(g == swashm_export(inst, S("g")).as.global);
    EXPECT(!swashm_globalof(inst, 1) && !swashm_globalof(inst, -1));
    swashm_debugmark(inst, 0x16e, 0);

    // A normal module's frame: its function and offset only
    swashm_Extern fimp = ext(SWASHM_EXTERN_FUNC, inner);
    res = swashm_instantiate(x, mix, &fimp, 1);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        m14reset(M14_INSPECT);
        swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK);
        args[0] = i32v(3);
        res = swashm_call(x, exportfunc(res.instance, "callf"), args, 1,
                          &out, 1);
        EXPECT(res.status==SWASHM_OK && out.as.i32==6 && m14.n==1);
        EXPECT(m14.nframes[0] == 2);
        EXPECT(!m14.frames[1].debug && m14.frames[1].nlocals==-1);
        EXPECT(m14.frames[1].frame.funcidx==1 &&
               m14.frames[1].frame.offset==0x31);
        EXPECT(m14.nstack1 == -1);
        swashm_debugmark(inst, 0x10f, 0);
    }

    // No hook: marks and steps do nothing
    swashm_debughook(x, 0, 0);
    m14reset(M14_LOG);
    swashm_debugmark(inst, 0xeb, SWASHM_MARK_BREAK);
    args[0] = i32v(5);
    res = swashm_call(x, exportfunc(inst, "sum"), args, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==15 && m14.n==0);
}

// A breakpoint between two copies. swap.wat's "swap" returns its two
// parameters exchanged, by local.get 0, local.get 1, local.set 0 (at 29)
// and local.set 1 (2b), whose copies a normal load runs in one step
// (design §6.13). Loaded for debugging, it stops at 2b with the first
// done, the second not, and the value for it on the stack.
static unsigned char swapwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x01, 0x60,
    0x02, 0x7f, 0x7f, 0x02, 0x7f, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x08,
    0x01, 0x04, 0x73, 0x77, 0x61, 0x70, 0x00, 0x00, 0x0a, 0x10, 0x01, 0x0e,
    0x00, 0x20, 0x00, 0x20, 0x01, 0x21, 0x00, 0x21, 0x01, 0x20, 0x00, 0x20,
    0x01, 0x0b,
};

static void test_copybreak(void)
{
    for (int debug = 0; debug < 2; debug++) {
        static char perm[SWASHM_LOAD_PERM_PER_BYTE_DEBUG*COUNT(swapwasm) +
                         SWASHM_LOAD_PERM_FIXED];
        swashm_Arena      p       = {perm, perm + sizeof(perm)};
        swashm_Arena      scratch = {0, 0};
        swashm_Str        input   = {swapwasm, COUNT(swapwasm)};
        swashm_LoadConfig conf;
        memset(&conf, 0, sizeof(conf));
        conf.flags = debug ? SWASHM_LOAD_DEBUG : 0;
        swashm_Load   ld = swashm_load(&p, scratch, input, &conf);
        swashm_Arena  r  = region(2<<20);
        swashm_Store *s  = swashm_newstore(&r, 0);
        swashm_Exec  *x  = swashm_newexec(s, 0);
        EXPECT(ld.module && x);
        if (!ld.module || !x) {
            return;
        }
        swashm_Result res = swashm_instantiate(x, ld.module, 0, 0);
        EXPECT(res.status == SWASHM_OK);
        if (!res.instance) {
            return;
        }
        m14reset(M14_LOG);
        swashm_debughook(x, m14hook, 0);
        int mark = swashm_debugmark(res.instance, 0x2b, SWASHM_MARK_BREAK);
        EXPECT(mark == (debug ? 0 : -1));
        swashm_Val args[2] = {i32v(11), i32v(22)};
        swashm_Val out[2];
        res = swashm_call(x, exportfunc(res.instance, "swap"), args, 2, out,
                          2);
        EXPECT(res.status==SWASHM_OK && m14.n==debug);
        EXPECT(out[0].as.i32==22 && out[1].as.i32==11);
        if (debug) {
            EXPECT(m14.events[0]==SWASHM_EV_BREAK && m14.offsets[0]==0x2b);
            EXPECT(m14.nlocals == 2);
            EXPECT(m14.locals[0].as.i32==22 && m14.locals[1].as.i32==22);
            EXPECT(m14.nstack==1 && m14.stack[0].as.i32==11);
        }
    }
}


// M16: suspending at a debug stop and the GC readers. The hook may
// return SUSPEND at a site in the store's only running call: the call
// returns SWASHM_DEBUGSTOP, resumable, at the site, and the views work
// on any suspended exec. These tests reuse m14wasm (offsets above).
// m16start.wat, loaded with SWASHM_LOAD_DEBUG:
//   (import "env" "f" (func $f (param i32) (result i32)))
//   (global $g (export "g") (mut i32) (i32.const 0))
//   (func $start (global.set $g (call $f (i32.const 5))))  ; 39, 3b, 3d
//   (start $start)
// m16gc.wat, loaded with SWASHM_LOAD_DEBUG:
//   (type $s (struct (field (mut i32)) (field i64)))
//   (type $b (array (mut i8)))
//   "hold" (x): struct.new $s (x, 9), a nop at 49, struct.get $s 0
//   "churn" (n): n times drops a 1000-byte $b
//   "fault" (x): struct.new $s (x, 7), array.new_default $b 3,
//     unreachable at 73
// m16exn.wat, 3.0 without GC, loaded with SWASHM_LOAD_DEBUG:
//   (tag $e (export "e") (param i32))
//   "ex" (x): catches its own throw of $e (x) with catch_ref, leaving
//     x and the exnref on the stack at a nop at 53, then throw_ref,
//     which an outer try_table catches: returns x
//   "churn" (n): n times throws $e and catches it
// m16types.wat (GC, normal load), type indexes:
//   0 $all (struct i8 (mut i16) i32 i64 f32 f64 v128 anyref structref
//     funcref externref i31ref (ref null $all) (mut exnref))
//   1 $ai8 (array (mut i8)), 2 i16, 3 i32, 4 i64, 5 f32, 6 f64, 7 v128,
//   8 anyref, 9 funcref, 10 externref, 11 (array (mut (ref null $all))),
//   12 $dup (array i32), equivalent to 3
//   13 $arrs (struct of (ref $ai8) ... (ref $as), in order)
//   14 (func (param i32)), 15 (func), 16 mk's
//   (tag $e (export "e") (param i32))  (func $f (export "f"))
//   "mk" (externref x): an $all of 0x1ff, -2, -3, -4, 1.5, -2.5, v128
//     bytes 1..16, any.convert_extern x, struct.new_default $all, $f, x,
//     i31 -5, null, and an exnref of $e (77); and an $arrs of
//     [0x180 7] [0x18001 2] [-1 5] [-6 2^40] [1.5 -0.0] [3.25 -1]
//     [i32x4 1 2 3 4, i32x4 -1 -2 -3 -4] [i31 3, null] [$f null]
//     [x null] [null]
static unsigned char m16startwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x09, 0x02, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65,
    0x6e, 0x76, 0x01, 0x66, 0x00, 0x00, 0x03, 0x02, 0x01, 0x01, 0x06, 0x06,
    0x01, 0x7f, 0x01, 0x41, 0x00, 0x0b, 0x07, 0x05, 0x01, 0x01, 0x67, 0x03,
    0x00, 0x08, 0x01, 0x01, 0x0a, 0x0a, 0x01, 0x08, 0x00, 0x41, 0x05, 0x10,
    0x00, 0x24, 0x00, 0x0b, 0x00, 0x18, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01,
    0x0b, 0x02, 0x00, 0x01, 0x66, 0x01, 0x05, 0x73, 0x74, 0x61, 0x72, 0x74,
    0x07, 0x04, 0x01, 0x00, 0x01, 0x67,
};

static unsigned char m16gcwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x13, 0x04, 0x5f,
    0x02, 0x7f, 0x01, 0x7e, 0x00, 0x5e, 0x78, 0x01, 0x60, 0x01, 0x7f, 0x01,
    0x7f, 0x60, 0x01, 0x7f, 0x00, 0x03, 0x04, 0x03, 0x02, 0x03, 0x02, 0x07,
    0x18, 0x03, 0x04, 0x68, 0x6f, 0x6c, 0x64, 0x00, 0x00, 0x05, 0x63, 0x68,
    0x75, 0x72, 0x6e, 0x00, 0x01, 0x05, 0x66, 0x61, 0x75, 0x6c, 0x74, 0x00,
    0x02, 0x0a, 0x36, 0x03, 0x0e, 0x00, 0x20, 0x00, 0x42, 0x09, 0xfb, 0x00,
    0x00, 0x01, 0xfb, 0x02, 0x00, 0x00, 0x0b, 0x15, 0x00, 0x03, 0x40, 0x41,
    0xe8, 0x07, 0xfb, 0x07, 0x01, 0x1a, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22,
    0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x0f, 0x00, 0x20, 0x00, 0x42, 0x07, 0xfb,
    0x00, 0x00, 0x41, 0x03, 0xfb, 0x07, 0x01, 0x00, 0x0b,
};

static unsigned char m16exnwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x02, 0x7f,
    0x69, 0x03, 0x03, 0x02, 0x01, 0x00, 0x0d, 0x03, 0x01, 0x00, 0x00, 0x07,
    0x12, 0x03, 0x01, 0x65, 0x04, 0x00, 0x02, 0x65, 0x78, 0x00, 0x00, 0x05,
    0x63, 0x68, 0x75, 0x72, 0x6e, 0x00, 0x01, 0x0a, 0x3f, 0x02, 0x1e, 0x00,
    0x02, 0x7f, 0x1f, 0x40, 0x01, 0x00, 0x00, 0x00, 0x02, 0x02, 0x1f, 0x40,
    0x01, 0x01, 0x00, 0x00, 0x20, 0x00, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x01,
    0x0a, 0x0b, 0x00, 0x0b, 0x0b, 0x1e, 0x00, 0x03, 0x40, 0x02, 0x7f, 0x1f,
    0x40, 0x01, 0x00, 0x00, 0x00, 0x20, 0x00, 0x08, 0x00, 0x0b, 0x00, 0x0b,
    0x1a, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b,
};

static unsigned char m16typeswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x77, 0x11, 0x5f,
    0x0e, 0x78, 0x00, 0x77, 0x01, 0x7f, 0x00, 0x7e, 0x00, 0x7d, 0x00, 0x7c,
    0x00, 0x7b, 0x00, 0x6e, 0x00, 0x6b, 0x00, 0x70, 0x00, 0x6f, 0x00, 0x6c,
    0x00, 0x63, 0x00, 0x00, 0x69, 0x01, 0x5e, 0x78, 0x01, 0x5e, 0x77, 0x00,
    0x5e, 0x7f, 0x00, 0x5e, 0x7e, 0x00, 0x5e, 0x7d, 0x00, 0x5e, 0x7c, 0x00,
    0x5e, 0x7b, 0x00, 0x5e, 0x6e, 0x00, 0x5e, 0x70, 0x00, 0x5e, 0x6f, 0x00,
    0x5e, 0x63, 0x00, 0x01, 0x5e, 0x7f, 0x00, 0x5f, 0x0b, 0x64, 0x01, 0x00,
    0x64, 0x02, 0x00, 0x64, 0x03, 0x00, 0x64, 0x04, 0x00, 0x64, 0x05, 0x00,
    0x64, 0x06, 0x00, 0x64, 0x07, 0x00, 0x64, 0x08, 0x00, 0x64, 0x09, 0x00,
    0x64, 0x0a, 0x00, 0x64, 0x0b, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x00,
    0x00, 0x60, 0x01, 0x6f, 0x02, 0x64, 0x00, 0x64, 0x0d, 0x03, 0x03, 0x02,
    0x0f, 0x10, 0x0d, 0x03, 0x01, 0x00, 0x0e, 0x07, 0x0e, 0x03, 0x01, 0x65,
    0x04, 0x00, 0x01, 0x66, 0x00, 0x00, 0x02, 0x6d, 0x6b, 0x00, 0x01, 0x09,
    0x05, 0x01, 0x03, 0x00, 0x01, 0x00, 0x0a, 0xeb, 0x01, 0x02, 0x02, 0x00,
    0x0b, 0xe5, 0x01, 0x00, 0x41, 0xff, 0x03, 0x41, 0x7e, 0x41, 0x7d, 0x42,
    0x7c, 0x43, 0x00, 0x00, 0xc0, 0x3f, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x04, 0xc0, 0xfd, 0x0c, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x20, 0x00, 0xfb,
    0x1a, 0xfb, 0x01, 0x00, 0xd2, 0x00, 0x20, 0x00, 0x41, 0x7b, 0xfb, 0x1c,
    0xd0, 0x00, 0x02, 0x69, 0x1f, 0x40, 0x01, 0x03, 0x00, 0x41, 0xcd, 0x00,
    0x08, 0x00, 0x0b, 0x00, 0x0b, 0xfb, 0x00, 0x00, 0x41, 0x80, 0x03, 0x41,
    0x07, 0xfb, 0x08, 0x01, 0x02, 0x41, 0x81, 0x80, 0x06, 0x41, 0x02, 0xfb,
    0x08, 0x02, 0x02, 0x41, 0x7f, 0x41, 0x05, 0xfb, 0x08, 0x03, 0x02, 0x42,
    0x7a, 0x42, 0x80, 0x80, 0x80, 0x80, 0x80, 0x20, 0xfb, 0x08, 0x04, 0x02,
    0x43, 0x00, 0x00, 0xc0, 0x3f, 0x43, 0x00, 0x00, 0x00, 0x80, 0xfb, 0x08,
    0x05, 0x02, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x40, 0x44,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0xbf, 0xfb, 0x08, 0x06, 0x02,
    0xfd, 0x0c, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0xfd, 0x0c, 0xff, 0xff, 0xff, 0xff,
    0xfe, 0xff, 0xff, 0xff, 0xfd, 0xff, 0xff, 0xff, 0xfc, 0xff, 0xff, 0xff,
    0xfb, 0x08, 0x07, 0x02, 0x41, 0x03, 0xfb, 0x1c, 0xd0, 0x6e, 0xfb, 0x08,
    0x08, 0x02, 0xd2, 0x00, 0xd0, 0x70, 0xfb, 0x08, 0x09, 0x02, 0x20, 0x00,
    0xd0, 0x6f, 0xfb, 0x08, 0x0a, 0x02, 0xd0, 0x00, 0xfb, 0x08, 0x0b, 0x01,
    0xfb, 0x00, 0x0d, 0x0b,
};

typedef struct {
    swashm_DebugFrame frames[8];
    swashm_Size       nframes;
    swashm_Val        locals[16];
    swashm_Size       nlocals;
    swashm_Val        stack[16];
    swashm_Size       nstack;
    swashm_Val        stack1[16];   // frame 1's
    swashm_Size       nstack1;
} M16Views;

static char m16scratch[1<<20];

static void m16views(swashm_Exec *x, M16Views *v)
{
    swashm_Arena scratch = {m16scratch, m16scratch + sizeof(m16scratch)};
    memset(v, 0, sizeof(*v));
    v->nframes = swashm_debugframes(x, v->frames, 8);
    v->nlocals = swashm_debuglocals(x, 0, v->locals, 16);
    v->nstack  = swashm_debugstack(x, 0, v->stack, 16, scratch);
    v->nstack1 = swashm_debugstack(x, 1, v->stack1, 16, scratch);
}

static int m16vals(swashm_Val *a, swashm_Val *b, swashm_Size n)
{
    for (swashm_Size i = 0; i < n && i < 16; i++) {
        if (a[i].type!=b[i].type || memcmp(&a[i].as, &b[i].as, 16)) {
            return 0;
        }
    }
    return 1;
}

static int m16same(M16Views *a, M16Views *b)
{
    if (a->nframes!=b->nframes || a->nlocals!=b->nlocals ||
        a->nstack!=b->nstack || a->nstack1!=b->nstack1) {
        return 0;
    }
    for (swashm_Size i = 0; i < a->nframes && i < 8; i++) {
        swashm_DebugFrame *p = a->frames + i;
        swashm_DebugFrame *q = b->frames + i;
        if (p->frame.func!=q->frame.func ||
            p->frame.instance!=q->frame.instance ||
            p->frame.funcidx!=q->frame.funcidx ||
            p->frame.offset!=q->frame.offset ||
            p->frame.name.data!=q->frame.name.data ||
            p->frame.name.len!=q->frame.name.len ||
            p->debug!=q->debug || p->nlocals!=q->nlocals) {
            return 0;
        }
    }
    return m16vals(a->locals, b->locals, a->nlocals) &&
           m16vals(a->stack, b->stack, a->nstack) &&
           m16vals(a->stack1, b->stack1, a->nstack1);
}

static struct {
    int         ret;                // the hook's return at a site
    int         otherret;           //   at FAULT, THROW and OUTOFFUEL
    int         step;               // a step the hook arms at a site
    int         refill;             // OUTOFFUEL: pay the charge
    int         interrupt;          // a site asks for an interrupt, once
    int         forge;              // the hook writes e->suspendable 1
    int         n;
    int         events[64];
    swashm_Size offsets[64];        // frame 0's, -2 for no frame
    int         funcs[64];
    swashm_Size nframes[64];
    int         suspendable[64];
    int         marks[64];
    M16Views    hv;                 // the last event's views
    void      (*gc)(swashm_Exec *); // reads in the hook, if set
} m16;

static int m16hook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    swashm_Exec *x    = e->exec;
    int          i    = m16.n++;
    int          site = e->event==SWASHM_EV_BREAK ||
                        e->event==SWASHM_EV_STEP  ||
                        e->event==SWASHM_EV_PAUSE;
    m16views(x, &m16.hv);
    if (i < 64) {
        swashm_Size n = m16.hv.nframes;
        m16.events[i]      = e->event;
        m16.offsets[i]     = n ? m16.hv.frames[0].frame.offset : -2;
        m16.funcs[i]       = n ? m16.hv.frames[0].frame.funcidx : -2;
        m16.nframes[i]     = n;
        m16.suspendable[i] = e->suspendable;
        m16.marks[i]       = e->marks;
    }
    if (m16.gc) {
        m16.gc(x);
    }
    if (e->event==SWASHM_EV_OUTOFFUEL && m16.refill) {
        swashm_setfuel(x, e->need);
    }
    if (site && m16.step) {
        EXPECT(swashm_debugstep(x, m16.step, 0) == SWASHM_OK);
    }
    if (site && m16.interrupt) {
        swashm_interrupt(x);
        m16.interrupt = 0;
    }
    if (m16.forge) {
        e->suspendable = 1;         // no effect: decided before the hook
    }
    return site ? m16.ret : m16.otherret;
}

static void m16reset(int ret, int otherret)
{
    memset(&m16, 0, sizeof(m16));
    m16.ret      = ret;
    m16.otherret = otherret;
}

// x is suspended at the last event's site: its backtrace and views
static void m16atsite(swashm_Exec *x)
{
    swashm_Frame bt[8];
    M16Views     v;
    int          last = m16.n - 1;
    if (last<0 || last>=64) {
        EXPECT(0);
        return;
    }
    EXPECT(swashm_backtrace(x, bt, 8) == m16.nframes[last]);
    EXPECT(bt[0].offset == m16.offsets[last]);
    m16views(x, &v);
    EXPECT(m16same(&v, &m16.hv));
    EXPECT(swashm_debugpayload(x, v.locals, 16) == -1);
}

// A debug stop at the last event, a site in the store's only call
static void m16stopcheck(swashm_Exec *x, swashm_Result r)
{
    int last = m16.n - 1;
    EXPECT(r.status==SWASHM_DEBUGSTOP && r.resumable);
    EXPECT(streq(swashm_statusname(r.status), "debug stop"));
    EXPECT(last>=0 && last<64);
    if (last<0 || last>=64) {
        return;
    }
    EXPECT(m16.events[last] <= SWASHM_EV_PAUSE && m16.suspendable[last]);
    m16atsite(x);
}

typedef struct {
    swashm_Result r;
    swashm_Val    out;
    long long     fuel;             // left at the end
    int           stops;
} M16Run;

// Call f from a fixed fuel to its end, resuming each debug stop.
static M16Run m16run(swashm_Exec *x, swashm_Func *f, swashm_Val *args,
                     int nargs)
{
    M16Run run;
    memset(&run, 0, sizeof(run));
    swashm_setfuel(x, 1000000);
    run.r = swashm_call(x, f, args, nargs, &run.out, 1);
    while (run.r.status==SWASHM_DEBUGSTOP && run.stops<100) {
        run.stops++;
        m16stopcheck(x, run.r);
        run.r = swashm_resume(x);
    }
    run.fuel = swashm_fuel(x);
    swashm_setfuel(x, SWASHM_FUELMAX);
    return run;
}

// The same events, result and fuel whether the hook continues or
// suspends at each site: a break at brk (unless -1), a step the hook
// arms at each site (INTO also before the call), or a pause.
static void m16compare(swashm_Exec *x, swashm_Instance *inst,
                       char const *name, swashm_Val *args, int nargs,
                       swashm_Size brk, int step, int pause, int stops,
                       int want)
{
    M16Run      run[2];
    int         n[2];
    swashm_Size offs[2][64];
    int         evs[2][64];
    for (int k = 0; k < 2; k++) {
        m16reset(k ? SWASHM_DEBUG_SUSPEND : SWASHM_DEBUG_CONTINUE,
                 SWASHM_DEBUG_CONTINUE);
        m16.step = step;
        if (brk >= 0) {
            swashm_debugmark(inst, brk, SWASHM_MARK_BREAK);
        }
        if (step == SWASHM_STEP_INTO) {
            swashm_debugstep(x, SWASHM_STEP_INTO, 0);
        }
        if (pause) {
            swashm_debugpause(x);
        }
        run[k] = m16run(x, exportfunc(inst, name), args, nargs);
        n[k]   = m16.n;
        memcpy(offs[k], m16.offsets, sizeof(offs[k]));
        memcpy(evs[k], m16.events, sizeof(evs[k]));
        if (brk >= 0) {
            swashm_debugmark(inst, brk, 0);
        }
    }
    EXPECT(run[0].r.status==SWASHM_OK && run[1].r.status==SWASHM_OK);
    EXPECT(run[0].out.as.i32==want && run[1].out.as.i32==want);
    EXPECT(run[0].fuel == run[1].fuel);
    EXPECT(!run[0].stops && run[1].stops==stops);
    EXPECT(n[0]==stops && n[1]==stops);
    EXPECT(!memcmp(offs[0], offs[1], sizeof(offs[0])));
    EXPECT(!memcmp(evs[0], evs[1], sizeof(evs[0])));
}

enum {
    M16CB_PLAIN,            // x + 1
    M16CB_YIELD,            // yields, then 3x
    M16CB_NEST,             // inner(x) nested on its own exec
    M16CB_OTHER,            // inner(x) on m16other, its outermost call
    M16CB_PROBE,            // the views refuse a running exec
    M16CB_RESUME,           // resumes m16target: refused for reentry
    M16CB_PASSON,           // inner(x) nested, a failure passed on
};

static int          m16cbmode;
static swashm_Func *m16inner;
static swashm_Exec *m16other;
static swashm_Exec *m16target;
static int          m16cbcalls;

static int m16cb(swashm_Call *call)
{
    int           v   = (int)(unsigned)call->slots[0];
    swashm_Val    arg = i32v(v);
    swashm_Val    out;
    swashm_Result r;
    m16cbcalls++;
    switch (m16cbmode) {
    case M16CB_YIELD:
        if (!call->resumed) {
            return SWASHM_YIELDED;
        }
        v *= 3;
        break;
    case M16CB_NEST:
    case M16CB_OTHER:
        r = swashm_call(m16cbmode==M16CB_NEST ? call->exec : m16other,
                        m16inner, &arg, 1, &out, 1);
        EXPECT(r.status == SWASHM_OK);
        v = out.as.i32;
        break;
    case M16CB_PASSON:
        r = swashm_call(call->exec, m16inner, &arg, 1, &out, 1);
        if (r.status != SWASHM_OK) {
            return r.status;
        }
        v = out.as.i32;
        break;
    case M16CB_PROBE: {
        swashm_DebugFrame fr[4];
        swashm_Val        vals[4];
        swashm_Arena      sc = {m16scratch, m16scratch + sizeof(m16scratch)};
        swashm_Exec      *x  = call->exec;
        EXPECT(swashm_debugframes(x, fr, 4) == 0);
        EXPECT(swashm_debuglocals(x, 1, vals, 4) == -1);
        EXPECT(swashm_debugstack(x, 1, vals, 4, sc) == -1);
        EXPECT(swashm_debugpayload(x, vals, 4) == -1);
        EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_BADCALL);
        EXPECT(swashm_debugstep(x, SWASHM_STEP_OUT, 0) == SWASHM_BADCALL);
        if (m16target) {                    // suspended: viewable
            EXPECT(swashm_debugframes(m16target, fr, 4) > 0);
            EXPECT(swashm_debuglocals(m16target, 0, vals, 4) >= 0);
        }
        v += 1;
    } break;
    case M16CB_RESUME:
        r = swashm_resume(m16target);
        EXPECT(r.status == SWASHM_EXHAUSTED);
        v += 1;
        break;
    default:
        v += 1;
    }
    call->slots[0] = (unsigned)v;
    return SWASHM_OK;
}

static int m16f(swashm_Call *call)
{
    call->slots[0] = (unsigned)(2*(int)(unsigned)call->slots[0]);
    return SWASHM_OK;
}

static char m16permmem[2<<20];
static swashm_Arena m16perm = {m16permmem, m16permmem + sizeof(m16permmem)};

static swashm_Module *m16load(unsigned char *wasm, swashm_Size len,
                              unsigned flags, unsigned features)
{
    swashm_Arena      scratch = {0, 0};
    swashm_Str        input   = {wasm, len};
    swashm_LoadConfig conf;
    memset(&conf, 0, sizeof(conf));
    conf.flags    = flags;
    conf.features = features;
    swashm_Load ld = swashm_load(&m16perm, scratch, input, &conf);
    EXPECT(ld.module != 0);
    if (!ld.module) {
        fprintf(stderr, "api: m16: %.*s\n", (int)ld.message.len,
                (char *)ld.message.data);
    }
    return ld.module;
}

#define M16LOAD(w, fl, fe) m16load(w, COUNT(w), fl, fe)

// Module layout: debuginfo's functions and code section, debugfuncat,
// and the perm bound of custom sections
static void m16layout(swashm_Module *m)
{
    swashm_DebugInfo info = swashm_debuginfo(m);
    EXPECT(info.debug && info.nfuncs==14 && info.nfuncimports==2);
    EXPECT(info.startfunc==-1 && info.code==0xd5);
    EXPECT(m14wasm[info.code]==12 && m14wasm[info.code-3]==10);

    // Every byte of every entry, its size included, maps to its function,
    // the entries' count to the first
    swashm_Size end = 0;
    for (int f = 2; f < 14; f++) {
        swashm_DebugFunc df = swashm_debugfunc(m, f);
        end = df.body + df.size;
    }
    EXPECT(end == 0x176);
    int bad = 0;
    for (swashm_Size off = info.code; off < end; off++) {
        int want = -1;
        for (int f = 2; f<14 && want<0; f++) {
            swashm_DebugFunc df = swashm_debugfunc(m, f);
            want = off<df.body+df.size ? f : -1;
        }
        swashm_DebugFunc at = swashm_debugfuncat(m, off);
        bad += at.funcidx!=want || (want>=0 && at.body!=
               swashm_debugfunc(m, want).body);
    }
    EXPECT(!bad);
    EXPECT(swashm_debugfuncat(m, 0xd5).funcidx == 2);
    EXPECT(swashm_debugfuncat(m, 0xd6).funcidx == 2);   // add's size
    EXPECT(swashm_debugfuncat(m, 0xde).funcidx == 3);   // sum's size
    EXPECT(swashm_debugfuncat(m, 0x175).funcidx == 13);
    EXPECT(streq(swashm_debugfuncat(m, 0x10f).name, "inner"));
    EXPECT(swashm_debugfuncat(m, 0xd4).funcidx == -1);
    EXPECT(swashm_debugfuncat(m, 0).funcidx == -1);
    EXPECT(swashm_debugfuncat(m, 0x176).funcidx == -1);
    EXPECT(swashm_debugfuncat(m, COUNT(m14wasm)).funcidx == -1);
    EXPECT(swashm_debugfuncat(m, -1).funcidx == -1);
    EXPECT(swashm_debugfuncat(0, 0xd8).funcidx == -1);

    // Without SWASHM_LOAD_DEBUG: -1s and zeros
    swashm_Module   *plain = M16LOAD(m14wasm, 0, 0);
    swashm_DebugInfo pi    = swashm_debuginfo(plain);
    EXPECT(!pi.debug && !pi.nsites && !pi.bytes.data && !pi.bytes.len);
    EXPECT(pi.code==-1 && pi.startfunc==-1);
    EXPECT(!pi.nfuncs && !pi.nfuncimports);
    EXPECT(swashm_debugfuncat(plain, 0xd8).funcidx == -1);
    pi = swashm_debuginfo(0);
    EXPECT(!pi.debug && pi.code==-1 && pi.startfunc==-1 && !pi.nfuncs);

    // Starts: defined, imported (no code section), and after an import
    unsigned dbg = SWASHM_LOAD_DEBUG | SWASHM_LOAD_NAMES;
    swashm_Module *sm = M16LOAD(startwasm, dbg, 0);
    swashm_Module *hs = M16LOAD(hoststartwasm, dbg, 0);
    swashm_Module *st = M16LOAD(m16startwasm, dbg, 0);
    info = swashm_debuginfo(sm);
    EXPECT(info.nfuncs==1 && !info.nfuncimports && !info.startfunc);
    EXPECT(info.code>0 && startwasm[info.code]==1 &&
           startwasm[info.code-2]==10);
    EXPECT(swashm_debugfuncat(sm, info.code).funcidx == 0);
    info = swashm_debuginfo(hs);
    EXPECT(info.debug && info.nfuncs==1 && info.nfuncimports==1);
    EXPECT(!info.startfunc && info.code==-1);
    EXPECT(swashm_debugfuncat(hs, 0).funcidx == -1);
    info = swashm_debuginfo(st);
    EXPECT(info.nfuncs==2 && info.nfuncimports==1 && info.startfunc==1);
    EXPECT(info.code == 0x36);
    EXPECT(swashm_debugfuncat(st, 0x35).funcidx == -1);
    EXPECT(swashm_debugfuncat(st, 0x36).funcidx == 1);
    EXPECT(streq(swashm_debugfuncat(st, 0x3f).name, "start"));
    EXPECT(swashm_debugfuncat(st, 0x40).funcidx == -1);

    // Custom sections other than "name" cost at most
    // SWASHM_LOAD_PERM_PER_CUSTOM_BYTE each, also under DEBUG
    enum { CUSTOM = 4000, CLEN = 8 + 3 + 2 + CUSTOM };
    static unsigned char cw[CLEN];
    static char cperm[SWASHM_LOAD_PERM_PER_BYTE_DEBUG*8 +
                      SWASHM_LOAD_PERM_PER_CUSTOM_BYTE*(CLEN - 8) +
                      SWASHM_LOAD_PERM_FIXED];
    static unsigned char const head[] = {0, 0x61, 0x73, 0x6d, 1, 0, 0, 0};
    memcpy(cw, head, 8);
    cw[8]  = 0;                                     // custom, then size
    cw[9]  = (unsigned char)(((2 + CUSTOM) & 0x7f) | 0x80);
    cw[10] = (unsigned char)((2 + CUSTOM) >> 7);
    cw[11] = 1;
    cw[12] = 'x';
    swashm_Arena      cp = {cperm, cperm + sizeof(cperm)};
    swashm_Arena      scratch = {0, 0};
    swashm_Str        cs = {cw, CLEN};
    swashm_LoadConfig conf;
    memset(&conf, 0, sizeof(conf));
    conf.flags = SWASHM_LOAD_DEBUG | SWASHM_LOAD_CUSTOM;
    swashm_Load ld = swashm_load(&cp, scratch, cs, &conf);
    EXPECT(ld.module && swashm_debuginfo(ld.module).bytes.len==CLEN);
}

// (module
//   (import "m" "t" (table 1 funcref))
//   (table $t 2 4 funcref)
//   (elem (table $t) (i32.const 0) func $a)
//   (func $a)
//   (func $b)
//   (func (export "swap")
//     (table.set $t (i32.const 0) (ref.func $b))
//     (drop (table.grow $t (ref.func $a) (i32.const 1)))
//     (unreachable))
//   (elem declare func $b))
static unsigned char m16tablewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x02, 0x09, 0x01, 0x01, 0x6d, 0x01, 0x74, 0x01, 0x70, 0x00,
    0x01, 0x03, 0x04, 0x03, 0x00, 0x00, 0x00, 0x04, 0x05, 0x01, 0x70, 0x01,
    0x02, 0x04, 0x07, 0x08, 0x01, 0x04, 0x73, 0x77, 0x61, 0x70, 0x00, 0x02,
    0x09, 0x0d, 0x02, 0x02, 0x01, 0x41, 0x00, 0x0b, 0x00, 0x01, 0x00, 0x03,
    0x00, 0x01, 0x01, 0x0a, 0x19, 0x03, 0x02, 0x00, 0x0b, 0x02, 0x00, 0x0b,
    0x11, 0x00, 0x41, 0x00, 0xd2, 0x01, 0x26, 0x01, 0xd2, 0x00, 0x41, 0x01,
    0xfc, 0x0f, 0x01, 0x1a, 0x00, 0x0b,
};

typedef struct {
    swashm_Instance *inst;
    int              faults;
} M16Table;

static int m16tablehook(void *ctx, swashm_DebugEvent *e)
{
    M16Table        *c    = (M16Table *)ctx;
    swashm_Instance *inst = c->inst;
    if (e->event != SWASHM_EV_FAULT) {
        return SWASHM_DEBUG_SUSPEND;
    }
    c->faults++;
    swashm_Table *t = swashm_tableof(inst, 1);
    EXPECT(t && swashm_tablesize(t)==3);
    EXPECT(swashm_tableget(t, 0).as.func == swashm_funcof(inst, 1));
    EXPECT(!swashm_tableget(t, 1).as.func);
    EXPECT(swashm_tableget(t, 2).as.func == swashm_funcof(inst, 0));
    return SWASHM_DEBUG_CONTINUE;
}

// An unexported table by index, as a debugger reads it: on a suspended
// exec, then in the hook once the code has changed it
static void m16tables(swashm_Store *s, swashm_Exec *x)
{
    swashm_Module *m = M16LOAD(m16tablewasm, SWASHM_LOAD_DEBUG, 0);
    swashm_ExternType tt = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF,
                                  1, 1, SWASHM_HASMAX);
    swashm_Table *t = swashm_newtable(s, &tt, typed(SWASHM_FUNCREF));
    EXPECT(m && t);
    if (!m || !t) {
        return;
    }
    swashm_Extern imp = ext(SWASHM_EXTERN_TABLE, t);
    swashm_Result res = swashm_instantiate(x, m, &imp, 1);
    EXPECT(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    M16Table c = {res.instance, 0};
    EXPECT(swashm_tableof(c.inst, 0) == t);
    EXPECT(!swashm_tableof(c.inst, 2) && !swashm_tableof(c.inst, -1));
    swashm_debughook(x, m16tablehook, &c);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_INTO, 0) == SWASHM_OK);
    res = swashm_call(x, exportfunc(c.inst, "swap"), 0, 0, 0, 0);
    EXPECT(res.status == SWASHM_DEBUGSTOP);
    t = swashm_tableof(c.inst, 1);
    EXPECT(t && swashm_tablesize(t)==2);
    EXPECT(swashm_tableget(t, 0).as.func == swashm_funcof(c.inst, 0));
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(c.faults == 1);
    swashm_debughook(x, 0, 0);
}

// Function identity: funcinfo and funcof
static void m16funcs(swashm_Exec *x, swashm_Instance *inst, swashm_Func *cb)
{
    swashm_Func *inner = exportfunc(inst, "inner");
    EXPECT(swashm_funcof(inst, 0) == cb);
    EXPECT(swashm_funcof(inst, 5) == inner);
    EXPECT(swashm_funcof(inst, 3) == exportfunc(inst, "sum"));
    EXPECT(!swashm_funcof(inst, 14) && !swashm_funcof(inst, -1));
    EXPECT(!swashm_funcof(0, 0));

    swashm_Frame fi = swashm_funcinfo(inner);
    EXPECT(fi.func==inner && fi.instance==inst && fi.funcidx==5);
    EXPECT(fi.offset==-1 && streq(fi.name, "inner"));
    fi = swashm_funcinfo(cb);
    EXPECT(fi.func==cb && !fi.instance && fi.funcidx==-1 && fi.offset==-1);
    EXPECT(!fi.name.len);
    fi = swashm_funcinfo(0);
    EXPECT(!fi.func && !fi.instance && fi.funcidx==-1 && fi.offset==-1);

    // An import of Wasm: its definer's
    swashm_Extern fimp = ext(SWASHM_EXTERN_FUNC, inner);
    swashm_Result res  = swashm_instantiate(x, LOAD(mixwasm), &fimp, 1);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Func *imp = swashm_funcof(res.instance, 0);
        EXPECT(imp == inner);
        fi = swashm_funcinfo(imp);
        EXPECT(fi.instance==inst && fi.funcidx==5 && streq(fi.name, "inner"));
        fi = swashm_funcinfo(swashm_funcof(res.instance, 1));
        EXPECT(fi.instance==res.instance && fi.funcidx==1 && !fi.name.len);
        EXPECT(fi.func == exportfunc(res.instance, "callf"));
        EXPECT(!swashm_funcof(res.instance, 2));
    }
}

// Marks in the event, and debugmark's read
static void m16marks(swashm_Exec *x, swashm_Instance *inst)
{
    swashm_Val args[2] = {i32v(2), i32v(3)};
    swashm_Val out;
    EXPECT(swashm_debugmark(inst, 0xeb, 0x83) == 0);
    EXPECT(swashm_debugmark(inst, 0xeb, -1) == 0x83);
    EXPECT(swashm_debugmark(inst, 0xeb, -1) == 0x83);  // unchanged
    EXPECT(swashm_debugmark(inst, 0xeb, -2) == -1);
    EXPECT(swashm_debugmark(inst, 0xeb, -1) == 0x83);
    EXPECT(swashm_debugmark(inst, 0xec, -1) == -1);    // no site
    EXPECT(swashm_debugmark(inst, 0xed, SWASHM_MARK_STMT) == 0);
    EXPECT(swashm_debugmark(inst, 0xef, -1) == 0);

    // BREAK, then STEP into a STMT site and an unmarked one
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    m16.step = SWASHM_STEP_INTO;
    args[0] = i32v(1);
    swashm_Result res = swashm_call(x, exportfunc(inst, "sum"), args, 1,
                                    &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1);
    EXPECT(m16.n>=4 && m16.events[0]==SWASHM_EV_BREAK);
    EXPECT(m16.offsets[0]==0xeb && m16.marks[0]==0x83);
    EXPECT(m16.events[1]==SWASHM_EV_STEP && m16.offsets[1]==0xed);
    EXPECT(m16.marks[1] == SWASHM_MARK_STMT);
    EXPECT(m16.offsets[2]==0xef && !m16.marks[2]);
    swashm_debugmark(inst, 0xeb, 0);
    swashm_debugmark(inst, 0xed, 0);

    // PAUSE at a site with the debugger's own marks, then FAULT: 0
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(inst, 0xd8, 0x40);
    swashm_debugpause(x);
    args[0] = i32v(2);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5 && m16.n==1);
    EXPECT(m16.events[0]==SWASHM_EV_PAUSE && m16.marks[0]==0x40);
    EXPECT(swashm_debugmark(inst, 0xd8, 0) == 0x40);
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(inst, 0x128, 0xff);            // BREAK, then FAULT
    res = swashm_call(x, exportfunc(inst, "t1"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && m16.n==2);
    EXPECT(m16.events[0]==SWASHM_EV_BREAK && m16.marks[0]==0xff);
    EXPECT(m16.events[1]==SWASHM_EV_FAULT && !m16.marks[1]);
    swashm_debugmark(inst, 0x128, 0);
}

// SUSPEND where it acts as CONTINUE, and refusals
static void m16continue(swashm_Exec *x, swashm_Instance *inst)
{
    swashm_Val    arg = i32v(6);
    swashm_Val    out;
    swashm_Result res;

    // A nested activation: not suspendable; the bottom site is
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_SUSPEND);
    m16cbmode = M16CB_NEST;
    swashm_debugmark(inst, 0x115, SWASHM_MARK_BREAK);
    swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
    m16stopcheck(x, res);
    EXPECT(m16.n==1 && m16.offsets[0]==0x115 && m16.suspendable[0]);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012);
    EXPECT(m16.n==2 && m16.offsets[1]==0x10f && m16.nframes[1]==3);
    EXPECT(m16.events[1]==SWASHM_EV_BREAK && !m16.suspendable[1]);
    swashm_debugmark(inst, 0x115, 0);

    // A hook that writes suspendable can't stop the nested activation,
    // and later fuel stops, without the hook, resume where they stopped
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    m16.forge = 1;
    m16cbmode = M16CB_NEST;
    res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012);
    EXPECT(m16.n==1 && m16.offsets[0]==0x10f && !m16.suspendable[0]);
    swashm_debughook(x, 0, 0);
    swashm_Func *sum  = exportfunc(inst, "sum");
    swashm_setfuel(x, 1000000);
    res = swashm_call(x, sum, &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_OK);
    int       want = out.as.i32;
    long long full = 1000000 - swashm_fuel(x);
    for (long long f = 1; f < full; f += 3) {
        swashm_setfuel(x, f);
        out = i32v(0);
        res = swashm_call(x, sum, &arg, 1, &out, 1);
        for (long long g = 3; res.status == SWASHM_OUTOFFUEL; g *= 2) {
            swashm_setfuel(x, g);       // doubling: a charge may be larger
            res = swashm_resume(x);
        }
        EXPECT(res.status==SWASHM_OK && out.as.i32==want);
    }
    swashm_setfuel(x, SWASHM_FUELMAX);
    swashm_debughook(x, m16hook, 0);

    // Another exec's outermost call from a host function: store depth 2
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_SUSPEND);
    m16cbmode = M16CB_OTHER;
    res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012);
    EXPECT(m16.n==1 && m16.offsets[0]==0x10f && m16.nframes[0]==1);
    EXPECT(!m16.suspendable[0]);
    EXPECT(swashm_resume(m16other).status == SWASHM_BADCALL);

    // While x is suspended, the other exec's outermost call suspends too
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_SUSPEND);
    swashm_debugmark(inst, 0x115, SWASHM_MARK_BREAK);
    m16cbmode = M16CB_PLAIN;
    res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_DEBUGSTOP);
    swashm_Val    arg2 = i32v(4);
    swashm_Val    out2;
    swashm_Result r2   = swashm_call(m16other, exportfunc(inst, "inner"),
                                     &arg2, 1, &out2, 1);
    m16stopcheck(m16other, r2);
    EXPECT(m16.n==2 && m16.suspendable[1]);
    EXPECT(swashm_resume(m16other).status==SWASHM_OK && out2.as.i32==8);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1007 && m16.n==2);
    swashm_debugmark(inst, 0x115, 0);
    swashm_debugmark(inst, 0x10f, 0);

    // FAULT, THROW and OUTOFFUEL: not suspendable
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_SUSPEND);
    res = swashm_call(x, exportfunc(inst, "t1"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(m16.n==1 && m16.events[0]==SWASHM_EV_FAULT);
    EXPECT(!m16.suspendable[0] && !m16.marks[0]);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_SUSPEND);
    res = swashm_call(x, exportfunc(inst, "catcher"), 0, 0, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==42);
    EXPECT(m16.n==1 && m16.events[0]==SWASHM_EV_THROW);
    EXPECT(!m16.suspendable[0] && !m16.marks[0]);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_SUSPEND);
    swashm_setfuel(x, 10);
    arg = i32v(1000);
    res = swashm_call(x, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);  // declined
    EXPECT(m16.n==1 && m16.events[0]==SWASHM_EV_OUTOFFUEL);
    EXPECT(!m16.suspendable[0] && !m16.marks[0]);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==500500 && m16.n==1);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_SUSPEND);   // paid
    m16.refill = 1;
    swashm_setfuel(x, 10);
    res = swashm_call(x, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==500500 && m16.n>100);
    swashm_setfuel(x, SWASHM_FUELMAX);

    // Refusals: an idle exec, and a running one from its host function
    swashm_DebugFrame fr[4];
    swashm_Val        vals[4];
    swashm_Arena      sc = {m16scratch, m16scratch + sizeof(m16scratch)};
    EXPECT(swashm_debugframes(x, fr, 4) == 0);
    EXPECT(swashm_debuglocals(x, 0, vals, 4) == -1);
    EXPECT(swashm_debugstack(x, 0, vals, 4, sc) == -1);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_BADCALL);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OUT, 0) == SWASHM_BADCALL);
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    m16cbmode = M16CB_PROBE;
    arg = i32v(6);
    res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1007);

    // ... and from a host function, a suspended exec is viewable
    swashm_debugmark(inst, 0xeb, SWASHM_MARK_BREAK);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    arg2 = i32v(3);
    r2   = swashm_call(m16other, exportfunc(inst, "sum"), &arg2, 1, &out2, 1);
    EXPECT(r2.status == SWASHM_DEBUGSTOP);
    swashm_debugmark(inst, 0xeb, 0);
    m16target  = m16other;
    m16cbcalls = 0;
    res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1007 && m16cbcalls==1);
    m16target = 0;
    m16cbmode = M16CB_PLAIN;
    r2 = swashm_resume(m16other);
    EXPECT(r2.status==SWASHM_OK && out2.as.i32==6);
}

// Views and steps on a suspended exec
static void m16suspended(swashm_Exec *x, swashm_Exec *xi,
                         swashm_Instance *inst, swashm_Func *cb)
{
    swashm_Val    arg = i32v(4);
    swashm_Val    out;
    swashm_Result res;
    M16Views      v;

    // At a break in inner: the views, then OUT armed while suspended
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "outer"), &arg, 1, &out, 1);
    m16stopcheck(x, res);
    m16views(x, &v);
    EXPECT(v.nframes==2 && v.frames[0].frame.funcidx==5);
    EXPECT(v.frames[0].frame.offset==0x10f && v.frames[0].debug);
    EXPECT(v.frames[1].frame.offset==0x107 && v.frames[0].nlocals==1);
    EXPECT(v.nlocals==1 && v.locals[0].as.i32==4);
    EXPECT(v.nstack==1 && v.stack[0].as.i32==4);
    EXPECT(v.nstack1==1 && v.stack1[0].as.i32==100);
    EXPECT(swashm_debuglocals(x, 2, v.locals, 16) == -1);
    swashm_debugmark(inst, 0x10f, 0);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OUT, 0) == SWASHM_OK);
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(m16.n==2 && m16.events[1]==SWASHM_EV_STEP);
    EXPECT(m16.offsets[1]==0x109 && m16.nframes[1]==1);
    EXPECT(m16.hv.nstack==2 && m16.hv.stack[1].as.i32==8);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_OK);
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(m16.n==3 && m16.offsets[2]==0x10a);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==108 && m16.n==3);

    // OVER from inner's site; OVER at the call; INTO; NONE
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "outer"), &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_DEBUGSTOP);
    swashm_debugmark(inst, 0x10f, 0);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_OK);
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(m16.n==2 && m16.offsets[1]==0x111 && m16.funcs[1]==5);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_NONE, 0) == SWASHM_OK);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==108 && m16.n==2);

    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(inst, 0x107, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "outer"), &arg, 1, &out, 1);
    EXPECT(res.status == SWASHM_DEBUGSTOP);
    swashm_debugmark(inst, 0x107, 0);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_OK);
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(m16.n==2 && m16.offsets[1]==0x109);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_INTO, 0) == SWASHM_OK);
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(m16.n==3 && m16.offsets[2]==0x10a);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==108 && m16.n==3);

    // The stop clears the step and the pause; one armed in the hook at
    // the stop lasts through the suspension
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_Val args[2] = {i32v(2), i32v(3)};
    swashm_debugstep(x, SWASHM_STEP_INTO, 0);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    m16stopcheck(x, res);
    EXPECT(m16.n==1 && m16.events[0]==SWASHM_EV_STEP);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5 && m16.n==1);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugpause(x);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    m16stopcheck(x, res);
    EXPECT(m16.n==1 && m16.events[0]==SWASHM_EV_PAUSE);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5 && m16.n==1);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    m16.step = SWASHM_STEP_OVER;
    swashm_debugpause(x);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    m16stopcheck(x, res);
    m16.step = 0;
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(m16.n==2 && m16.events[1]==SWASHM_EV_STEP);
    EXPECT(m16.offsets[1] == 0xda);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5 && m16.n==2);

    // YIELDED: the host function innermost; OVER returns to its caller
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    m16cbmode = M16CB_YIELD;
    arg = i32v(6);
    res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable && !m16.n);
    m16views(x, &v);
    EXPECT(v.nframes == 2);
    EXPECT(v.frames[0].frame.func==cb && v.frames[0].frame.funcidx==-1);
    EXPECT(!v.frames[0].debug && v.frames[0].nlocals==-1);
    EXPECT(v.frames[1].frame.funcidx==6 && v.frames[1].frame.offset==0x11a);
    EXPECT(v.nlocals==-1 && v.nstack==-1);
    EXPECT(v.nstack1==1 && v.stack1[0].as.i32==1000);
    EXPECT(swashm_debuglocals(x, 1, v.locals, 16)==1 &&
           v.locals[0].as.i32==6);
    swashm_Frame bt[4];
    EXPECT(swashm_backtrace(x, bt, 4)==2 && bt[1].offset==0x11a);
    EXPECT(swashm_debugpayload(x, v.locals, 16) == -1);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_OK);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1018);
    EXPECT(m16.n==1 && m16.events[0]==SWASHM_EV_STEP);
    EXPECT(m16.offsets[0]==0x11c && m16.hv.nstack==2);
    m16cbmode = M16CB_PLAIN;

    // OUTOFFUEL without a hook, and declined by one: the hook's views
    swashm_debughook(x, 0, 0);
    swashm_setfuel(x, 40);
    arg = i32v(1000);
    res = swashm_call(x, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable);
    m16views(x, &v);
    EXPECT(v.nframes==1 && v.frames[0].frame.funcidx==3);
    EXPECT(v.frames[0].frame.offset>=0xe2 && v.frames[0].frame.offset<0xff);
    EXPECT(v.nlocals==2 && v.locals[0].type==SWASHM_I32);
    EXPECT(v.nstack>=0 && v.nstack1==-1);
    EXPECT(swashm_backtrace(x, bt, 4)==1 &&
           bt[0].offset==v.frames[0].frame.offset);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==500500);
    swashm_debughook(x, m16hook, 0);

    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    swashm_setfuel(x, 40);
    res = swashm_call(x, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable && m16.n==1);
    M16Views hv = m16.hv;
    m16views(x, &v);
    EXPECT(m16same(&v, &hv) && v.nframes==1 && v.nlocals==2);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_OK);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==500500 && m16.n==2);
    EXPECT(m16.events[1]==SWASHM_EV_STEP && m16.funcs[1]==3);

    // OUTOFFUEL before the callee is entered: OVER, its first site
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    swashm_setfuel(x, 0);
    res = swashm_call(x, exportfunc(inst, "add"), args, 2, &out, 1);
    EXPECT(res.status==SWASHM_OUTOFFUEL && res.resumable && m16.n==1);
    m16views(x, &v);
    EXPECT(v.nframes==1 && v.frames[0].frame.funcidx==2);
    EXPECT(v.frames[0].frame.offset==-1 && v.frames[0].nlocals==-1);
    EXPECT(v.nlocals==-1 && v.nstack==-1);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_OVER, 0) == SWASHM_OK);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5 && m16.n==2);
    EXPECT(m16.events[1]==SWASHM_EV_STEP && m16.offsets[1]==0xd8);

    // INTERRUPTED, at a refill after the hook asked for it
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    m16.interrupt = 1;
    swashm_debugmark(inst, 0xeb, SWASHM_MARK_BREAK);
    arg = i32v(100);
    res = swashm_call(xi, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_INTERRUPTED && res.resumable);
    swashm_debugmark(inst, 0xeb, 0);
    m16views(xi, &v);
    EXPECT(v.nframes==1 && v.frames[0].frame.funcidx==3);
    EXPECT(v.frames[0].frame.offset>=0xe2 && v.frames[0].frame.offset<0xff);
    EXPECT(v.nlocals==2 && v.locals[1].type==SWASHM_I32);
    EXPECT(v.nstack >= 0);
    EXPECT(swashm_backtrace(xi, bt, 4)==1 &&
           bt[0].offset==v.frames[0].frame.offset);
    int n = m16.n;
    EXPECT(swashm_debugstep(xi, SWASHM_STEP_OVER, 0) == SWASHM_OK);
    res = swashm_resume(xi);
    EXPECT(res.status==SWASHM_OK && out.as.i32==5050 && m16.n==n+1);
    EXPECT(m16.events[n]==SWASHM_EV_STEP && m16.funcs[n]==3);

    // A fuel stop a host function passed on from its nested call: the
    // views show the live stack, the host function innermost, and the
    // backtrace the nested call's frames above it too (fuzz_run, M16)
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    m16cbmode = M16CB_PASSON;
    arg = i32v(6);
    int found = 0;
    for (long long f = 1; f<10000 && !found; f++) {
        swashm_setfuel(x, f);
        res = swashm_call(x, exportfunc(inst, "viahost"), &arg, 1, &out, 1);
        found = res.status==SWASHM_OUTOFFUEL && swashm_backtrace(x, 0, 0)==3;
        if (res.resumable && !found) {
            swashm_abandon(x);
        }
    }
    EXPECT(found && res.resumable);
    EXPECT(swashm_backtrace(x, bt, 4) == 3);
    EXPECT(bt[0].funcidx==5 && bt[1].func==cb && bt[1].funcidx==-1);
    EXPECT(bt[2].funcidx==6 && bt[2].offset==0x11a);
    m16views(x, &v);
    EXPECT(v.nframes==2 && v.frames[0].frame.func==cb);
    EXPECT(v.frames[0].frame.funcidx==-1 && v.frames[0].nlocals==-1);
    EXPECT(v.frames[1].frame.funcidx==6 && v.frames[1].frame.offset==0x11a);
    swashm_setfuel(x, SWASHM_FUELMAX);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1012);
    m16cbmode = M16CB_PLAIN;
}

// Abandon, a resume refused for reentry, and a hook cleared while
// suspended
static void m16lifetime(swashm_Exec *x, swashm_Instance *inst,
                        swashm_Module *m)
{
    swashm_Val    arg = i32v(5);
    swashm_Val    out;
    swashm_Result res;

    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(inst, 0xeb, SWASHM_MARK_BREAK);
    res = swashm_call(x, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    m16stopcheck(x, res);
    swashm_abandon(x);
    EXPECT(swashm_resume(x).status == SWASHM_BADCALL);
    swashm_DebugFrame fr[2];
    EXPECT(swashm_debugframes(x, fr, 2) == 0);
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    res = swashm_call(x, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==15 && m16.n==5);
    EXPECT(m16.offsets[0]==0xeb && m16.offsets[4]==0xeb);

    // Cleared while suspended: resume runs to the end
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    res = swashm_call(x, exportfunc(inst, "sum"), &arg, 1, &out, 1);
    m16stopcheck(x, res);
    swashm_debughook(x, 0, 0);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==15 && m16.n==1);
    swashm_debughook(x, m16hook, 0);
    swashm_debugmark(inst, 0xeb, 0);

    // A store that allows one run: a resume from a host function is
    // refused, the exec still suspended at its site, then resumed
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.reentry = 1;
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Arena  r  = region(1<<20);
    swashm_Store *s  = swashm_newstore(&r, &c);
    swashm_Exec  *xs = swashm_newexec(s, &xc);
    swashm_Exec  *xh = swashm_newexec(s, &xc);
    EXPECT(s && xs && xh);
    if (!xh) {
        return;
    }
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv  = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Func     *hcb = swashm_newfunc(s, ii, m16cb, 0);
    swashm_Extern    imp[2] = {
        ext(SWASHM_EXTERN_FUNC, hcb),
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, nop, 0)),
    };
    res = swashm_instantiate(xs, m, imp, 2);
    EXPECT(res.status == SWASHM_OK);
    if (!res.instance) {
        return;
    }
    swashm_Instance *si = res.instance;
    swashm_debughook(xs, m16hook, 0);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(si, 0xeb, SWASHM_MARK_BREAK);
    res = swashm_call(xs, exportfunc(si, "sum"), &arg, 1, &out, 1);
    m16stopcheck(xs, res);
    swashm_debugmark(si, 0xeb, 0);
    m16target = xs;
    m16cbmode = M16CB_RESUME;
    swashm_Val hv = i32v(1);
    swashm_Val ho;
    res = swashm_call(xh, hcb, &hv, 1, &ho, 1);
    EXPECT(res.status==SWASHM_OK && ho.as.i32==2);
    m16cbmode = M16CB_PLAIN;
    m16target = 0;
    m16atsite(xs);
    res = swashm_resume(xs);
    EXPECT(res.status==SWASHM_OK && out.as.i32==15 && m16.n==1);
}

// A start function suspended inside swashm_instantiate
static void m16start(swashm_Exec *x, swashm_Store *s)
{
    unsigned       dbg = SWASHM_LOAD_DEBUG | SWASHM_LOAD_NAMES;
    swashm_Module *m   = M16LOAD(m16startwasm, dbg, 0);
    if (!m) {
        return;
    }
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_Extern    imp = ext(SWASHM_EXTERN_FUNC,
                               swashm_newfunc(s, ii, m16f, 0));
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugstep(x, SWASHM_STEP_INTO, 0);
    swashm_Result res = swashm_instantiate(x, m, &imp, 1);
    swashm_Instance *inst = res.instance;
    m16stopcheck(x, res);
    EXPECT(inst != 0);
    if (!inst) {
        return;
    }
    EXPECT(m16.n==1 && m16.events[0]==SWASHM_EV_STEP);
    EXPECT(m16.offsets[0]==0x39 && m16.funcs[0]==1);
    EXPECT(streq(m16.hv.frames[0].frame.name, "start"));
    EXPECT(swashm_instancestate(inst) == SWASHM_INITIALIZING);
    swashm_Val a = i32v(1);
    swashm_Val o;
    EXPECT(swashm_call(x, m16inner, &a, 1, &o, 1).status == SWASHM_BADCALL);
    EXPECT(swashm_debugstep(x, SWASHM_STEP_INTO, 0) == SWASHM_OK);
    m16.step = SWASHM_STEP_INTO;            // then once more, in the hook
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(res.instance==inst && m16.offsets[1]==0x3b);
    m16.step = 0;
    res = swashm_resume(x);
    m16stopcheck(x, res);
    EXPECT(m16.offsets[2] == 0x3d);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && res.instance==inst && !res.resumable);
    EXPECT(m16.n == 3);
    EXPECT(swashm_instancestate(inst) == SWASHM_READY);
    swashm_Extern g = swashm_export(inst, S("g"));
    EXPECT(g.kind==SWASHM_EXTERN_GLOBAL &&
           swashm_globalget(g.as.global).as.i32==10);

    // Abandoned while suspended: the instance fails
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugstep(x, SWASHM_STEP_INTO, 0);
    res = swashm_instantiate(x, m, &imp, 1);
    m16stopcheck(x, res);
    inst = res.instance;
    swashm_abandon(x);
    EXPECT(inst && swashm_instancestate(inst)==SWASHM_FAILED);
}

static swashm_Store       *m16gs;       // the GC store
static swashm_Module      *m16gm;       // m16gcwasm
static swashm_Type         m16st;       // (ref $s) in m16gs
static swashm_Type         m16bt;       // (ref $b)
static int                 m16root;     // a root of an i31
static int                 m16gcreads;
static unsigned long long  m16sw;       // the struct and array the hook
static unsigned long long  m16aw;       //   read at FAULT

// At FAULT in "fault": the operand stack's struct and array, read with
// the store locked; what allocates or registers is refused
static void m16gcfault(swashm_Exec *x)
{
    swashm_Arena  sc = {m16scratch, m16scratch + sizeof(m16scratch)};
    swashm_Store *s  = m16gs;
    swashm_Val    st[4];
    m16gcreads++;
    EXPECT(swashm_debugstack(x, 0, st, 4, sc) == 2);
    EXPECT(st[0].type==m16st && st[1].type==m16bt);
    m16sw = st[0].as.ref;
    m16aw = st[1].as.ref;
    EXPECT(swashm_gckind(s, m16sw) == SWASHM_GC_STRUCT);
    EXPECT(swashm_gckind(s, m16aw) == SWASHM_GC_ARRAY);
    swashm_GcInfo gi = swashm_gcinfo(s, m16sw);
    EXPECT(gi.kind==SWASHM_GC_STRUCT && gi.type==m16st && gi.len==2);
    swashm_Val v = swashm_gcget(s, m16sw, 0);
    EXPECT(v.type==SWASHM_I32 && v.as.i32==41);
    v = swashm_gcget(s, m16sw, 1);
    EXPECT(v.type==SWASHM_I64 && v.as.i64==7);
    EXPECT(!swashm_gcget(s, m16sw, 2).type);
    swashm_Field f = swashm_typefield(s, gi.type, 0);
    EXPECT(f.type==SWASHM_I32 && f.mut);
    gi = swashm_gcinfo(s, m16aw);
    EXPECT(gi.kind==SWASHM_GC_ARRAY && gi.type==m16bt && gi.len==3);
    v = swashm_gcget(s, m16aw, 2);
    EXPECT(v.type==SWASHM_I32 && !v.as.i32);
    swashm_ArrayView av = swashm_arrayview(s, m16aw);
    EXPECT(av.data && av.len==3 && av.size==1 && !av.mut);
    EXPECT(swashm_rootget(s, m16root) == swashm_i31(12));
    EXPECT(swashm_moduletypeof(0, gi.type) == -1);
    swashm_DebugFrame fr;
    EXPECT(swashm_debugframes(x, &fr, 1) >= 1);
    EXPECT(swashm_instancetype(fr.frame.instance, 0, 0) == m16st);
    EXPECT(swashm_instancetype(fr.frame.instance, 1, 0) == m16bt);

    EXPECT(!swashm_root(s, m16sw));
    swashm_Call call;
    memset(&call, 0, sizeof(call));
    call.exec = x;
    EXPECT(swashm_newarray(&call, m16bt, 2).status == SWASHM_BADCALL);
    EXPECT(!swashm_storetype(s, m16gm, 1, 0));
}

// GC: views and in-hook reads of a struct and an array, and a struct
// on a suspended frame's operand stack that collections move
static void m16gc(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    unsigned       dbg = SWASHM_LOAD_DEBUG | SWASHM_LOAD_NAMES;
    swashm_Module *gm  = M16LOAD(m16gcwasm, dbg, 0);
    swashm_Module *tm  = M16LOAD(m16typeswasm, 0, 0);
    if (!gm || !tm) {
        return;
    }
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.gcyoung = 4096;
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Size need = swashm_storebytes() + 2*swashm_execbytes(&xc, &c) +
                       swashm_instancebytes(gm, &c) +
                       swashm_instancebytes(tm, &c) +
                       swashm_exnbytes(4096, 2, 64) +
                       swashm_gcbytes(1<<16, 4096, 1024) + (1<<16);
    swashm_Arena  r  = region(need);
    swashm_Store *s  = swashm_newstore(&r, &c);
    swashm_Exec  *x  = s ? swashm_newexec(s, &xc) : 0;
    swashm_Exec  *x2 = s ? swashm_newexec(s, &xc) : 0;
    EXPECT(x && x2);
    if (!x2) {
        return;
    }
    swashm_Result res = swashm_instantiate(x, gm, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *gi = res.instance;
    res = swashm_instantiate(x, tm, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *ti = res.instance;
    if (!gi || !ti) {
        return;
    }
    m16gs   = s;
    m16gm   = gm;
    m16st   = swashm_storetype(s, gm, 0, 0);
    m16bt   = swashm_storetype(s, gm, 1, 0);
    m16root = swashm_root(s, swashm_i31(12));
    EXPECT(m16st && m16bt && m16root);
    swashm_debughook(x, m16hook, 0);

    // In the hook at FAULT
    m16reset(SWASHM_DEBUG_CONTINUE, SWASHM_DEBUG_CONTINUE);
    m16.gc     = m16gcfault;
    m16gcreads = 0;
    swashm_Val arg = i32v(41);
    swashm_Val out;
    res = swashm_call(x, exportfunc(gi, "fault"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
    EXPECT(m16gcreads==1 && m16.events[0]==SWASHM_EV_FAULT);
    m16.gc = 0;
    swashm_ArrayView av = swashm_arrayview(s, m16aw);   // unlocked
    EXPECT(av.data && av.len==3 && av.mut);
    EXPECT(swashm_gcget(s, m16sw, 0).as.i32 == 41);
    EXPECT(swashm_storetype(s, gm, 1, 0) == m16bt);

    // Suspended with a struct on the stack while another exec collects
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(gi, 0x49, SWASHM_MARK_BREAK);
    arg = i32v(1234);
    res = swashm_call(x, exportfunc(gi, "hold"), &arg, 1, &out, 1);
    m16stopcheck(x, res);
    swashm_debugmark(gi, 0x49, 0);
    M16Views v;
    m16views(x, &v);
    EXPECT(v.nstack==1 && v.stack[0].type==m16st);
    unsigned long long w0 = v.stack[0].as.ref;
    EXPECT(swashm_gcget(s, w0, 0).as.i32 == 1234);
    swashm_Val n = i32v(2000);              // 2 MB: many collections
    EXPECT(swashm_call(x2, exportfunc(gi, "churn"), &n, 1, 0, 0).status ==
           SWASHM_OK);
    #if SWASHM_API_PLAIN
    swashm_TestGc tg = swashm_testgcminor(s);
    EXPECT(tg.verified && tg.minors>10);
    tg = swashm_testgc(s);
    EXPECT(tg.verified);
    #endif
    m16views(x, &v);
    EXPECT(v.nstack==1 && v.stack[0].type==m16st);
    unsigned long long w1 = v.stack[0].as.ref;
    EXPECT(w1 != w0);                       // promoted: moved
    EXPECT(swashm_gckind(s, w1) == SWASHM_GC_STRUCT);
    EXPECT(swashm_gcget(s, w1, 0).as.i32 == 1234);
    EXPECT(swashm_gcget(s, w1, 1).as.i64 == 9);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==1234);

    // The readers on every storage type
    swashm_Tag *tag = swashm_export(ti, S("e")).as.tag;
    swashm_Func *ff = exportfunc(ti, "f");
    unsigned long long xr = swashm_externref(1ull<<40);
    swashm_Val outs[2];
    arg = typed(SWASHM_EXTERNREF);
    arg.as.ref = xr;
    res = swashm_call(x, exportfunc(ti, "mk"), &arg, 1, outs, 2);
    EXPECT(res.status == SWASHM_OK);
    if (res.status != SWASHM_OK) {
        return;
    }
    swashm_Type all  = swashm_storetype(s, tm, 0, 0);
    swashm_Type alln = swashm_storetype(s, tm, 0, 1);
    unsigned long long w = outs[0].as.ref;
    swashm_GcInfo info = swashm_gcinfo(s, w);
    EXPECT(info.kind==SWASHM_GC_STRUCT && info.type==all && info.len==14);
    EXPECT(outs[0].type == all);
    static swashm_Type const fields[14] = {
        SWASHM_I8, SWASHM_I16, SWASHM_I32, SWASHM_I64, SWASHM_F32,
        SWASHM_F64, SWASHM_V128, SWASHM_ANYREF, SWASHM_STRUCTREF,
        SWASHM_FUNCREF, SWASHM_EXTERNREF, SWASHM_I31REF, 0, SWASHM_EXNREF,
    };
    for (int i = 0; i < 14; i++) {
        swashm_Field tf = swashm_typefield(s, info.type, i);
        swashm_Field mf = swashm_modulefield(tm, 0, i);
        swashm_Type  want = i==12 ? alln : fields[i];
        EXPECT(tf.type==want && tf.mut==(i==1 || i==13));
        EXPECT(mf.mut == tf.mut);
        EXPECT(mf.type == (i==12 ? (swashm_Type)(SWASHM_CONCRETE|1)
                                 : fields[i]));
        swashm_Val gv = swashm_gcget(s, w, i);
        swashm_Type vt = want==SWASHM_I8 || want==SWASHM_I16 ? SWASHM_I32
                                                             : want;
        EXPECT(gv.type == vt);
    }
    EXPECT(!swashm_typefield(s, info.type, 14).type);
    EXPECT(!swashm_typefield(s, info.type, -1).type);
    EXPECT(!swashm_modulefield(tm, 0, 14).type);
    EXPECT(!swashm_modulefield(tm, 17, 0).type);
    EXPECT(!swashm_modulefield(tm, -1, 0).type);
    EXPECT(!swashm_modulefield(tm, 15, 0).type);        // a func type
    EXPECT(!swashm_modulefield(0, 0, 0).type);
    EXPECT(!swashm_typefield(s, SWASHM_I32, 0).type);
    EXPECT(!swashm_typefield(0, info.type, 0).type);
    EXPECT(!swashm_gcget(s, w, 14).type && !swashm_gcget(s, w, -1).type);
    EXPECT(swashm_gcget(s, w, 0).as.i32 == 0xff);       // zero-extended
    EXPECT(swashm_gcget(s, w, 1).as.i32 == 0xfffe);
    EXPECT(swashm_gcget(s, w, 2).as.i32 == -3);
    EXPECT(swashm_gcget(s, w, 3).as.i64 == -4);
    EXPECT(swashm_gcget(s, w, 4).as.f32 == 0x3fc00000);
    EXPECT(swashm_gcget(s, w, 5).as.f64 == 0xc004000000000000);
    swashm_Val gv = swashm_gcget(s, w, 6);
    for (int i = 0; i < 16; i++) {
        EXPECT(gv.as.v128.bytes[i] == i+1);
    }
    unsigned long long box = swashm_gcget(s, w, 7).as.ref;
    EXPECT(swashm_gckind(s, box) == SWASHM_GC_HOST);
    info = swashm_gcinfo(s, box);
    EXPECT(info.kind==SWASHM_GC_HOST && !info.type && !info.len);
    EXPECT(!swashm_gcget(s, box, 0).type);
    unsigned long long inner = swashm_gcget(s, w, 8).as.ref;
    info = swashm_gcinfo(s, inner);
    EXPECT(info.kind==SWASHM_GC_STRUCT && info.type==all && info.len==14);
    EXPECT(swashm_gcget(s, inner, 2).as.i32 == 0);
    EXPECT(!swashm_gcget(s, inner, 8).as.ref);
    EXPECT(swashm_gcget(s, w, 9).as.func == ff);
    EXPECT(swashm_gcget(s, w, 10).as.ref == xr);
    EXPECT(swashm_gcget(s, w, 11).as.ref == swashm_i31(-5));
    info = swashm_gcinfo(s, swashm_i31(-5));
    EXPECT(info.kind==SWASHM_GC_I31 && !info.type && !info.len);
    EXPECT(!swashm_gcget(s, swashm_i31(-5), 0).type);
    EXPECT(!swashm_gcget(s, w, 12).as.ref);
    info = swashm_gcinfo(s, 0);
    EXPECT(info.kind==SWASHM_GC_NULL && !info.type && !info.len);
    EXPECT(!swashm_gcget(s, 0, 0).type);
    info = swashm_gcinfo(s, 8);
    EXPECT(info.kind==-1 && !info.type && !info.len);
    EXPECT(swashm_gcinfo(0, w).kind == -1 && !swashm_gcget(0, w, 0).type);
    unsigned long long exn = swashm_gcget(s, w, 13).as.ref;
    swashm_Val ea[2];
    EXPECT(swashm_exntag(s, exn) == tag);
    EXPECT(swashm_exnargs(s, exn, ea, 2)==1 && ea[0].as.i32==77);

    // Arrays of each, the elements of $arrs
    unsigned long long arrs = outs[1].as.ref;
    info = swashm_gcinfo(s, arrs);
    EXPECT(info.kind==SWASHM_GC_STRUCT && info.len==11);
    EXPECT(info.type == swashm_storetype(s, tm, 13, 0));
    static swashm_Type const elems[11] = {
        SWASHM_I8, SWASHM_I16, SWASHM_I32, SWASHM_I64, SWASHM_F32,
        SWASHM_F64, SWASHM_V128, SWASHM_ANYREF, SWASHM_FUNCREF,
        SWASHM_EXTERNREF, 0,
    };
    unsigned long long aw[11];
    for (int k = 0; k < 11; k++) {
        swashm_Val   ev   = swashm_gcget(s, arrs, k);
        swashm_Type  at   = swashm_storetype(s, tm, 1 + k, 0);
        swashm_Type  want = k==10 ? alln : elems[k];
        aw[k] = ev.as.ref;
        EXPECT(ev.type == at);
        info = swashm_gcinfo(s, aw[k]);
        EXPECT(info.kind==SWASHM_GC_ARRAY && info.type==at);
        EXPECT(info.len == (k==10 ? 1 : 2));
        swashm_Field tf = swashm_typefield(s, at, 0);
        EXPECT(tf.type==want && tf.mut==(k==0 || k==10));
        EXPECT(!swashm_typefield(s, at, 1).type);
        swashm_Field mf = swashm_modulefield(tm, 1 + k, 0);
        EXPECT(mf.mut == tf.mut);
        EXPECT(mf.type == (k==10 ? (swashm_Type)(SWASHM_CONCRETE|1) : want));
        EXPECT(!swashm_modulefield(tm, 1 + k, 1).type);
        swashm_Type vt = want==SWASHM_I8 || want==SWASHM_I16 ? SWASHM_I32
                                                             : want;
        EXPECT(swashm_gcget(s, aw[k], 0).type == vt);
        EXPECT(!swashm_gcget(s, aw[k], info.len).type);
        EXPECT(!swashm_gcget(s, aw[k], -1).type);
    }
    EXPECT(swashm_gcget(s, aw[0], 0).as.i32 == 0x80);
    EXPECT(swashm_gcget(s, aw[0], 1).as.i32 == 7);
    EXPECT(swashm_gcget(s, aw[1], 0).as.i32 == 0x8001);
    EXPECT(swashm_gcget(s, aw[1], 1).as.i32 == 2);
    EXPECT(swashm_gcget(s, aw[2], 0).as.i32 == -1);
    EXPECT(swashm_gcget(s, aw[2], 1).as.i32 == 5);
    EXPECT(swashm_gcget(s, aw[3], 0).as.i64 == -6);
    EXPECT(swashm_gcget(s, aw[3], 1).as.i64 == 1ll<<40);
    EXPECT(swashm_gcget(s, aw[4], 0).as.f32 == 0x3fc00000);
    EXPECT(swashm_gcget(s, aw[4], 1).as.f32 == 0x80000000);
    EXPECT(swashm_gcget(s, aw[5], 0).as.f64 == 0x400a000000000000);
    EXPECT(swashm_gcget(s, aw[5], 1).as.f64 == 0xbff0000000000000);
    for (int e = 0; e < 2; e++) {
        gv = swashm_gcget(s, aw[6], e);
        for (int i = 0; i < 16; i++) {
            int lane = (i/4 + 1) * (e ? -1 : 1);
            int want = (int)(((unsigned)lane >> (8*(i%4))) & 0xff);
            EXPECT(gv.as.v128.bytes[i] == want);
        }
    }
    EXPECT(swashm_gcget(s, aw[7], 0).as.ref == swashm_i31(3));
    EXPECT(!swashm_gcget(s, aw[7], 1).as.ref);
    EXPECT(swashm_gcget(s, aw[8], 0).as.func == ff);
    EXPECT(!swashm_gcget(s, aw[8], 1).as.func);
    EXPECT(swashm_gcget(s, aw[9], 0).as.ref == xr);
    EXPECT(!swashm_gcget(s, aw[9], 1).as.ref);
    EXPECT(!swashm_gcget(s, aw[10], 0).as.ref);
    EXPECT(swashm_gcget(s, aw[10], 0).type == alln);
    av = swashm_arrayview(s, aw[1]);
    EXPECT(av.data && av.len==2 && av.size==2 && !av.mut);

    // moduletypeof inverts storetype; equivalent types share the first
    int ntypes = 0;
    while (swashm_moduletype(tm, ntypes).kind) {
        ntypes++;
    }
    EXPECT(ntypes == 17);
    for (int i = 0; i < ntypes; i++) {
        swashm_Type t  = swashm_storetype(s, tm, i, 0);
        swashm_Type tn = swashm_storetype(s, tm, i, 1);
        int         want = i==12 ? 3 : i;
        EXPECT(t && tn);
        EXPECT(swashm_moduletypeof(ti, t) == want);
        EXPECT(swashm_moduletypeof(ti, tn) == want);
        EXPECT(swashm_instancetype(ti, i, 0) == t);
        EXPECT(swashm_instancetype(ti, i, 1) == tn);
    }
    EXPECT(!swashm_instancetype(ti, ntypes, 0));
    EXPECT(!swashm_instancetype(ti, -1, 0));
    EXPECT(!swashm_instancetype(0, 0, 0));
    EXPECT(swashm_moduletypeof(ti, SWASHM_I32) == -1);
    EXPECT(swashm_moduletypeof(ti, SWASHM_ANYREF) == -1);
    EXPECT(swashm_moduletypeof(ti, m16st) == -1);       // gm's $s
    EXPECT(swashm_moduletypeof(gi, m16st) == 0);
    EXPECT(swashm_moduletypeof(gi, swashm_storetype(s, tm, 1, 0)) == 1);
    EXPECT(swashm_moduletypeof(0, m16st) == -1);
    swashm_unroot(s, m16root);
}

// 3.0 without GC: an exnref on a suspended frame's stack while another
// exec throws and the heap collects
static void m16exn(void)
{
    unsigned       dbg = SWASHM_LOAD_DEBUG;
    swashm_Module *m   = M16LOAD(m16exnwasm, dbg, SWASHM_F_V3&~SWASHM_F_GC);
    if (!m) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Arena  r  = region(1<<20);
    swashm_Store *s  = swashm_newstore(&r, 0);
    swashm_Exec  *x  = swashm_newexec(s, &xc);
    swashm_Exec  *x2 = swashm_newexec(s, &xc);
    EXPECT(s && x && x2);
    if (!x2) {
        return;
    }
    swashm_Result res = swashm_instantiate(x, m, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    swashm_Tag *tag = swashm_export(inst, S("e")).as.tag;
    swashm_debughook(x, m16hook, 0);
    m16reset(SWASHM_DEBUG_SUSPEND, SWASHM_DEBUG_CONTINUE);
    swashm_debugmark(inst, 0x53, SWASHM_MARK_BREAK);
    swashm_Val arg = i32v(55);
    swashm_Val out;
    res = swashm_call(x, exportfunc(inst, "ex"), &arg, 1, &out, 1);
    m16stopcheck(x, res);
    EXPECT(m16.n==2 && m16.events[0]==SWASHM_EV_THROW);
    M16Views v;
    m16views(x, &v);
    EXPECT(v.nstack==2 && v.stack[0].as.i32==55);
    EXPECT(v.stack[1].type == SWASHM_EXNREF);
    swashm_Val ea[2];
    EXPECT(swashm_exntag(s, v.stack[1].as.ref) == tag);
    EXPECT(swashm_exnargs(s, v.stack[1].as.ref, ea, 2)==1 &&
           ea[0].as.i32==55);
    swashm_Val n = i32v(5000);
    EXPECT(swashm_call(x2, exportfunc(inst, "churn"), &n, 1, 0, 0).status ==
           SWASHM_OK);
    #if SWASHM_API_PLAIN
    swashm_TestExn te = swashm_testcollect(s);
    EXPECT(te.collections>=1 && te.live>=1);
    #endif
    m16views(x, &v);
    EXPECT(v.nstack==2 && v.stack[1].type==SWASHM_EXNREF);
    EXPECT(swashm_exntag(s, v.stack[1].as.ref) == tag);
    EXPECT(swashm_exnargs(s, v.stack[1].as.ref, ea, 2)==1 &&
           ea[0].as.i32==55);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && out.as.i32==55);
    swashm_debugmark(inst, 0x53, 0);
}

// A word a stale GC word reads as a function, the guest's bytes, comes
// out of swashm_gcget and swashm_call's results as null (M16's review).
// The module, with $S's record first:
//   (type $F (func (result i32)))
//   (type $S (struct (field (ref null $F))))
//   (type $A (array (mut i32)))
//   (func (export "mk") (param i32 i32 i32) (result (ref $A))
//     (array.new_fixed $A 4 (i32.const 16) (local.get 0) (local.get 1)
//                          (local.get 2)))
//   (func (export "use") (param (ref $S)) (result (ref null $F))
//     (struct.get $S 0 (local.get 0)))
static unsigned char m16forgewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x1c, 0x05, 0x60,
    0x00, 0x01, 0x7f, 0x5f, 0x01, 0x63, 0x00, 0x00, 0x5e, 0x7f, 0x01, 0x60,
    0x03, 0x7f, 0x7f, 0x7f, 0x01, 0x64, 0x02, 0x60, 0x01, 0x64, 0x01, 0x01,
    0x63, 0x00, 0x03, 0x03, 0x02, 0x03, 0x04, 0x07, 0x0c, 0x02, 0x02, 0x6d,
    0x6b, 0x00, 0x00, 0x03, 0x75, 0x73, 0x65, 0x00, 0x01, 0x0a, 0x19, 0x02,
    0x0e, 0x00, 0x41, 0x10, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0xfb, 0x08,
    0x02, 0x04, 0x0b, 0x08, 0x00, 0x20, 0x00, 0xfb, 0x02, 0x01, 0x00, 0x0b,
    0x00, 0x11, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x04, 0x0a, 0x03, 0x00, 0x01,
    0x46, 0x01, 0x01, 0x53, 0x02, 0x01, 0x41,
};

static void m16forge(void)
{
    swashm_Module *m = M16LOAD(m16forgewasm, 0, 0);
    if (!m) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Arena  r = region(1<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    EXPECT(s && x);
    if (!x) {
        return;
    }
    swashm_Result    res  = swashm_instantiate(x, m, 0, 0);
    swashm_Instance *inst = res.instance;
    EXPECT(res.status == SWASHM_OK);
    if (!inst) {
        return;
    }
    swashm_Val a[3] = {i32v(0x41414140), i32v(0x41414140), i32v(0x41414140)};
    swashm_Val out;
    res = swashm_call(x, exportfunc(inst, "mk"), a, 3, &out, 1);
    EXPECT(res.status == SWASHM_OK);
    unsigned long long wf = out.as.ref - 8;     // its first element's
    EXPECT(swashm_gckind(s, wf) == SWASHM_GC_STRUCT);
    swashm_Val v = swashm_gcget(s, wf, 0);
    EXPECT(v.type!=0 && v.as.func==0);
    EXPECT(swashm_funcinfo(v.as.func).funcidx == -1);

    swashm_Val arg;
    memset(&arg, 0, sizeof(arg));
    arg.type   = swashm_storetype(s, m, 1, 0);
    arg.as.ref = wf;
    res = swashm_call(x, exportfunc(inst, "use"), &arg, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.func==0);
}

// A function word is a function the store made, whatever lies at the
// address (funcword, the M16 review's fix). Through a stale GC word,
// a struct read over its own array's elements, the guest names a copy
// of a real host function's object in its linear memory, its fn
// swapped: call_ref traps without calling it, ref.test and table.set
// trap, and every path to the host gives null: swashm_call's and
// swashm_callraw's results, a resumed callraw's, and a host function's
// argument slot. The real function through the same struct is called.
// The module, $S's record first:
//   (type $F (func (result i32)))
//   (type $S (struct (field (mut (ref null $F)))))
//   (type $A (array (mut i32)))
//   (import "t" "f" (func $f (type $F)))
//   (import "t" "h" (func $h (param funcref)))
//   (import "t" "y" (func $y))
//   (memory (export "mem") 1)
//   (table $t (export "t") 1 funcref)
//   (func (export "mk") (param i32 i32 i32) (result (ref $A))
//     (array.new_fixed $A 4 (i32.const 16) (local.get 0) (local.get 1)
//                          (local.get 2)))
//   (func (export "get") (param (ref $S)) (result (ref null $F))
//     (struct.get $S 0 (local.get 0)))
//   (func (export "go") (param (ref $S)) (result i32)
//     (call_ref $F (struct.get $S 0 (local.get 0))))
//   (func (export "cast") (param (ref $S)) (result i32)
//     (local $g funcref)
//     (local.set $g (struct.get $S 0 (local.get 0)))
//     (ref.test (ref $F) (local.get $g)))
//   (func (export "pass") (param (ref $S))
//     (call $h (struct.get $S 0 (local.get 0))))
//   (func (export "gety") (param (ref $S)) (result (ref null $F))
//     (call $y)
//     (struct.get $S 0 (local.get 0)))
//   (func (export "put") (param (ref $S))
//     (table.set $t (i32.const 0) (struct.get $S 0 (local.get 0))))
static unsigned char forgefuncwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x2e, 0x09, 0x60,
    0x00, 0x01, 0x7f, 0x5f, 0x01, 0x63, 0x00, 0x01, 0x5e, 0x7f, 0x01, 0x60,
    0x01, 0x70, 0x00, 0x60, 0x00, 0x00, 0x60, 0x03, 0x7f, 0x7f, 0x7f, 0x01,
    0x64, 0x02, 0x60, 0x01, 0x64, 0x01, 0x01, 0x63, 0x00, 0x60, 0x01, 0x64,
    0x01, 0x01, 0x7f, 0x60, 0x01, 0x64, 0x01, 0x00, 0x02, 0x13, 0x03, 0x01,
    0x74, 0x01, 0x66, 0x00, 0x00, 0x01, 0x74, 0x01, 0x68, 0x00, 0x03, 0x01,
    0x74, 0x01, 0x79, 0x00, 0x04, 0x03, 0x08, 0x07, 0x05, 0x06, 0x07, 0x07,
    0x08, 0x06, 0x08, 0x04, 0x04, 0x01, 0x70, 0x00, 0x01, 0x05, 0x03, 0x01,
    0x00, 0x01, 0x07, 0x36, 0x09, 0x03, 0x6d, 0x65, 0x6d, 0x02, 0x00, 0x01,
    0x74, 0x01, 0x00, 0x02, 0x6d, 0x6b, 0x00, 0x03, 0x03, 0x67, 0x65, 0x74,
    0x00, 0x04, 0x02, 0x67, 0x6f, 0x00, 0x05, 0x04, 0x63, 0x61, 0x73, 0x74,
    0x00, 0x06, 0x04, 0x70, 0x61, 0x73, 0x73, 0x00, 0x07, 0x04, 0x67, 0x65,
    0x74, 0x79, 0x00, 0x08, 0x03, 0x70, 0x75, 0x74, 0x00, 0x09, 0x0a, 0x59,
    0x07, 0x0e, 0x00, 0x41, 0x10, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0xfb,
    0x08, 0x02, 0x04, 0x0b, 0x08, 0x00, 0x20, 0x00, 0xfb, 0x02, 0x01, 0x00,
    0x0b, 0x0a, 0x00, 0x20, 0x00, 0xfb, 0x02, 0x01, 0x00, 0x14, 0x00, 0x0b,
    0x11, 0x01, 0x01, 0x70, 0x20, 0x00, 0xfb, 0x02, 0x01, 0x00, 0x21, 0x01,
    0x20, 0x01, 0xfb, 0x14, 0x00, 0x0b, 0x0a, 0x00, 0x20, 0x00, 0xfb, 0x02,
    0x01, 0x00, 0x10, 0x01, 0x0b, 0x0a, 0x00, 0x10, 0x02, 0x20, 0x00, 0xfb,
    0x02, 0x01, 0x00, 0x0b, 0x0c, 0x00, 0x41, 0x00, 0x20, 0x00, 0xfb, 0x02,
    0x01, 0x00, 0x26, 0x00, 0x0b,
};

static int                forgeevils;
static unsigned long long forgearg;

static int forgef(swashm_Call *call)
{
    call->slots[0] = 7;
    return SWASHM_OK;
}

static int forgeevil(swashm_Call *call)
{
    forgeevils++;
    call->slots[0] = 666;
    return SWASHM_OK;
}

static int forgeh(swashm_Call *call)
{
    forgearg = call->slots[0];
    return SWASHM_OK;
}

static int forgey(swashm_Call *call)
{
    return call->resumed ? SWASHM_OK : SWASHM_YIELDED;
}

// A (ref $S) over a fresh array whose elements 1 and 2 hold w.
static swashm_Val forgestruct(swashm_Store *s, swashm_Exec *x,
                              swashm_Instance *inst, swashm_Module *m,
                              unsigned long long w)
{
    unsigned   h[2];
    swashm_Val out;
    memcpy(h, &w, sizeof(h));               // the field's bytes, native
    swashm_Val a[3] = {i32v((int)h[0]), i32v((int)h[1]), i32v(0)};
    swashm_Result res = swashm_call(x, exportfunc(inst, "mk"), a, 3, &out, 1);
    EXPECT(res.status == SWASHM_OK);
    swashm_Val v;
    memset(&v, 0, sizeof(v));
    v.type   = swashm_storetype(s, m, 1, 0);
    v.as.ref = res.status==SWASHM_OK ? out.as.ref - 8 : 0;
    return v;
}

static void forgefunc(void)
{
    swashm_Module *m = M16LOAD(forgefuncwasm, 0, 0);
    if (!m) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_Arena  r = region(1<<20);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = swashm_newexec(s, &xc);
    EXPECT(s && x);
    if (!x) {
        return;
    }
    swashm_Type  fr  = SWASHM_FUNCREF;
    swashm_Type  i32 = SWASHM_I32;
    swashm_Func *f   = swashm_newfunc(s, swashm_newfunctype(s, 0, 0, &i32, 1),
                                      forgef, 0);
    swashm_Func *h   = swashm_newfunc(s, swashm_newfunctype(s, &fr, 1, 0, 0),
                                      forgeh, 0);
    swashm_Func *y   = swashm_newfunc(s, swashm_newfunctype(s, 0, 0, 0, 0),
                                      forgey, 0);
    EXPECT(f && h && y);
    if (!f || !h || !y) {
        return;
    }
    swashm_Extern imports[3] = {
        ext(SWASHM_EXTERN_FUNC, f),
        ext(SWASHM_EXTERN_FUNC, h),
        ext(SWASHM_EXTERN_FUNC, y),
    };
    swashm_Result    res  = swashm_instantiate(x, m, imports, 3);
    swashm_Instance *inst = res.instance;
    EXPECT(res.status == SWASHM_OK);
    if (!inst) {
        return;
    }

    // The real function, through the struct
    swashm_Val out;
    swashm_Val v = forgestruct(s, x, inst, m,
                               (unsigned long long)(uintptr_t)f);
    res = swashm_call(x, exportfunc(inst, "go"), &v, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.i32==7);
    res = swashm_call(x, exportfunc(inst, "get"), &v, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.func==f);

    // The forgery: f's bytes, all of them, with forgeevil for forgef
    unsigned char *mem = swashm_membytes(
        swashm_export(inst, S("mem")).as.memory).data;
    unsigned char *img = mem + 256;
    memcpy(img, (void *)f, 64);
    int swapped = 0;
    for (int i = 0; i+(int)sizeof(void *) <= 64; i += (int)sizeof(void *)) {
        int (*fn)(swashm_Call *);
        memcpy(&fn, img+i, sizeof(fn));
        if (fn == forgef) {
            fn = forgeevil;
            memcpy(img+i, &fn, sizeof(fn));
            swapped++;
        }
    }
    EXPECT(swapped == 1);
    v = forgestruct(s, x, inst, m, (unsigned long long)(uintptr_t)img);

    res = swashm_call(x, exportfunc(inst, "go"), &v, 1, &out, 1);
    EXPECT(res.status==SWASHM_TRAP && forgeevils==0);
    res = swashm_call(x, exportfunc(inst, "cast"), &v, 1, &out, 1);
    EXPECT(res.status == SWASHM_TRAP);
    res = swashm_call(x, exportfunc(inst, "put"), &v, 1, 0, 0);
    EXPECT(res.status == SWASHM_TRAP);
    EXPECT(swashm_tableget(swashm_export(inst, S("t")).as.table, 0).as.func
           == 0);

    res = swashm_call(x, exportfunc(inst, "get"), &v, 1, &out, 1);
    EXPECT(res.status==SWASHM_OK && out.as.func==0);
    EXPECT(swashm_gcget(s, v.as.ref, 0).as.func == 0);

    forgearg = 1;
    res = swashm_call(x, exportfunc(inst, "pass"), &v, 1, 0, 0);
    EXPECT(res.status==SWASHM_OK && forgearg==0);

    unsigned long long slots[1] = {v.as.ref};
    res = swashm_callraw(x, exportfunc(inst, "get"), slots, 1);
    EXPECT(res.status==SWASHM_OK && slots[0]==0);

    slots[0] = v.as.ref;
    res = swashm_callraw(x, exportfunc(inst, "gety"), slots, 1);
    EXPECT(res.status==SWASHM_YIELDED && res.resumable);
    res = swashm_resume(x);
    EXPECT(res.status==SWASHM_OK && slots[0]==0);
    EXPECT(forgeevils == 0);
}

// M16's load scratch bound (§5.5): the worst shapes its derivation
// found load in arenas of exactly the bounds, perm and scratch, valid
// bodies with OK and unterminated ones with MALFORMED, in GC,
// exnref-only (3.0 without GC) and 2.0 modules, loaded plainly and for
// debugging. Most of the shapes fail with OOM, in one mode or both, in
// the scratch bound before M16: 96 B per byte of the largest body plus
// 4 MiB in either mode.
//
// Each module: types 0, (param R i32); 1 to 62, k R's to k R's; 63, ()
// to 62 R's; 64 and 65, () to 1000 and 769 R's: R is anyref, exnref or
// i32, and a type under 64 is a one-byte block type. Function 0 is the
// shape, functions 1 to 3, of types 63 to 65, are unreachable.
enum {
    M16S_TRY,           // local.get 0 twice, try_table (type 2) n times,
                        //   end n times, drop twice
    M16S_BLOCK,         // the same with block
    M16S_BIG,           // 32,769 operands from calls, the frame's other
                        //   slots in non-null locals and a v128
    M16S_BIGTRY,        // BIG, then its top two in a TRY nest
    M16S_BIGBLOCK,      // BIG, then its top two in a BLOCK nest
    M16S_LOOPU,         // local.get 0, loop (type 1) n times, no end
    M16S_TRYU,          // local.get 0 twice, try_table (type 2) n times,
                        //   no end
    M16S_CREEP,         // n levels narrowing: a call's 62 results, loop
                        //   (type 62) down to loop (type 1), again; ended
                        //   as unreachable allows; 32,440 non-null
                        //   locals and a v128
    M16S_CREEPU,        // CREEP with no end
};

typedef struct {
    unsigned char *data;
    swashm_Size    len;
    swashm_Size    cap;
} M16Bytes;

static M16Bytes m16bytes(swashm_Size cap)
{
    M16Bytes b;
    b.data = (unsigned char *)malloc((size_t)cap);
    b.len  = 0;
    b.cap  = cap;
    if (!b.data) {
        fprintf(stderr, "api: m16loadbound: out of memory\n");
        exit(2);
    }
    return b;
}

// Append n copies of byte c.
static void m16put(M16Bytes *b, int c, swashm_Size n)
{
    if (n<0 || n>b->cap-b->len) {
        fprintf(stderr, "api: m16loadbound: module too large\n");
        exit(2);
    }
    memset(b->data+b->len, c, (size_t)n);
    b->len += n;
}

static void m16uleb(M16Bytes *b, swashm_Size v)
{
    do {
        m16put(b, (int)(v&0x7f) | (v>0x7f ? 0x80 : 0), 1);
        v >>= 7;
    } while (v);
}

static void m16cat(M16Bytes *b, M16Bytes *s)
{
    if (s->len > b->cap-b->len) {
        fprintf(stderr, "api: m16loadbound: module too large\n");
        exit(2);
    }
    memcpy(b->data+b->len, s->data, (size_t)s->len);
    b->len += s->len;
}

static void m16section(M16Bytes *m, int id, M16Bytes *s)
{
    m16put(m, id, 1);
    m16uleb(m, s->len);
    m16cat(m, s);
}

// A function type of np R's, then an i32 if i32, to nr R's.
static void m16functype(M16Bytes *b, int r, int np, int i32, int nr)
{
    m16put(b, 0x60, 1);
    m16uleb(b, np+i32);
    m16put(b, r, np);
    m16put(b, 0x7f, i32);
    m16uleb(b, nr);
    m16put(b, r, nr);
}

// n levels of op (0x02 block, 0x03 loop, 0x1f try_table) of type t.
static void m16nest(M16Bytes *b, int op, int t, long n)
{
    for (long i = 0; i < n; i++) {
        m16put(b, op, 1);
        m16put(b, t, 1);
        m16put(b, 0x00, op==0x1f);      // no catch clauses
    }
}

// Build shape's module, n its levels, into m; its function body's
// length in *body, and the bytes of its custom section, a pad that
// raises the work budget, in *custom.
static void m16shape(M16Bytes *m, int shape, int r, long n,
                     swashm_Size *body, swashm_Size *custom)
{
    enum { OPERANDS = 32*1000 + 769, CREEPLOCALS = 32440 };
    M16Bytes b = m16bytes(m->cap);
    M16Bytes s = m16bytes(m->cap);

    // Locals: as many traced non-null ones as the frame's slots allow,
    // after the parameters, a v128 and the operands
    long nlocals = 0;
    switch (shape) {
    case M16S_BIG:
    case M16S_BIGTRY:
    case M16S_BIGBLOCK:
        nlocals = 65535 - 2 - 2 - OPERANDS;
        break;
    case M16S_CREEP:
    case M16S_CREEPU:
        nlocals = CREEPLOCALS;
        break;
    }
    if (nlocals) {
        m16uleb(&b, 2);
        m16uleb(&b, nlocals);
        m16put(&b, 0x64, r!=0x7f);      // (ref any), (ref exn), or i32
        m16put(&b, r, 1);
        m16uleb(&b, 1);
        m16put(&b, 0x7b, 1);
    } else {
        m16uleb(&b, 0);
    }

    int  term = 1;
    long seg  = (n + 61)/62;
    switch (shape) {
    case M16S_TRY:
    case M16S_BLOCK:
        m16put(&b, 0x20, 1);            // local.get 0, twice
        m16put(&b, 0x00, 1);
        m16put(&b, 0x20, 1);
        m16put(&b, 0x00, 1);
        m16nest(&b, shape==M16S_TRY ? 0x1f : 0x02, 2, n);
        m16put(&b, 0x0b, n);
        m16put(&b, 0x1a, 2);
        break;
    case M16S_BIG:
    case M16S_BIGTRY:
    case M16S_BIGBLOCK:
        for (int i = 0; i < 33; i++) {  // call 2, 32 times, then call 3
            m16put(&b, 0x10, 1);
            m16put(&b, i<32 ? 0x02 : 0x03, 1);
        }
        if (shape != M16S_BIG) {
            m16nest(&b, shape==M16S_BIGTRY ? 0x1f : 0x02, 2, n);
            m16put(&b, 0x0b, n);
        }
        m16put(&b, 0x00, 1);
        break;
    case M16S_LOOPU:
        m16put(&b, 0x20, 1);
        m16put(&b, 0x00, 1);
        m16nest(&b, 0x03, 1, n);
        term = 0;
        break;
    case M16S_TRYU:
        m16put(&b, 0x20, 1);
        m16put(&b, 0x00, 1);
        m16put(&b, 0x20, 1);
        m16put(&b, 0x00, 1);
        m16nest(&b, 0x1f, 2, n);
        term = 0;
        break;
    case M16S_CREEP:
    case M16S_CREEPU:
        for (long i = 0, depth = 0; i < seg; i++) {
            m16put(&b, 0x10, 1);        // call 1: 62 R's
            m16put(&b, 0x01, 1);
            for (int k = 62; k>0 && depth<n; k--, depth++) {
                m16put(&b, 0x03, 1);
                m16put(&b, k, 1);
            }
        }
        if (shape == M16S_CREEPU) {
            term = 0;
            break;
        }
        m16put(&b, 0x0b, n - 62*(seg-1));
        for (long i = 0; i < seg-1; i++) {
            m16put(&b, 0x00, 1);        // the inner segment's results
            m16put(&b, 0x0b, 62);
        }
        m16put(&b, 0x00, 1);
        break;
    }
    m16put(&b, 0x0b, term);
    *body = b.len;

    m->len = 0;
    m16put(m, 0x00, 1);
    m16put(m, 0x61, 1);
    m16put(m, 0x73, 1);
    m16put(m, 0x6d, 1);
    m16put(m, 0x01, 1);
    m16put(m, 0x00, 3);

    s.len = 0;                          // types
    m16uleb(&s, 66);
    m16functype(&s, r, 1, 1, 0);
    for (int k = 1; k <= 62; k++) {
        m16functype(&s, r, k, 0, k);
    }
    m16functype(&s, r, 0, 0, 62);
    m16functype(&s, r, 0, 0, 1000);
    m16functype(&s, r, 0, 0, 769);
    m16section(m, 1, &s);

    s.len = 0;                          // functions
    m16uleb(&s, 4);
    m16uleb(&s, 0);
    m16uleb(&s, 63);
    m16uleb(&s, 64);
    m16uleb(&s, 65);
    m16section(m, 3, &s);

    s.len = 0;                          // code
    m16uleb(&s, 4);
    m16uleb(&s, b.len);
    m16cat(&s, &b);
    for (int i = 0; i < 3; i++) {
        m16uleb(&s, 3);
        m16put(&s, 0x00, 2);            // no locals, unreachable
        m16put(&s, 0x0b, 1);
    }
    m16section(m, 10, &s);

    // Narrowing costs work per value: pad the module to pay for it
    *custom = 0;
    if (shape==M16S_CREEP || shape==M16S_CREEPU) {
        s.len = 0;
        m16uleb(&s, 3);
        m16put(&s, 'p', 1);
        m16put(&s, 'a', 1);
        m16put(&s, 'd', 1);
        m16put(&s, 0x00, 3*b.len);
        swashm_Size at = m->len;
        m16section(m, 0, &s);
        *custom = m->len - at;
    }
    free(b.data);
    free(s.data);
}

// Load m's module with arenas of exactly the bounds, then free them.
static swashm_Load m16boundload(M16Bytes *m, swashm_Size body,
                                swashm_Size custom, unsigned features,
                                int debug)
{
    swashm_Size perbyte    = debug ? SWASHM_LOAD_PERM_PER_BYTE_DEBUG :
                                     SWASHM_LOAD_PERM_PER_BYTE;
    swashm_Size scratchper = debug ? SWASHM_LOAD_SCRATCH_PER_BYTE_DEBUG :
                                     SWASHM_LOAD_SCRATCH_PER_BYTE;
    swashm_Size permlen    = perbyte*(m->len - custom) +
                             SWASHM_LOAD_PERM_PER_CUSTOM_BYTE*custom +
                             SWASHM_LOAD_PERM_FIXED;
    swashm_Size scratchlen = scratchper*body + SWASHM_LOAD_SCRATCH_FIXED;
    char *pm = (char *)malloc((size_t)permlen);
    char *sm = (char *)malloc((size_t)scratchlen);
    if (!pm || !sm) {
        fprintf(stderr, "api: m16loadbound: out of memory\n");
        exit(2);
    }
    swashm_Arena      perm    = {pm, pm + permlen};
    swashm_Arena      scratch = {sm, sm + scratchlen};
    swashm_Str        wasm    = {m->data, m->len};
    swashm_LoadConfig conf;
    memset(&conf, 0, sizeof(conf));
    conf.features = features;
    conf.flags    = debug ? SWASHM_LOAD_DEBUG : 0;
    swashm_Load ld = swashm_load(&perm, scratch, wasm, &conf);
    free(pm);
    free(sm);
    ld.module = 0;                      // freed with perm
    return ld;
}

static void m16loadbound(void)
{
    // n = 2^16+1, or 2^17+1 for 2-byte levels: the doubling arrays have
    // just grown; CREEP's n and locals fill the frame. At the bound
    // before M16, 96 B a body byte + 4 MiB, 24 of these 44 loads failed
    // with OOM on 64-bit hosts (measured at M16; 1 plain, 2 debug):
    enum { GC, EXN, V2 };
    static struct {
        int  shape;
        int  kind;
        long n;
        int  oldoom;
    } cases[] = {
        {M16S_TRY,      GC,  65537,  2},
        {M16S_TRY,      EXN, 65537,  0},
        {M16S_BLOCK,    GC,  65537,  0},
        {M16S_BLOCK,    EXN, 65537,  0},
        {M16S_BLOCK,    V2,  65537,  0},
        {M16S_BIG,      GC,  0,      3},
        {M16S_BIG,      EXN, 0,      0},
        {M16S_BIG,      V2,  0,      0},
        {M16S_BIGTRY,   GC,  65537,  3},
        {M16S_BIGTRY,   EXN, 65537,  2},
        {M16S_BIGBLOCK, GC,  65537,  2},
        {M16S_BIGBLOCK, EXN, 65537,  2},
        {M16S_BIGBLOCK, V2,  65537,  0},
        {M16S_LOOPU,    GC,  131073, 3},
        {M16S_LOOPU,    EXN, 131073, 3},
        {M16S_LOOPU,    V2,  131073, 3},
        {M16S_TRYU,     GC,  65537,  3},
        {M16S_TRYU,     EXN, 65537,  3},
        {M16S_CREEP,    GC,  33020,  2},
        {M16S_CREEP,    EXN, 33020,  2},
        {M16S_CREEPU,   GC,  33020,  3},
        {M16S_CREEPU,   EXN, 33020,  3},
    };
    static int      rs[]       = {0x6e, 0x69, 0x7f};
    static unsigned features[] = {
        SWASHM_F_V3, SWASHM_F_V3&~SWASHM_F_GC, SWASHM_F_V2,
    };
    M16Bytes m = m16bytes(1<<20);
    for (int i = 0; i < (int)COUNT(cases); i++) {
        swashm_Size body, custom;
        int         kind  = cases[i].kind;
        int         shape = cases[i].shape;
        int         valid = shape!=M16S_LOOPU && shape!=M16S_TRYU &&
                            shape!=M16S_CREEPU;
        m16shape(&m, shape, rs[kind], cases[i].n, &body, &custom);
        for (int debug = 0; debug < 2; debug++) {
            swashm_Load ld   = m16boundload(&m, body, custom,
                                            features[kind], debug);
            int         want = valid ? SWASHM_OK : SWASHM_MALFORMED;
            EXPECT(ld.status == want);
            EXPECT(want!=SWASHM_MALFORMED ||
                   streq(ld.message, "END opcode expected"));
            if (ld.status != want) {
                fprintf(stderr, "api: m16loadbound: case %d, debug %d: "
                        "%d \"%.*s\"\n", i, debug, ld.status,
                        (int)ld.message.len, (char *)ld.message.data);
            }
        }
    }
    free(m.data);
}

// swashm_debugstack's scratch follows from the function's body alone: at
// a fault under operands that fill the frame, the least that will do is
// within swashm.h's promise, and the same however many functions the
// module has. The module, n imports more or fewer:
//   (import "" "" (func $k (result i32 ... x1000)))
//   (import "" "" (func $m (result i32 ... x535)))
//   (import "" "" (func)) x n
//   (func $f (export "f")
//     (drop (ref.func $f)) (call $k) x65 (call $m) (unreachable))
static struct {
    int         calls;
    swashm_Size promise;
    swashm_Size least;
} viewed;

static int viewhook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event != SWASHM_EV_FAULT) {
        return SWASHM_DEBUG_CONTINUE;
    }
    viewed.calls++;
    swashm_Arena mem = heapregion(2*viewed.promise);
    swashm_Size  lo  = 0;
    swashm_Size  hi  = mem.end - mem.beg;
    while (lo < hi) {
        swashm_Size  mid     = lo + (hi - lo)/2;
        swashm_Arena scratch = {mem.beg, mem.beg + mid};
        if (swashm_debugstack(e->exec, 0, 0, 0, scratch) == 65535) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    viewed.least = lo;
    free(mem.beg);
    return SWASHM_DEBUG_CONTINUE;
}

static void test_debugscratch(void)
{
    static int const counts[] = {0, 400000};
    swashm_Size      least    = 0;
    for (int i = 0; i < (int)COUNT(counts); i++) {
        int      n = 2 + counts[i];
        M16Bytes m = m16bytes(4*n + (1<<12));
        M16Bytes s = m16bytes(4*n + (1<<12));
        m16put(&m, 0x00, 1);
        m16put(&m, 0x61, 1);
        m16put(&m, 0x73, 1);
        m16put(&m, 0x6d, 1);
        m16put(&m, 0x01, 1);
        m16put(&m, 0x00, 3);

        m16uleb(&s, 3);                 // types
        m16functype(&s, 0x7f, 0, 0, 1000);
        m16functype(&s, 0x7f, 0, 0, 535);
        m16functype(&s, 0x7f, 0, 0, 0);
        m16section(&m, 1, &s);
        s.len = 0;                      // imports
        m16uleb(&s, n);
        for (int k = 0; k < n; k++) {
            m16put(&s, 0x00, 3);
            m16put(&s, k<2 ? k : 2, 1);
        }
        m16section(&m, 2, &s);
        s.len = 0;                      // functions
        m16uleb(&s, 1);
        m16uleb(&s, 2);
        m16section(&m, 3, &s);
        s.len = 0;                      // exports
        m16uleb(&s, 1);
        m16uleb(&s, 1);
        m16put(&s, 'f', 1);
        m16put(&s, 0x00, 1);
        m16uleb(&s, n);
        m16section(&m, 7, &s);
        enum { BODY = 1 + 5 + 66*2 + 2 };
        s.len = 0;                      // code
        m16uleb(&s, 1);
        m16uleb(&s, BODY);
        m16put(&s, 0x00, 1);
        m16put(&s, 0xd2, 1);            // the index in 3 bytes, for any n
        m16put(&s, 0x80 | (n & 0x7f), 1);
        m16put(&s, 0x80 | (n>>7 & 0x7f), 1);
        m16put(&s, n>>14, 1);
        m16put(&s, 0x1a, 1);
        for (int k = 0; k < 66; k++) {
            m16put(&s, 0x10, 1);
            m16put(&s, k<65 ? 0 : 1, 1);
        }
        m16put(&s, 0x00, 1);
        m16put(&s, 0x0b, 1);
        m16section(&m, 10, &s);

        swashm_LoadConfig conf;
        memset(&conf, 0, sizeof(conf));
        conf.flags = SWASHM_LOAD_DEBUG | SWASHM_LOAD_BORROW;
        swashm_Arena   code    = heapregion(32<<20);
        swashm_Arena   p       = code;
        swashm_Arena   scratch = {0, 0};
        swashm_Str     wasm    = {m.data, m.len};
        swashm_Module *mod     = swashm_load(&p, scratch, wasm, &conf).module;
        swashm_Extern *imp     = (swashm_Extern *)malloc((size_t)n*
                                                         sizeof(*imp));
        EXPECT(mod && imp);
        if (!mod || !imp) {
            return;
        }
        swashm_Arena  mem = heapregion(swashm_storebytes() +
                                       swashm_execbytes(0, 0) +
                                       swashm_instancebytes(mod, 0) +
                                       (1<<16));
        swashm_Arena  r   = mem;
        swashm_Store *st  = swashm_newstore(&r, 0);
        swashm_Exec  *x   = swashm_newexec(st, 0);
        for (int k = 0; k < n; k++) {
            imp[k] = k<3 ? ext(SWASHM_EXTERN_FUNC, swashm_newfunc(st,
                               swashm_importtype(st, mod, k), nop, 0))
                         : imp[2];
        }
        swashm_Result res = swashm_instantiate(x, mod, imp, n);
        EXPECT(res.status == SWASHM_OK);
        if (!res.instance) {
            return;
        }
        viewed.calls   = 0;
        viewed.least   = 0;
        viewed.promise = (SWASHM_LOAD_PERM_PER_BYTE_DEBUG +
                          SWASHM_LOAD_SCRATCH_PER_BYTE)*BODY +
                         SWASHM_LOAD_SCRATCH_FIXED;
        swashm_debughook(x, viewhook, 0);
        res = swashm_call(x, exportfunc(res.instance, "f"), 0, 0, 0, 0);
        EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
        EXPECT(viewed.calls == 1);
        int ok = viewed.least<=viewed.promise && (!i || viewed.least==least);
        EXPECT(ok);
        if (!ok) {
            fprintf(stderr, "api: debugscratch: %d functions: %ld bytes, "
                    "promised %ld\n", n+1, (long)viewed.least,
                    (long)viewed.promise);
        }
        least = viewed.least;
        free(imp);
        free(mem.beg);
        free(code.beg);
        free(m.data);
        free(s.data);
    }
}

// SWASHM_LOAD_DEBUG changes no verdict: a load's work budget (§5.5) pays
// for validation, not for what one way to translate does and the other
// doesn't. Only optimized translation keeps aliases of locals (local.get)
// on the operand stack, and these modules make it look for them deep
// down, so often that a charge per entry passed would break the budget:
//   0  12,000 constants over an alias of each of 400 locals, then a set
//      of each local
//   1  a block, 450 times, over an alias under a call's 1,000 results
//   2  a reference local passed to a call, 400 times, over another alias
//      of it under a call's 1,000 results: a GC module, where they go
//      home together (§11.8)
static void test_loadwork(void)
{
    enum { MANY = 1000, LOCALS = 400, CONSTS = 12000, CAP = 1<<17 };
    for (int shape = 0; shape < 3; shape++) {
        M16Bytes m = m16bytes(CAP);
        M16Bytes s = m16bytes(CAP);
        M16Bytes b = m16bytes(CAP);
        m16put(&m, 0x00, 1);
        m16put(&m, 0x61, 1);
        m16put(&m, 0x73, 1);
        m16put(&m, 0x6d, 1);
        m16put(&m, 0x01, 1);
        m16put(&m, 0x00, 3);

        m16uleb(&s, 5);                         // types
        m16functype(&s, 0x7f, 0, 0, MANY);
        m16functype(&s, 0x7f, MANY, 0, 0);
        m16functype(&s, 0x6e, 1, 0, 0);         // (param anyref)
        m16functype(&s, 0x7f, 0, 0, 0);
        m16put(&s, 0x5f, 1);                    // (struct)
        m16put(&s, 0x00, 1);
        m16section(&m, 1, &s);
        s.len = 0;
        m16uleb(&s, 3);                         // imports of types 0 to 2
        for (int k = 0; k < 3; k++) {
            m16put(&s, 0x00, 3);
            m16put(&s, k, 1);
        }
        m16section(&m, 2, &s);
        s.len = 0;
        m16uleb(&s, 1);                         // a function of type 3
        m16uleb(&s, 3);
        m16section(&m, 3, &s);

        m16uleb(&b, 1);                         // its locals
        m16uleb(&b, shape ? 1 : LOCALS);
        m16put(&b, shape==2 ? 0x6e : 0x7f, 1);
        if (!shape) {
            for (int k = 0; k < LOCALS; k++) {
                m16put(&b, 0x20, 1);            // local.get
                m16uleb(&b, k);
            }
            for (int k = 0; k < CONSTS; k++) {
                m16put(&b, 0x41, 1);            // i32.const
                m16put(&b, 0x00, 1);
            }
            for (int k = 0; k < LOCALS; k++) {
                m16put(&b, 0x41, 1);            // i32.const
                m16put(&b, 0x07, 1);
                m16put(&b, 0x21, 1);            // local.set
                m16uleb(&b, k);
            }
            m16put(&b, 0x1a, LOCALS + CONSTS);  // drop
        }
        for (int k = 0; k < (shape==1 ? 450 : shape==2 ? 400 : 0); k++) {
            m16put(&b, 0x20, 1);                // local.get
            m16put(&b, 0x00, 1);
            m16put(&b, 0x10, 1);                // call
            m16put(&b, 0x00, 1);
            if (shape == 1) {
                m16put(&b, 0x02, 1);            // block
                m16put(&b, 0x40, 1);
                m16put(&b, 0x0b, 1);            // end
            } else {
                m16put(&b, 0x20, 1);            // local.get
                m16put(&b, 0x00, 1);
                m16put(&b, 0x10, 1);            // call
                m16put(&b, 0x02, 1);
            }
            m16put(&b, 0x10, 1);                // call
            m16put(&b, 0x01, 1);
            m16put(&b, 0x1a, 1);                // drop
        }
        m16put(&b, 0x0b, 1);
        s.len = 0;
        m16uleb(&s, 1);                         // code
        m16uleb(&s, b.len);
        m16cat(&s, &b);
        m16section(&m, 10, &s);

        for (int debug = 0; debug < 2; debug++) {
            swashm_LoadConfig conf;
            memset(&conf, 0, sizeof(conf));
            conf.flags = debug ? SWASHM_LOAD_DEBUG : 0;
            swashm_Arena mem     = heapregion(64<<20);
            swashm_Arena p       = mem;
            swashm_Arena scratch = {0, 0};
            swashm_Str   wasm    = {m.data, m.len};
            swashm_Load  ld      = swashm_load(&p, scratch, wasm, &conf);
            EXPECT(ld.status == SWASHM_OK);
            if (ld.status) {
                fprintf(stderr, "api: loadwork: module %d, debug %d: "
                        "%d \"%.*s\"\n", shape, debug, ld.status,
                        (int)ld.message.len, (char *)ld.message.data);
            }
            free(mem.beg);
        }
        free(m.data);
        free(s.data);
        free(b.data);
    }
}

// A region split (§6.6) where a function returns GC references: the
// FUEL is a stop like any other, so other calls may collect there, which
// moves the objects, before a resume. n nops put the split before each
// of "pick"'s last instructions, and before its end, which costs a unit
// for the 4 slots it carries. The module:
//   (type $s (struct (field i32)))  (type $junk (array i32))
//   "pick" v: a dead $junk, n nops, then its results: $s of v, $s of
//   v + 1 (local.tee 1), and local 1 twice, pending when the end comes;
//   "churn" and "get" as in ownrec.wat above
static void test_fuelsplit(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    static unsigned char head[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x1d, 0x05,
        0x5f, 0x01, 0x7f, 0x00, 0x5e, 0x7f, 0x00,
        0x60, 0x01, 0x7f, 0x04, 0x63, 0x00, 0x63, 0x00, 0x63, 0x00, 0x63,
        0x00, 0x60, 0x00, 0x00, 0x60, 0x01, 0x63, 0x00, 0x01, 0x7f,
        0x03, 0x04, 0x03, 0x02, 0x03, 0x04,
        0x07, 0x16, 0x03, 0x04, 0x70, 0x69, 0x63, 0x6b, 0x00, 0x00, 0x05,
        0x63, 0x68, 0x75, 0x72, 0x6e, 0x00, 0x01, 0x03, 0x67, 0x65, 0x74,
        0x00, 0x02,
    };
    static unsigned char pick1[] = {
        0x01, 0x01, 0x63, 0x00, 0x41, 0xd5, 0xaa, 0x15, 0x41, 0xe4, 0x00,
        0xfb, 0x06, 0x01, 0x1a,
    };
    static unsigned char pick2[] = {
        0x20, 0x00, 0xfb, 0x00, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6a, 0xfb,
        0x00, 0x00, 0x22, 0x01, 0x20, 0x01, 0x20, 0x01, 0x0b,
    };
    static unsigned char tail[] = {
        0x1f, 0x01, 0x01, 0x7f, 0x03, 0x40, 0x41, 0xd5, 0xaa, 0x15, 0x41,
        0xe8, 0x07, 0xfb, 0x06, 0x01, 0x1a, 0x20, 0x00, 0x41, 0x01, 0x6a,
        0x22, 0x00, 0x41, 0xc0, 0x02, 0x49, 0x0d, 0x00, 0x0b, 0x0b,
        0x08, 0x00, 0x20, 0x00, 0xfb, 0x02, 0x00, 0x00, 0x0b,
    };
    enum { FIXED = 4 + 9 + 1 };         // pick's units but for the nops
    M16Bytes m   = m16bytes(1<<17);
    M16Bytes b   = m16bytes(1<<17);
    M16Bytes mem = m16bytes(8<<20);     // each store's region in turn
    for (int n = 65535 - FIXED; n <= 65535; n++) {
        swashm_Size size = COUNT(pick1) + n + COUNT(pick2);
        m.len = b.len = 0;
        m16put(&b, 3, 1);
        m16uleb(&b, size);
        memcpy(b.data+b.len, pick1, sizeof(pick1));
        b.len += COUNT(pick1);
        m16put(&b, 0x01, n);
        memcpy(b.data+b.len, pick2, sizeof(pick2));
        b.len += COUNT(pick2);
        memcpy(b.data+b.len, tail, sizeof(tail));
        b.len += COUNT(tail);
        memcpy(m.data, head, sizeof(head));
        m.len = COUNT(head);
        m16section(&m, 10, &b);

        swashm_Module *mod = load(m.data, m.len);
        swashm_Arena   r   = {(char *)mem.data, (char *)mem.data + mem.cap};
        swashm_Store  *s   = swashm_newstore(&r, 0);
        swashm_Exec   *x   = s ? swashm_newexec(s, 0) : 0;
        swashm_Exec   *x2  = s ? swashm_newexec(s, 0) : 0;
        EXPECT(mod && x && x2);
        if (!mod || !x || !x2) {
            break;
        }
        swashm_Result    res  = swashm_instantiate(x, mod, 0, 0);
        swashm_Instance *inst = res.instance;
        EXPECT(res.status == SWASHM_OK);

        // It stops at its entry, at the $junk, which costs more than
        // nothing as no $s does, and at the split if there is one
        swashm_Val v      = i32v(1000 + n);
        swashm_Val out[4] = {i32v(0), i32v(0), i32v(0), i32v(0)};
        int        stops  = 0;
        long long  spent  = 0;
        swashm_setfuel(x, 0);
        res = swashm_call(x, exportfunc(inst, "pick"), &v, 1, out, 4);
        for (; res.status==SWASHM_OUTOFFUEL && stops<9; stops++) {
            EXPECT(res.resumable && swashm_fuel(x)==0 && res.need<=65535);
            swashm_Result c = swashm_call(x2, exportfunc(inst, "churn"),
                                          0, 0, 0, 0);
            EXPECT(c.status == SWASHM_OK);
            spent += res.need;
            swashm_setfuel(x, res.need);
            res = swashm_resume(x);
        }
        EXPECT(res.status==SWASHM_OK && swashm_fuel(x)==0);
        EXPECT(stops == 2 + (n+FIXED > 65535));
        EXPECT(spent > n+FIXED);
        for (int i = 0; i < 4; i++) {
            swashm_Val f = i32v(0);
            res = m9call(x2, inst, "get", out+i, 1, &f);
            EXPECT(res.status==SWASHM_OK && f.as.i32==1000+n+!!i);
        }
    }
    free(m.data);
    free(b.data);
    free(mem.data);
}

// A loop at a region's limit (§6.6): a label bound with no room left for
// what comes next must split the chain first, or a branch back to it
// would cost nothing, and a function that ends right after such a split
// has a FUEL of 0. Both failed to load, "IR verification failed", the
// second in 0.5.0. units is what the function's start costs, up to the
// loop. "f" v with np > 0, whose br_if comes first and carries np values:
//   (block $out (result i32*np)
//     np+1 local.get 0, nops
//     (loop $l (param i32*np i32) (result i32*np)
//       (br_if $out) (local.set $n (i32.add (local.get $n) (i32.const 1)))
//       (i32.const 0) (br_if $l (i32.lt_u (local.get $n) (i32.const 5)))
//       (drop)))
//   np drops (local.get $n)
// and with np = 0: (local.get 0) nops (loop)
static void looplimit(M16Bytes *m, M16Bytes *b, M16Bytes *f, int np,
                      int units)
{
    static unsigned char loop[] = {
        0x0d, 0x01, 0x20, 0x01, 0x41, 0x01, 0x6a, 0x21, 0x01, 0x41, 0x00,
        0x20, 0x01, 0x41, 0x05, 0x49, 0x0d, 0x00, 0x1a, 0x0b, 0x0b,
    };
    static unsigned char head[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
    };
    static unsigned char tail[] = {
        0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x00,
    };
    m->len = b->len = f->len = 0;
    memcpy(m->data, head, sizeof(head));
    m->len = COUNT(head);
    m16uleb(b, 3);
    int np3[] = {1, np+1, 0};
    int nr3[] = {1, np,   np};
    for (int i = 0; i < 3; i++) {
        m16put(b, 0x60, 1);
        m16uleb(b, np3[i]);
        m16put(b, 0x7f, np3[i]);
        m16uleb(b, nr3[i]);
        m16put(b, 0x7f, nr3[i]);
    }
    m16section(m, 1, b);
    memcpy(m->data+m->len, tail, sizeof(tail));
    m->len += COUNT(tail);

    m16put(f, 0x01, 2);             // a local, $n
    m16put(f, 0x7f, 1);
    if (np) {
        m16put(f, 0x02, 2);         // (block (type 2))
    }
    for (int i = 0; i < np+1; i++) {
        m16put(f, 0x20, 1);
        m16put(f, 0x00, 1);
    }
    m16put(f, 0x01, units-(np+1));
    m16put(f, 0x03, 1);
    if (np) {
        m16put(f, 0x01, 1);         // (loop (type 1))
        memcpy(f->data+f->len, loop, sizeof(loop));
        f->len += COUNT(loop);
        m16put(f, 0x1a, np);
        m16put(f, 0x20, 1);
        m16put(f, 0x01, 1);
        m16put(f, 0x0b, 1);
    } else {
        m16put(f, 0x40, 1);
        m16put(f, 0x0b, 2);
    }
    b->len = 0;
    m16uleb(b, 1);
    m16uleb(b, f->len);
    m16cat(b, f);
    m16section(m, 10, b);
}

static void test_looplimit(void)
{
    enum { CHAIN = 65535 };
    static int nps[]  = {0, 8, 999};
    static int left[] = {           // what the limit leaves the loop
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 249, 250, 251, 252, 499, 500, 501,
        502, 503,
    };
    M16Bytes m    = m16bytes(1<<17);
    M16Bytes b    = m16bytes(1<<17);
    M16Bytes f    = m16bytes(1<<17);
    M16Bytes mem  = m16bytes(8<<20);            // each store's region
    M16Bytes room = m16bytes(32<<20);           //   and each load's, in turn
    swashm_Arena save = m16perm;
    for (int i = 0; i < 2*COUNT(nps)*COUNT(left); i++) {
        int       np    = nps[i/2/COUNT(left)];
        int       units = CHAIN - left[i/2%COUNT(left)];
        long long cost  = units + (np ? 5*(8 + np/4 + 1 + (np+1)/4 + 1) +
                                        np + 2 : 0);
        looplimit(&m, &b, &f, np, units);
        m16perm.beg = (char *)room.data;
        m16perm.end = (char *)room.data + room.cap;
        swashm_Module *mod = m16load(m.data, m.len,
                                     i&1 ? SWASHM_LOAD_DEBUG : 0, 0);
        swashm_Arena   r   = {(char *)mem.data, (char *)mem.data + mem.cap};
        swashm_Store  *s   = swashm_newstore(&r, 0);
        swashm_Exec   *x   = s ? swashm_newexec(s, 0) : 0;
        EXPECT(mod && x);
        if (!mod || !x) {
            fprintf(stderr, "api: looplimit: %d values after %d units\n", np,
                    units);
            continue;
        }
        swashm_Result res = swashm_instantiate(x, mod, 0, 0);
        EXPECT(res.status == SWASHM_OK);
        swashm_Func *fn  = exportfunc(res.instance, "f");
        swashm_Val   v   = i32v(0);
        swashm_Val   out = i32v(9);
        swashm_setfuel(x, 1000000);
        res = swashm_call(x, fn, &v, 1, &out, 1);
        EXPECT(res.status==SWASHM_OK && out.as.i32==(np ? 5 : 0));
        EXPECT(1000000 - swashm_fuel(x) == cost);

        long long spent = 0;        // the same, for just what it needs
        swashm_setfuel(x, 0);
        res = swashm_call(x, fn, &v, 1, &out, 1);
        while (res.status==SWASHM_OUTOFFUEL && spent<=cost) {
            EXPECT(res.need>0 && res.need<=CHAIN && !swashm_fuel(x));
            spent += res.need;
            swashm_setfuel(x, res.need);
            res = swashm_resume(x);
        }
        EXPECT(res.status==SWASHM_OK && spent==cost && !swashm_fuel(x));
    }
    m16perm = save;
    free(m.data);
    free(b.data);
    free(f.data);
    free(mem.data);
    free(room.data);
}

// A backtrace of a recursion through many places of one function, each
// frame's offset its own. sites.wat, for SITES sites, with pad truncations
// after each, which could trap, to make the offset map longer:
//   (func $f (export "f") (param i32)
//     (if (i32.eq (local.get 0) (i32.const 1))
//       (then (call $f (i32.sub (local.get 0) (i32.const 1)))))
//     (drop (i32.trunc_f32_s (f32.convert_i32_s (local.get 0))))
//     ... and so for 2 to SITES
//     (unreachable))
// so the innermost frame is f(0)'s, its caller's site is the first, ...
static void tracesites(int pad)
{
    enum { SITES = 60, SITE = 15, PAD = 5 };
    static unsigned char const head[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01,
        0x60, 0x01, 0x7f, 0x00, 0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01,
        0x01, 0x66, 0x00, 0x00, 0x0a,
    };
    static unsigned char const site[SITE] = {
        0x20, 0x00, 0x41, 0x00, 0x46, 0x04, 0x40,       // the constant at 3
        0x20, 0x00, 0x41, 0x01, 0x6b, 0x10, 0x00, 0x0b, // the call at 12
    };
    static unsigned char const trunc[PAD] = {
        0x20, 0x00, 0xb2, 0xa8, 0x1a,
    };
    int      step = SITE + pad*PAD;
    int      body = 1 + SITES*step + 2;
    M16Bytes b    = m16bytes(COUNT(head) + 7 + body);
    for (int i = 0; i < COUNT(head); i++) {
        b.data[b.len++] = head[i];
    }
    for (int i = 0; i < 2; i++) {               // the section's size, and,
        int size = i ? body : body+4;           //   after a count, the body's
        b.data[b.len++] = (unsigned char)(size&0x7f) | 0x80;
        b.data[b.len++] = (unsigned char)(size>>7 & 0x7f) | 0x80;
        b.data[b.len++] = (unsigned char)(size >> 14);
        if (!i) {
            b.data[b.len++] = 1;
        }
    }
    b.data[b.len++] = 0;
    int first = (int)b.len;
    for (int i = 0; i < SITES; i++) {
        memcpy(b.data+b.len, site, SITE);
        b.data[b.len+3] = (unsigned char)(i + 1);
        b.len += SITE;
        for (int k = 0; k < pad; k++, b.len += PAD) {
            memcpy(b.data+b.len, trunc, PAD);
        }
    }
    b.data[b.len++] = 0x00;
    b.data[b.len++] = 0x0b;
    EXPECT(b.len == b.cap);

    swashm_Module *m = load(b.data, b.len);
    if (!m) {
        free(b.data);
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    M16Bytes      mem = m16bytes(1<<18);
    swashm_Arena  r   = {(char *)mem.data, (char *)mem.data + mem.cap};
    swashm_Store *s   = swashm_newstore(&r, 0);
    swashm_Exec  *x   = s ? swashm_newexec(s, &xc) : 0;
    swashm_Result res = swashm_instantiate(x, m, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    if (res.instance) {
        swashm_Func *f = exportfunc(res.instance, "f");
        swashm_Val   v = i32v(SITES);
        res = swashm_call(x, f, &v, 1, 0, 0);
        EXPECT(res.status==SWASHM_TRAP && res.trap==SWASHM_TRAP_UNREACHABLE);
        swashm_Frame fr[SITES+1];
        EXPECT(swashm_backtrace(x, fr, SITES+1) == SITES+1);
        for (int i = 0; i <= SITES; i++) {
            int want = i ? first+(i-1)*step+12 : first+SITES*step;
            EXPECT(fr[i].func==f && fr[i].offset==want);
        }
    }
    free(mem.data);
    free(b.data);
}

static void test_tracesites(void)
{
    tracesites(0);
    tracesites(200);            // an offset map of 24 KiB (§6.14)
}

// An instance's last memory grows in place, whatever else the module
// defines, so it takes no more region than its size. grow.wat:
//   (memory (export "first") 1)  (memory (export "last") 17)
//   (table 10 funcref)  (global (mut i32) (i32.const 1))  (tag)
//   (elem (i32.const 0) func $grow)  (data (memory 1) (i32.const 5) "x")
//   (func $grow (export "grow") (param i32) (result i32)
//     (memory.grow 1 (local.get 0)))
static void test_growlast(void)
{
    static unsigned char wasm[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x09, 0x02,
        0x60, 0x00, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x03, 0x02, 0x01,
        0x01, 0x04, 0x04, 0x01, 0x70, 0x00, 0x0a, 0x05, 0x05, 0x02, 0x00,
        0x01, 0x00, 0x11, 0x0d, 0x03, 0x01, 0x00, 0x00, 0x06, 0x06, 0x01,
        0x7f, 0x01, 0x41, 0x01, 0x0b, 0x07, 0x17, 0x03, 0x05, 0x66, 0x69,
        0x72, 0x73, 0x74, 0x02, 0x00, 0x04, 0x6c, 0x61, 0x73, 0x74, 0x02,
        0x01, 0x04, 0x67, 0x72, 0x6f, 0x77, 0x00, 0x00, 0x09, 0x07, 0x01,
        0x00, 0x41, 0x00, 0x0b, 0x01, 0x00, 0x0a, 0x08, 0x01, 0x06, 0x00,
        0x20, 0x00, 0x40, 0x01, 0x0b, 0x0b, 0x08, 0x01, 0x02, 0x01, 0x41,
        0x05, 0x0b, 0x01, 0x78,
    };
    enum { PAGE = 1<<16, MORE = 40 };
    swashm_Module *m = LOAD(wasm);
    if (!m) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 16;
    swashm_Size   n    = swashm_storebytes() + swashm_execbytes(&xc, 0) +
                         swashm_instancebytes(m, 0) + MORE*PAGE;
    M16Bytes      mem  = m16bytes(n);
    swashm_Arena  r    = {(char *)mem.data, (char *)mem.data + n};
    swashm_Store *s    = swashm_newstore(&r, 0);
    swashm_Exec  *x    = s ? swashm_newexec(s, &xc) : 0;
    swashm_Result res;
    memset(&res, 0, sizeof(res));
    if (x) {
        res = swashm_instantiate(x, m, 0, 0);
    }
    EXPECT(x && res.status==SWASHM_OK);
    if (x && res.instance) {
        swashm_Func   *grow = exportfunc(res.instance, "grow");
        swashm_Memory *last = swashm_export(res.instance, S("last")).as.memory;
        unsigned char *base = swashm_membytes(last).data;
        for (int i = 0; i < MORE; i++) {
            swashm_Val v = i32v(1);
            res = swashm_call(x, grow, &v, 1, &v, 1);
            EXPECT(res.status==SWASHM_OK && v.as.i32==17+i);
        }
        swashm_Str now = swashm_membytes(last);
        EXPECT(now.data==base && now.len==(17 + MORE)*PAGE);
        EXPECT(now.data[5]=='x' && !now.data[now.len-1]);
    }
    free(mem.data);
}

// swashm_exnbytes against a deep stack where nearly every exception is
// dead: each frame waits for the exnref result of a call, in whose slot
// the callee left the word of an exception it dropped. stale.wat:
//   (tag $t (param i64 i64 i64 i64 i64 i64 i64 i64))
//   (global $d (mut i32) (i32.const 0))
//   (func $deep (result exnref)
//     (drop (call $make))        ;; a new one, to slot 0
//     (i32.const 0)              ;; there too, but in no slot unless
//     (if (global.get $d)        ;;   translated plainly
//       (then (global.set $d (i32.sub (global.get $d) (i32.const 1)))
//             (drop (call $deep))))
//     (drop)
//     (ref.null exn))
//   "deep" d: $deep under d more frames
// And a debug load runs on the same fuel, though it is a plain one.
static void test_exnbound(void)
{
    static unsigned char wasm[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x14, 0x03,
        0x60, 0x08, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x00,
        0x60, 0x00, 0x01, 0x69, 0x60, 0x01, 0x7f, 0x00, 0x03, 0x04, 0x03,
        0x01, 0x01, 0x02, 0x0d, 0x03, 0x01, 0x00, 0x00, 0x06, 0x06, 0x01,
        0x7f, 0x01, 0x41, 0x00, 0x0b, 0x07, 0x08, 0x01, 0x04, 0x64, 0x65,
        0x65, 0x70, 0x00, 0x02, 0x0a, 0x44, 0x03, 0x1e, 0x00, 0x02, 0x69,
        0x1f, 0x40, 0x01, 0x03, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00,
        0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x08,
        0x00, 0x0b, 0x00, 0x0b, 0x0b, 0x19, 0x00, 0x10, 0x00, 0x1a, 0x41,
        0x00, 0x23, 0x00, 0x04, 0x40, 0x23, 0x00, 0x41, 0x01, 0x6b, 0x24,
        0x00, 0x10, 0x01, 0x1a, 0x0b, 0x1a, 0xd0, 0x69, 0x0b, 0x09, 0x00,
        0x20, 0x00, 0x24, 0x00, 0x10, 0x01, 0x1a, 0x0b,
    };
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<20;
    xc.frames = 5000;
    for (int gc = 0; gc < 2; gc++) {
        unsigned  f       = gc ? SWASHM_F_V3 : SWASHM_F_V3 & ~SWASHM_F_GC;
        long long fuel[2] = {0, 1};
        for (int dbg = 0; dbg < 2; dbg++) {
            swashm_Module *m = m16load(wasm, COUNT(wasm),
                                       dbg ? SWASHM_LOAD_DEBUG : 0, f);
            if (!m) {
                return;
            }
            swashm_Size  n   = swashm_storebytes() +
                               swashm_execbytes(&xc, 0) +
                               swashm_instancebytes(m, 0) +
                               swashm_exnbytes(2*(32 + 16*8), 8, 4);
            M16Bytes     mem = m16bytes(n);
            swashm_Arena r   = {(char *)mem.data, (char *)mem.data + n};
            swashm_Store *s  = swashm_newstore(&r, 0);
            swashm_Exec  *x  = s ? swashm_newexec(s, &xc) : 0;
            swashm_Result res;
            memset(&res, 0, sizeof(res));
            if (x) {
                res = swashm_instantiate(x, m, 0, 0);
            }
            EXPECT(x && res.status==SWASHM_OK);
            if (x && res.instance) {
                swashm_Val d = i32v(4500);
                swashm_setfuel(x, 1<<20);
                res = swashm_call(x, exportfunc(res.instance, "deep"), &d, 1,
                                  0, 0);
                EXPECT(res.status == SWASHM_OK);
                fuel[dbg] = swashm_fuel(x);
            }
            free(mem.data);
        }
        EXPECT(fuel[0] == fuel[1]);
    }
}

// Two calls that throw can't keep each other from ever getting on (design
// §11.7). An exception block has cells of one size, and here the region
// has room for one block, which execs take turns to need for exceptions of
// different sizes, each resumed with just its need. Up to 0.5.0 a throw
// gave the block its size before it had paid, so the other one's found no
// cell, collected, and took it back, for ever. rivals.wat:
//   (tag $e0)  (tag $e1 (param i64))  (tag $e2 (param i64 x 8))
//   "throws" k: for ever an $ek, caught by its reference, then dropped,
//   and global "n" counts it
static void test_exnrivals(void)
{
    static unsigned char wasm[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x17, 0x04,
        0x60, 0x00, 0x00, 0x60, 0x01, 0x7e, 0x00, 0x60, 0x08, 0x7e, 0x7e,
        0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x00, 0x60, 0x01, 0x7f, 0x00,
        0x03, 0x02, 0x01, 0x03, 0x0d, 0x07, 0x03, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x02, 0x06, 0x06, 0x01, 0x7f, 0x01, 0x41, 0x00, 0x0b, 0x07,
        0x0e, 0x02, 0x01, 0x6e, 0x03, 0x00, 0x06, 0x74, 0x68, 0x72, 0x6f,
        0x77, 0x73, 0x00, 0x00, 0x0a, 0x43, 0x01, 0x41, 0x00, 0x03, 0x40,
        0x02, 0x69, 0x1f, 0x40, 0x01, 0x03, 0x00, 0x02, 0x40, 0x02, 0x40,
        0x02, 0x40, 0x20, 0x00, 0x0e, 0x02, 0x00, 0x01, 0x02, 0x0b, 0x08,
        0x00, 0x0b, 0x42, 0x00, 0x08, 0x01, 0x0b, 0x42, 0x00, 0x42, 0x00,
        0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42,
        0x00, 0x08, 0x02, 0x0b, 0x00, 0x0b, 0x1a, 0x23, 0x00, 0x41, 0x01,
        0x6a, 0x24, 0x00, 0x0c, 0x00, 0x0b, 0x0b,
    };
    enum { WIDE = 1000, KEPT = 100, EXECS = 3 };
    static swashm_Type wide[WIDE];
    static swashm_Val  vals[WIDE];
    for (int i = 0; i < WIDE; i++) {
        wide[i] = SWASHM_V128;
        vals[i] = typed(SWASHM_V128);
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 16;
    swashm_Module *m = M16LOAD(wasm, 0, 0);
    for (int n = 2; m && n<=EXECS; n++) {
        swashm_Arena      mem = heapregion(1<<20);
        swashm_Arena      reg = mem;
        swashm_Store     *s   = swashm_newstore(&reg, 0);
        swashm_Exec      *x[EXECS];
        long long         need[EXECS];
        for (int i = 0; i < n; i++) {
            x[i] = swashm_newexec(s, &xc);
        }
        swashm_Result     r    = swashm_instantiate(x[0], m, 0, 0);
        swashm_FuncType  *ft   = swashm_newfunctype(s, wide, WIDE, 0, 0);
        swashm_Tag       *tag  = swashm_newtag(s, ft);
        swashm_ExternType tt   = limits(SWASHM_EXTERN_TABLE, SWASHM_EXNREF,
                                        KEPT, 0, 0);
        swashm_Table     *kept = swashm_newtable(s, &tt,
                                                 typed(SWASHM_EXNREF));
        EXPECT(r.status==SWASHM_OK && tag && kept);
        if (r.status || !tag || !kept) {
            free(mem.beg);
            return;
        }
        swashm_Func   *throws = exportfunc(r.instance, "throws");
        swashm_Global *count  = swashm_export(r.instance, S("n")).as.global;

        // Blocks with one live exception each, then tables where no more
        // blocks go, leave no room at all. Then one exception dies
        int nkept = 0;
        for (; nkept < KEPT; nkept++) {
            swashm_Val e = typed(SWASHM_EXNREF);
            e.as.ref = swashm_newexn(s, tag, vals, WIDE);
            if (!e.as.ref) {
                break;
            }
            EXPECT(swashm_tableset(kept, nkept, e) == SWASHM_OK);
        }
        EXPECT(nkept>10 && nkept<KEPT);
        for (int len = 8192; len; len /= 2) {
            tt = limits(SWASHM_EXTERN_TABLE, SWASHM_FUNCREF, len, 0, 0);
            swashm_newtable(s, &tt, typed(SWASHM_FUNCREF));
        }
        for (int i = 0; i < n; i++) {
            swashm_Val k = i32v(i);
            swashm_setfuel(x[i], 1000000);
            r = swashm_call(x[i], throws, &k, 1, 0, 0);
            EXPECT(r.status==SWASHM_OOM && swashm_globalget(count).as.i32==0);
        }
        swashm_tableset(kept, 0, typed(SWASHM_EXNREF));

        for (int i = 0; i < n; i++) {
            swashm_Val k = i32v(i);
            swashm_setfuel(x[i], 0);
            r = swashm_call(x[i], throws, &k, 1, 0, 0);
            EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
            need[i] = r.need;
        }
        int idle = 0;
        for (int k = 0; k<3000 && idle<100; k++) {
            int i   = k%n;
            int was = swashm_globalget(count).as.i32;
            swashm_setfuel(x[i], need[i]);
            r = swashm_resume(x[i]);
            EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
            need[i] = r.need;
            idle    = swashm_globalget(count).as.i32==was ? idle+1 : 0;
            EXPECT(idle < 3*n);
        }
        EXPECT(swashm_globalget(count).as.i32 > 100);
        free(mem.beg);
    }
}

// The most bytes that a new store's GC heap commits, through the cage
// hook, in a call of name(a, b), which must return.
enum { PEAKYOUNG = 1<<16 };

static swashm_Size gcpeak(unsigned char *wasm, swashm_Size len,
                          char const *name, int a, int b)
{
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.gcyoung    = PEAKYOUNG;
    c.gcmax      = 64<<20;
    c.gcalloc    = m13hook;
    c.gcallocctx = &m13hookfrees;
    m13hooklimit = 0;
    m13committed = 0;
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<20;
    xc.frames = 11000;
    M16Bytes       mem = m16bytes(4<<20);
    swashm_Arena   r   = {(char *)mem.data, (char *)mem.data + mem.cap};
    swashm_Module *m   = load(wasm, len);
    swashm_Store  *s   = swashm_newstore(&r, &c);
    swashm_Exec   *x   = s ? swashm_newexec(s, &xc) : 0;
    EXPECT(m && x);
    if (!m || !x) {
        free(mem.data);
        return -1;
    }
    swashm_Result res = swashm_instantiate(x, m, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Val args[2] = {i32v(a), i32v(b)};
    res = swashm_call(x, exportfunc(res.instance, name), args, 2, 0, 0);
    EXPECT(res.status == SWASHM_OK);
    swashm_Size peak = m13committed;
    swashm_release(s);
    free(mem.data);
    return res.status==SWASHM_OK ? peak : -1;
}

// swashm_gcbytes against what programs commit. A deep stack without a
// reference in it adds nothing: collections pay for its frames, but the
// heap's size follows only from what they find. bound.wat:
//   (type $bytes (array (mut i8)))
//   (type $ring (array (mut (ref null $bytes))))
//   "deep" d n: under d more frames, n arrays of 1000 bytes, the last 16
//   kept by a $ring in a global, so minor collections promote garbage
//   and major ones follow
static void test_gcbound(void)
{
    static unsigned char wasm[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x03,
        0x5e, 0x78, 0x01, 0x5e, 0x63, 0x00, 0x01, 0x60, 0x02, 0x7f, 0x7f,
        0x00, 0x03, 0x02, 0x01, 0x02, 0x06, 0x07, 0x01, 0x63, 0x01, 0x01,
        0xd0, 0x01, 0x0b, 0x07, 0x08, 0x01, 0x04, 0x64, 0x65, 0x65, 0x70,
        0x00, 0x00, 0x0a, 0x36, 0x01, 0x34, 0x00, 0x20, 0x00, 0x04, 0x40,
        0x20, 0x00, 0x41, 0x01, 0x6b, 0x20, 0x01, 0x10, 0x00, 0x0f, 0x0b,
        0x41, 0x10, 0xfb, 0x07, 0x01, 0x24, 0x00, 0x03, 0x40, 0x23, 0x00,
        0x20, 0x01, 0x41, 0x0f, 0x71, 0x41, 0xe8, 0x07, 0xfb, 0x07, 0x00,
        0xfb, 0x0e, 0x01, 0x20, 0x01, 0x41, 0x01, 0x6b, 0x22, 0x01, 0x0d,
        0x00, 0x0b, 0x0b,
    };
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Size live  = 8 + 16*4 + 17*(8 + 1000);
    swashm_Size bound = swashm_gcbytes(live, PEAKYOUNG, 8) + (1<<16);
    for (int depth = 0; depth <= 10000; depth += 10000) {
        swashm_Size peak = gcpeak(wasm, COUNT(wasm), "deep", depth, 4000);
        EXPECT(peak>PEAKYOUNG && peak<=bound);
        if (peak > bound) {
            fprintf(stderr, "api: gcbound: depth %d: %ld of %ld\n", depth,
                    (long)peak, (long)bound);
        }
    }
}

// Exceptions that nothing can reach any more add nothing to the bound
// either: a major collection first frees them. msg.wat:
//   (type $bytes (array (mut i8)))  (tag $msg (param (ref $bytes)))
//   "errors" n: n exceptions, each with a $bytes of 4000, dropped at once
//   "kept" r, r rounds: a table keeps 100 such exceptions while 1000
//   $bytes go by, the last 16 kept, then drops them, and an array keeps
//   100 $bytes instead, past 1000 more, with nothing thrown
static void test_gcdeadexn(void)
{
    static unsigned char wasm[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x22, 0x07,
        0x5e, 0x78, 0x01, 0x5e, 0x63, 0x00, 0x01, 0x60, 0x01, 0x64, 0x00,
        0x00, 0x60, 0x00, 0x01, 0x69, 0x60, 0x00, 0x02, 0x64, 0x00, 0x69,
        0x60, 0x02, 0x7f, 0x7f, 0x00, 0x60, 0x02, 0x7f, 0x64, 0x01, 0x00,
        0x03, 0x05, 0x04, 0x03, 0x05, 0x06, 0x05, 0x04, 0x04, 0x01, 0x69,
        0x00, 0x64, 0x0d, 0x03, 0x01, 0x00, 0x02, 0x07, 0x11, 0x02, 0x06,
        0x65, 0x72, 0x72, 0x6f, 0x72, 0x73, 0x00, 0x01, 0x04, 0x6b, 0x65,
        0x70, 0x74, 0x00, 0x03, 0x0a, 0xac, 0x01, 0x04, 0x16, 0x00, 0x02,
        0x04, 0x1f, 0x40, 0x01, 0x01, 0x00, 0x00, 0x41, 0xa0, 0x1f, 0xfb,
        0x07, 0x00, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x0f, 0x0b, 0x11, 0x00,
        0x03, 0x40, 0x10, 0x00, 0x1a, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22,
        0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x22, 0x00, 0x03, 0x40, 0x20, 0x00,
        0x41, 0x01, 0x6b, 0x21, 0x00, 0x20, 0x01, 0x20, 0x00, 0x20, 0x01,
        0xfb, 0x0f, 0x70, 0x41, 0xa0, 0x1f, 0xfb, 0x07, 0x00, 0xfb, 0x0e,
        0x01, 0x20, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x5e, 0x01, 0x01, 0x64,
        0x01, 0x03, 0x40, 0x41, 0xe4, 0x00, 0x21, 0x01, 0x03, 0x40, 0x20,
        0x01, 0x41, 0x01, 0x6b, 0x21, 0x01, 0x20, 0x01, 0x10, 0x00, 0x26,
        0x00, 0x20, 0x01, 0x0d, 0x00, 0x0b, 0x41, 0xe8, 0x07, 0x41, 0x10,
        0xfb, 0x07, 0x01, 0x10, 0x02, 0x41, 0x00, 0xd0, 0x69, 0x41, 0xe4,
        0x00, 0xfc, 0x11, 0x00, 0x41, 0xe4, 0x00, 0xfb, 0x07, 0x01, 0x21,
        0x02, 0x41, 0xe4, 0x00, 0x20, 0x02, 0x10, 0x02, 0x41, 0xe8, 0x07,
        0x41, 0x10, 0xfb, 0x07, 0x01, 0x10, 0x02, 0x41, 0x00, 0xfb, 0x07,
        0x01, 0x21, 0x02, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d,
        0x00, 0x0b, 0x0b,
    };
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Size obj   = 8 + 4000;
    swashm_Size bound = swashm_gcbytes(2*obj, PEAKYOUNG, 8) + (1<<16);
    swashm_Size peak  = gcpeak(wasm, COUNT(wasm), "errors", 5000, 0);
    EXPECT(peak>PEAKYOUNG && peak<=bound);
    bound = swashm_gcbytes(2*8 + 116*4 + 117*obj, PEAKYOUNG, 208) + (1<<16);
    peak  = gcpeak(wasm, COUNT(wasm), "kept", 3, 0);
    EXPECT(peak>PEAKYOUNG && peak<=bound);
}

// What a collection costs is paid whatever becomes of the call that needed
// it (the review of 2026-12-23): of an allocation without room even so, in
// the GC heap or the exception heap, or with too little fuel left. Up to
// 0.5.0 those were free, and with a host function that swallowed the
// status Wasm could have one whole collection after another. What a nested
// call can't pay, its exec owes, and the next fuel pays that first.
// debt.wat:
//   (type $s (struct (field i32)))  (type $a (array (mut (ref null $s))))
//   (type $b (array (mut i8)))
//   (import "env" "h" (func $h (param i32)))  (tag $e (param i64 i64))
//   "keep" n: n structs, held by an $a in a global; "fill" i: an $e, held
//   by a table at i; "big" n: a $b of n bytes, dropped; "throw" i: an $e,
//   caught by its reference and dropped; "loop" n i: n times $h of i, 8
//   more each time, then DT_TAIL units more; "after" n: $h of n, then a
//   $b of n bytes, dropped, no charge of the call's own between them
// debtstart.wat: a start function that makes a $b of 2,000,000 bytes
static unsigned char debtwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x1e, 0x07, 0x5f,
    0x01, 0x7f, 0x00, 0x5e, 0x63, 0x00, 0x01, 0x5e, 0x78, 0x01, 0x60, 0x01,
    0x7f, 0x00, 0x60, 0x02, 0x7e, 0x7e, 0x00, 0x60, 0x00, 0x01, 0x69, 0x60,
    0x02, 0x7f, 0x7f, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x68, 0x00, 0x03, 0x03, 0x08, 0x07, 0x05, 0x03, 0x03, 0x03, 0x03, 0x06,
    0x03, 0x04, 0x05, 0x01, 0x69, 0x00, 0xc0, 0x3e, 0x0d, 0x03, 0x01, 0x00,
    0x04, 0x06, 0x07, 0x01, 0x63, 0x01, 0x01, 0xd0, 0x01, 0x0b, 0x07, 0x2c,
    0x06, 0x04, 0x6b, 0x65, 0x65, 0x70, 0x00, 0x02, 0x04, 0x66, 0x69, 0x6c,
    0x6c, 0x00, 0x03, 0x03, 0x62, 0x69, 0x67, 0x00, 0x04, 0x05, 0x74, 0x68,
    0x72, 0x6f, 0x77, 0x00, 0x05, 0x04, 0x6c, 0x6f, 0x6f, 0x70, 0x00, 0x06,
    0x05, 0x61, 0x66, 0x74, 0x65, 0x72, 0x00, 0x07, 0x0a, 0x7a, 0x07, 0x12,
    0x00, 0x02, 0x69, 0x1f, 0x40, 0x01, 0x03, 0x00, 0x42, 0x01, 0x42, 0x02,
    0x08, 0x00, 0x0b, 0x00, 0x0b, 0x0b, 0x23, 0x00, 0x20, 0x00, 0xfb, 0x07,
    0x01, 0x24, 0x00, 0x03, 0x40, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x21, 0x00,
    0x23, 0x00, 0x20, 0x00, 0x20, 0x00, 0xfb, 0x00, 0x00, 0xfb, 0x0e, 0x01,
    0x20, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x08, 0x00, 0x20, 0x00, 0x10, 0x01,
    0x26, 0x00, 0x0b, 0x08, 0x00, 0x20, 0x00, 0xfb, 0x07, 0x02, 0x1a, 0x0b,
    0x05, 0x00, 0x10, 0x01, 0x1a, 0x0b, 0x1c, 0x00, 0x03, 0x40, 0x20, 0x01,
    0x10, 0x00, 0x20, 0x01, 0x41, 0x08, 0x6a, 0x21, 0x01, 0x20, 0x00, 0x41,
    0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x20, 0x01, 0x1a, 0x0b, 0x0c,
    0x00, 0x20, 0x00, 0x10, 0x00, 0x20, 0x00, 0xfb, 0x07, 0x02, 0x1a, 0x0b,
};

static unsigned char debtstartwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x07, 0x02, 0x5e,
    0x78, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02, 0x01, 0x01, 0x08, 0x01, 0x00,
    0x0a, 0x0d, 0x01, 0x0b, 0x00, 0x41, 0x80, 0x89, 0xfa, 0x00, 0xfb, 0x07,
    0x00, 0x1a, 0x0b,
};

enum {
    DT_FUEL = 100000000,
    DT_TAIL = 2,
    DT_OWN  = 500                   // DT_BUDGET's nested call's fuel
};

enum {                              // what env.h does:
    DT_RETURN,                      // call f, swallow its status, return
    DT_AGAIN,                       // the same, but with two calls
    DT_BUDGET,                      // ... a call with DT_OWN units
    DT_YIELD,                       // ... and a yield before it returns
    DT_AFTER,                       // ... of "after", whose env.h calls f
    DT_START,                       // ... an instantiation of start
    DT_NONE,                        // nothing
    DT_INTR                         // request an interrupt
};

static struct {
    swashm_Func   *f;               // what env.h calls
    swashm_Exec   *x;               //   and on which exec, 0 for its own
    int            how;             // DT_*
    swashm_Func   *after;
    swashm_Module *start;
    int            calls;
    int            status;          // the last call's
    long long      need;            //   its need,
    long long      left;            //   and the fuel after it
    long long      used;            // by all of them
    int            nofuel;          // the hook's events: OUTOFFUEL,
    int            fault;           //   FAULT, and what that was
    int            refill;          // it brings the fuel to need, or with
                                    //   -1 one unit less
} dt;

static int dthost(swashm_Call *call)
{
    swashm_Exec  *x   = dt.x ? dt.x : call->exec;
    swashm_Func  *f   = dt.f;
    swashm_Val    arg = i32v((int)(unsigned)call->slots[0]);
    long long     had = swashm_fuel(x);
    int           how = dt.how;
    if (how >= DT_NONE) {
        if (how == DT_INTR) {
            swashm_interrupt(x);
        }
        return SWASHM_OK;
    } else if (how==DT_YIELD && call->resumed) {
        return SWASHM_OK;
    } else if (how == DT_BUDGET) {
        swashm_setfuel(x, DT_OWN);
    } else if (how == DT_AFTER) {
        f      = dt.after;
        dt.how = DT_RETURN;
    }
    swashm_Result r = how==DT_START ? swashm_instantiate(x, dt.start, 0, 0)
                                    : swashm_call(x, f, &arg, 1, 0, 0);
    dt.how = how;
    if (r.resumable) {
        swashm_abandon(x);
    } else if (r.status==SWASHM_OUTOFFUEL && swashm_fuel(x)==had) {
        return r.status;            // it didn't start: once there is fuel
    }
    dt.calls++;
    dt.status = r.status;
    dt.need   = r.need;
    dt.left   = swashm_fuel(x);
    dt.used  += had - dt.left;
    if (how == DT_AGAIN) {
        r = swashm_call(x, f, &arg, 1, 0, 0);
        EXPECT(r.status==(had<DT_FUEL/2 ? SWASHM_OUTOFFUEL : dt.status));
    } else if (how == DT_BUDGET) {
        swashm_setfuel(x, had);
    }
    return how==DT_YIELD ? SWASHM_YIELDED : SWASHM_OK;
}

static int dthook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event == SWASHM_EV_OUTOFFUEL) {
        dt.nofuel++;
        if (dt.refill) {
            EXPECT(!swashm_fuel(e->exec));
            swashm_setfuel(e->exec, e->need - (dt.refill<0));
        }
    } else if (e->event == SWASHM_EV_FAULT) {
        dt.fault = e->status;
    }
    return SWASHM_DEBUG_CONTINUE;
}

static void dtreset(swashm_Func *f, swashm_Exec *x)
{
    memset(&dt, 0, sizeof(dt));
    dt.f = f;
    dt.x = x;
}

// "loop" n arg on fuel units, and what it used.
static long long dtloop(swashm_Exec *x, swashm_Instance *inst, int n, int arg,
                        long long fuel, int want)
{
    swashm_Val args[2] = {i32v(n), i32v(arg)};
    swashm_setfuel(x, fuel);
    int st = swashm_call(x, exportfunc(inst, "loop"), args, 2, 0, 0).status;
    EXPECT(st == want);
    if (st == SWASHM_OUTOFFUEL) {
        swashm_abandon(x);
    }
    return fuel - swashm_fuel(x);
}

// "loop" 3 arg in grants of q, or of what a stop needs if that is more: it
// makes the same calls, and takes want units, as in one piece. With q a
// nested call gets to its collection.
static void dtgrants(swashm_Exec *x, swashm_Instance *inst, int arg,
                     long long q, long long want)
{
    swashm_Val args[2] = {i32v(3), i32v(arg)};
    long long  grant   = q;
    long long  used    = 0;
    int        stops   = 0;
    dt.calls = 0;
    swashm_setfuel(x, q);
    swashm_Result r = swashm_call(x, exportfunc(inst, "loop"), args, 2, 0, 0);
    for (; r.status==SWASHM_OUTOFFUEL && r.resumable && stops<99; stops++) {
        EXPECT(r.need > swashm_fuel(x));
        used += grant - swashm_fuel(x);
        grant = r.need>q ? r.need : q;
        swashm_setfuel(x, grant);
        r = swashm_resume(x);
    }
    used += grant - swashm_fuel(x);
    EXPECT(r.status==SWASHM_OK && dt.calls==3 && used==want);
}

// "loop" 1 arg takes whole units, but gets to the DT_TAIL after its loop
// on less than its nested call's collection costs. What it needs there is
// all that it hasn't paid. The next fuel goes to the collection first, but
// only as it resumes, and the tail is paid whole. Given up there, it
// leaves nothing to a later call. A host function that yielded must run
// again before that, for which the collection has to be paid: it stops
// there first, and needs no more than that.
static void dtowes(swashm_Exec *x, swashm_Instance *inst, int arg,
                   long long whole)
{
    swashm_Val args[2] = {i32v(1), i32v(arg)};
    for (int k = 0; k < 8; k++) {
        long long fuel = 100 + whole/12*k;
        long long rest = whole - fuel;
        long long tail = dt.how==DT_YIELD ? DT_TAIL : 0;    // not needed yet
        swashm_setfuel(x, fuel);
        swashm_Result r = swashm_call(x, exportfunc(inst, "loop"), args, 2,
                                      0, 0);
        if (dt.how == DT_YIELD) {
            EXPECT(r.status==SWASHM_YIELDED && r.resumable && !r.need);
            r = swashm_resume(x);
        }
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
        EXPECT(r.need==rest-tail && !swashm_fuel(x));
        swashm_setfuel(x, rest/2);
        EXPECT(swashm_fuel(x) == rest/2);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
        EXPECT(r.need==rest-tail-rest/2 && !swashm_fuel(x));
        swashm_setfuel(x, r.need+tail-1);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
        EXPECT(r.need==DT_TAIL && swashm_fuel(x)==DT_TAIL-1);
        if (k%2) {
            swashm_setfuel(x, DT_TAIL);
            EXPECT(swashm_resume(x).status==SWASHM_OK && !swashm_fuel(x));
        }
        swashm_abandon(x);
    }
}

// f(arg) finds no room, however it is called. Returns what that costs,
// once an earlier call has made every object old.
static long long dtnoroom(swashm_Exec *x, swashm_Exec *x2,
                          swashm_Instance *inst, swashm_Func *f, int arg)
{
    swashm_Val    a = i32v(arg);
    swashm_Result r;
    long long     cost = 0;
    for (int i = 0; i < 3; i++) {
        swashm_setfuel(x, DT_FUEL);
        r = swashm_call(x, f, &a, 1, 0, 0);
        EXPECT(r.status==SWASHM_OOM && !r.resumable && !r.need);
        EXPECT(i<2 || DT_FUEL-swashm_fuel(x)==cost);
        cost = DT_FUEL - swashm_fuel(x);
    }

    // In grants, too small to pay it all at once, the same in all. Given
    // up halfway, no later call pays the rest
    for (int k = 1; k <= 4; k++) {
        long long grant = cost/k - 1;
        long long given = grant;
        int       stops = 0;
        swashm_setfuel(x, grant);
        r = swashm_call(x, f, &a, 1, 0, 0);
        while (r.status==SWASHM_OUTOFFUEL && r.resumable && stops<9) {
            EXPECT(!swashm_fuel(x) && r.need==cost-given);
            stops++;
            given += grant;
            swashm_setfuel(x, grant);
            r = swashm_resume(x);
        }
        EXPECT(r.status==SWASHM_OOM && !r.resumable && stops==k);
        EXPECT(given-swashm_fuel(x) == cost);

        swashm_setfuel(x, grant);
        r = swashm_call(x, f, &a, 1, 0, 0);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
        swashm_abandon(x);
        swashm_setfuel(x, DT_FUEL);
        r = swashm_call(x, f, &a, 1, 0, 0);
        EXPECT(r.status==SWASHM_OOM && DT_FUEL-swashm_fuel(x)==cost);
    }

    // Swallowed by a host function: Wasm goes on, and has paid each time,
    // a frame more for the caller's
    long long used[4];
    for (int n = 1; n < 4; n++) {
        dtreset(f, 0);
        used[n] = dtloop(x, inst, n, arg, DT_FUEL, SWASHM_OK);
        EXPECT(dt.calls==n && dt.status==SWASHM_OOM);
        EXPECT(dt.used>=n*cost && dt.used<=n*(cost + 2));
        EXPECT(used[n]>dt.used && used[n]<dt.used+20*n);
    }
    EXPECT(used[3]-used[2] == used[2]-used[1]);
    dtowes(x, inst, arg, used[1]);
    for (long long q = 20; q < 5*cost; q *= 7) {
        dtgrants(x, inst, arg, q, used[3]);
    }

    // A call on another exec is no nested one, and its exec pays
    dtreset(f, x2);
    swashm_setfuel(x2, DT_FUEL);
    used[0] = dtloop(x, inst, 3, arg, DT_FUEL, SWASHM_OK);
    EXPECT(dt.calls==3 && dt.status==SWASHM_OOM && used[0]<20*3);
    EXPECT(dt.used>=3*cost && dt.used<=3*(cost + 2));

    // With less fuel than that, Wasm has none left to go on with
    dtreset(f, 0);
    EXPECT(dtloop(x, inst, 3, arg, cost/2, SWASHM_OUTOFFUEL) == cost/2);
    EXPECT(dt.calls==1 && dt.status==SWASHM_OOM && !dt.left);
    return cost;
}

static void test_debt(void)
{
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Type   ti = SWASHM_I32;
    swashm_Val    a;
    swashm_Result r;
    long long     cost[2] = {0, 0};
    for (int debug = 0; debug < 2; debug++) {
        swashm_Module *m = M16LOAD(debtwasm, debug ? SWASHM_LOAD_DEBUG : 0,
                                   0);
        swashm_Config  conf;
        memset(&conf, 0, sizeof(conf));
        conf.gcmax = 1<<20;
        swashm_Arena  mem = heapregion(12<<20);
        swashm_Arena  reg = mem;
        swashm_Store *s   = swashm_newstore(&reg, &conf);
        swashm_Exec  *x   = s ? swashm_newexec(s, 0) : 0;
        swashm_Exec  *x2  = x ? swashm_newexec(s, 0) : 0;
        EXPECT(m && x2);
        if (!m || !x2) {
            free(mem.beg);
            return;
        }
        swashm_Extern h = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(
            s, swashm_newfunctype(s, &ti, 1, 0, 0), dthost, 0));
        r = swashm_instantiate(x, m, &h, 1);
        EXPECT(r.status == SWASHM_OK);
        swashm_Instance *inst  = r.instance;
        swashm_Func     *big   = exportfunc(inst, "big");
        swashm_Func     *after = exportfunc(inst, "after");
        swashm_Module   *start = M16LOAD(debtstartwasm, 0, 0);

        // 20,000 structs, which each major collection goes through. The
        // price is the same with plain translation, and for a debugger
        a = i32v(20000);
        r = swashm_call(x, exportfunc(inst, "keep"), &a, 1, 0, 0);
        EXPECT(r.status == SWASHM_OK);
        cost[debug] = dtnoroom(x, x2, inst, big, 2000000);
        EXPECT(cost[debug] == 10668);

        // However the nested call was made, and whatever its host function
        // does then. A second one can't start, so it doesn't collect. Two,
        // one in the other, both do. What a host function gives a call of
        // its own is no part of the price
        dtreset(big, 0);
        long long whole = dtloop(x, inst, 1, 2000000, DT_FUEL, SWASHM_OK);
        for (int how = DT_AGAIN; how <= DT_START; how++) {
            dtreset(big, 0);
            dt.how   = how;
            dt.after = after;
            dt.start = start;
            long long price = how==DT_BUDGET ? whole-DT_OWN : whole;
            if (how==DT_AFTER || how==DT_START) {
                price = dtloop(x, inst, 1, 2000000, DT_FUEL, SWASHM_OK);
                EXPECT(price > (how==DT_AFTER ? 2*cost[debug] : cost[debug]));
            } else if (how == DT_BUDGET) {
                EXPECT(dtloop(x, inst, 1, 2000000, DT_FUEL, SWASHM_OK)==price);
            }
            dtowes(x, inst, 2000000, price);
        }

        // What is owed as the outermost call ends is no later call's
        dtreset(big, 0);
        a = i32v(2000000);
        swashm_setfuel(x, 100);
        r = swashm_call(x, h.as.func, &a, 1, 0, 0);
        EXPECT(r.status==SWASHM_OK && dt.status==SWASHM_OOM);
        EXPECT(dt.need==0 && !swashm_fuel(x));
        EXPECT(dtloop(x, inst, 1, 2000000, DT_FUEL, SWASHM_OK) == whole);

        // An array for which there is room after a collection, but too
        // little fuel, and a larger one each time, which needs another
        dtreset(big, 0);
        EXPECT(dtloop(x, inst, 50, 600000, 2000, SWASHM_OUTOFFUEL) == 2000);
        EXPECT(dt.calls==1 && dt.status==SWASHM_OUTOFFUEL && !dt.left);

        // In an outermost call: it needs what it hasn't paid. An interrupt
        // between the collection and the charge for both finds the first
        // one paid, and changes nothing in all
        dtreset(0, 0);
        dt.how = DT_NONE;
        a      = i32v(600000);
        for (int i = 0; i < 3; i++) {           // each collects the last one
            swashm_setfuel(x, DT_FUEL);
            EXPECT(swashm_call(x, after, &a, 1, 0, 0).status == SWASHM_OK);
            whole = DT_FUEL - swashm_fuel(x);
        }
        EXPECT(whole > cost[debug]/2 + 600008/32);
        swashm_setfuel(x, 1000);
        r = swashm_call(x, after, &a, 1, 0, 0);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
        EXPECT(r.need==whole-1000 && !swashm_fuel(x));
        swashm_setfuel(x, r.need);
        EXPECT(swashm_resume(x).status==SWASHM_OK && !swashm_fuel(x));
        dt.how = DT_INTR;
        swashm_setfuel(x, whole);
        r = swashm_call(x, after, &a, 1, 0, 0);
        EXPECT(r.status==SWASHM_INTERRUPTED && r.resumable);
        EXPECT(swashm_fuel(x) == 600008/32);
        EXPECT(swashm_resume(x).status==SWASHM_OK && !swashm_fuel(x));

        // In a nested call a debugger can bring the fuel. With one unit
        // less it ends there, but has paid for the collection
        for (int refill = 1; debug && refill >= -1; refill -= 2) {
            dtreset(big, 0);
            dt.refill = refill;
            swashm_debughook(x, dthook, 0);
            swashm_Val args[2] = {i32v(1), a};
            swashm_setfuel(x, 1000);
            r = swashm_call(x, exportfunc(inst, "loop"), args, 2, 0, 0);
            EXPECT(r.status == SWASHM_OK);
            if (refill > 0) {
                EXPECT(dt.status==SWASHM_OK && dt.nofuel==2);
                EXPECT(!swashm_fuel(x));
            } else {
                EXPECT(dt.status==SWASHM_OUTOFFUEL && dt.nofuel==1);
                EXPECT(dt.need==600008/32 && dt.left==dt.need-1);
                EXPECT(swashm_fuel(x) == dt.left-DT_TAIL);
            }
            swashm_debughook(x, 0, 0);
        }

        // A debugger hears of the fuel first and of the room last, and may
        // pay on the way
        for (int refill = 0; debug && refill<2; refill++) {
            dtreset(0, 0);
            dt.refill = refill;
            swashm_debughook(x, dthook, 0);
            swashm_setfuel(x, 1000);
            a = i32v(2000000);
            r = swashm_call(x, big, &a, 1, 0, 0);
            if (!refill) {
                EXPECT(r.status==SWASHM_OUTOFFUEL && r.need==cost[0]-1000);
                EXPECT(dt.nofuel==1 && !dt.fault);
                swashm_setfuel(x, r.need);
                r = swashm_resume(x);
            }
            EXPECT(r.status==SWASHM_OOM && !swashm_fuel(x));
            EXPECT(dt.nofuel==1 && dt.fault==SWASHM_OOM);
            swashm_debughook(x, 0, 0);
        }

        // A start function without room traps, once it has paid
        swashm_setfuel(x, 1000);
        r = swashm_instantiate(x, start, 0, 0);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && r.instance);
        EXPECT(swashm_instancestate(r.instance) == SWASHM_INITIALIZING);
        swashm_setfuel(x, r.need);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_TRAP && r.trap==SWASHM_TRAP_HOST);
        EXPECT(streq(r.message, "out of memory in the start function"));
        EXPECT(swashm_instancestate(r.instance)==SWASHM_FAILED);
        EXPECT(!swashm_fuel(x));

        // 4,000 exceptions that a table holds, and no room in the region
        // for another block of them
        swashm_Val null = typed(SWASHM_FUNCREF);
        int        n    = 0;
        for (r.status = SWASHM_OK; r.status==SWASHM_OK && n<8000; n++) {
            for (unsigned k = 1<<20; n==4000 && k; k /= 2) {
                swashm_ExternType t = limits(SWASHM_EXTERN_TABLE,
                                             SWASHM_FUNCREF, k, 0, 0);
                while (swashm_newtable(s, &t, null)) {}
            }
            swashm_setfuel(x, DT_FUEL);
            a = i32v(n);
            r = swashm_call(x, exportfunc(inst, "fill"), &a, 1, 0, 0);
        }
        EXPECT(r.status==SWASHM_OOM && n>4000);
        long long exn = dtnoroom(x, x2, inst, exportfunc(inst, "throw"), 0);
        EXPECT(exn > 5*n/8);        // slot, cell, element and two values
        free(mem.beg);
    }
}

// No host function is called while the exec owes for a collection: it might
// set the fuel, as a budget for a nested call, which would then pay for
// what others did before, and only in small grants (design §7.5). The call
// stops before it instead, and the function hasn't run, so it isn't told
// that it is resumed. unpaid.wat:
//   (type $h (func (param i32) (result i32)))
//   (import "env" "mk" (func $mk))  (import "env" "h" (func $h (type $h)))
//   (tag (export "tag") (param i64 i64))
//   (func (export "work") (param $n i32)
//     (loop $l
//       (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
//   (func (export "burn") (call $mk))
//   (func (export "inner") (call $mk) (drop (call $h (i32.const 0))))
//   (func (export "none") (type $h) (call $h (local.get 0)))
//   (func (export "run") (type $h) (call $mk) (call $h (local.get 0)))
//   (func (export "tail") (type $h)
//     (call $mk) (return_call $h (local.get 0)))
static unsigned char unpaidwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x12, 0x04, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60, 0x02, 0x7e, 0x7e, 0x00,
    0x60, 0x01, 0x7f, 0x00, 0x02, 0x12, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x02,
    0x6d, 0x6b, 0x00, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x68, 0x00, 0x00,
    0x03, 0x07, 0x06, 0x03, 0x01, 0x01, 0x00, 0x00, 0x00, 0x0d, 0x03, 0x01,
    0x00, 0x02, 0x07, 0x31, 0x07, 0x03, 0x74, 0x61, 0x67, 0x04, 0x00, 0x04,
    0x77, 0x6f, 0x72, 0x6b, 0x00, 0x02, 0x04, 0x62, 0x75, 0x72, 0x6e, 0x00,
    0x03, 0x05, 0x69, 0x6e, 0x6e, 0x65, 0x72, 0x00, 0x04, 0x04, 0x6e, 0x6f,
    0x6e, 0x65, 0x00, 0x05, 0x03, 0x72, 0x75, 0x6e, 0x00, 0x06, 0x04, 0x74,
    0x61, 0x69, 0x6c, 0x00, 0x07, 0x0a, 0x38, 0x06, 0x0e, 0x00, 0x03, 0x40,
    0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x04,
    0x00, 0x10, 0x00, 0x0b, 0x09, 0x00, 0x10, 0x00, 0x41, 0x00, 0x10, 0x01,
    0x1a, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x01, 0x0b, 0x08, 0x00, 0x10,
    0x00, 0x20, 0x00, 0x10, 0x01, 0x0b, 0x08, 0x00, 0x10, 0x00, 0x20, 0x00,
    0x12, 0x01, 0x0b,
};

enum {                              // what env.h does:
    UP_NONE,                        // nothing
    UP_BUDGET,                      // "work" on UP_WORK's price, its result
                                    //   the status
    UP_YIELD,                       // "burn" and a yield, then the same
    UP_TWO,                         // "burn" on UP_FEW units, then the
                                    //   same, once swashm_charge(call, 1)
                                    //   shows that nothing is owed
    UP_INNER,                       // "inner", whose status it passes on
    UP_COUNT,
    UP_WORK = 100,
    UP_FEW  = 10
};

static struct {
    swashm_Store *s;
    swashm_Tag   *tag;
    swashm_Func  *work;
    swashm_Func  *burn;
    swashm_Func  *inner;
    long long     budget;           // what work(UP_WORK) takes
    int           made;             // calls of mk,
    int           calls;            //   and of h but h(UP_NONE)
    int           yielded;
    int           nofuel;           // the hook's events
    long long     brought;          //   and what it added
} up;

static int upmk(swashm_Call *call)
{
    EXPECT(!call->resumed);         // nothing stops it
    up.made++;
    swashm_Val v[2] = {i64v(1), i64v(2)};
    int        n    = 0;
    while (n<2500 && swashm_newexn(up.s, up.tag, v, 2)) {
        n++;
    }
    EXPECT(n == 2500);
    EXPECT(swashm_charge(call, SWASHM_FUELMAX));    // no part of any need
    return SWASHM_OK;
}

static int uphost(swashm_Call *call)
{
    swashm_Exec *x   = call->exec;
    int          how = (int)call->slots[0];
    if (how == UP_NONE) {
        EXPECT(!call->resumed);
        return SWASHM_OK;
    }
    EXPECT(!!call->resumed == !!up.calls);
    up.calls++;
    if (how == UP_INNER) {
        int status = swashm_call(x, up.inner, 0, 0, 0, 0).status;
        call->slots[0] = status ? call->slots[0] : 0;
        return status;
    } else if (how==UP_YIELD && !up.yielded) {
        int status = swashm_call(x, up.burn, 0, 0, 0, 0).status;
        up.yielded = !status;
        return status ? status : SWASHM_YIELDED;
    } else if (how == UP_TWO) {
        long long own = swashm_fuel(x);
        swashm_setfuel(x, UP_FEW);
        EXPECT(!swashm_call(x, up.burn, 0, 0, 0, 0).status);
        swashm_Val none = i32v(UP_NONE);        // it can call this, though
        EXPECT(!swashm_fuel(x));
        EXPECT(!swashm_call(x, call->func, &none, 1, &none, 1).status);
        swashm_setfuel(x, own);
        int status = swashm_charge(call, 1);
        if (status) {
            return status;
        }
    }
    swashm_Val n   = i32v(UP_WORK);
    long long  own = swashm_fuel(x);
    swashm_setfuel(x, up.budget);
    int        status = swashm_call(x, up.work, &n, 1, 0, 0).status;
    EXPECT(!status && !swashm_fuel(x));
    swashm_setfuel(x, own);
    call->slots[0] = (unsigned)status;
    return SWASHM_OK;
}

static int uphook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event == SWASHM_EV_OUTOFFUEL) {
        EXPECT(e->need > swashm_fuel(e->exec));
        up.nofuel++;
        up.brought += e->need - swashm_fuel(e->exec);
        swashm_setfuel(e->exec, e->need);
    }
    return SWASHM_DEBUG_CONTINUE;
}

// f(how) on fuel units, which must return 0, resumed with q more each time,
// but with no less than its need if that is set. Returns what it took.
static long long upcall(swashm_Exec *x, swashm_Func *f, int how,
                        long long fuel, long long q, int need)
{
    swashm_Val a     = i32v(how);
    swashm_Val v     = i32v(-1);
    long long  given = fuel;
    up.made    = 0;
    up.calls   = 0;
    up.yielded = 0;
    up.nofuel  = 0;
    up.brought = 0;
    swashm_setfuel(x, fuel);
    swashm_Result r = swashm_call(x, f, &a, 1, &v, 1);
    int bad = 0;
    for (int i = 0; r.status && r.resumable && i<100000; i++) {
        long long left = swashm_fuel(x);
        long long more = need && r.need-left>q ? r.need-left : q;
        bad  += r.status!=SWASHM_YIELDED && r.need<=left;
        given += more;
        swashm_setfuel(x, left+more);
        r = swashm_resume(x);
    }
    EXPECT(r.status==SWASHM_OK && v.as.i32==0 && !bad);
    swashm_abandon(x);
    return given + up.brought - swashm_fuel(x);
}

static void test_unpaid(void)
{
    static long long used[2][3][UP_COUNT];
    static char *names[] = {"run", "tail", "none"};
    static long long quanta[] = {1, 7, 1000};
    for (int debug = 0; debug < 2; debug++) {
        swashm_Module *m   = M16LOAD(unpaidwasm,
                                     debug ? SWASHM_LOAD_DEBUG : 0, 0);
        swashm_Arena   mem = heapregion(8<<20);
        swashm_Arena   reg = mem;
        swashm_Store  *s   = swashm_newstore(&reg, 0);
        swashm_Exec   *x   = s ? swashm_newexec(s, 0) : 0;
        EXPECT(m && x);
        if (!m || !x) {
            free(mem.beg);
            return;
        }
        memset(&up, 0, sizeof(up));
        up.s = s;
        swashm_Extern imports[2];
        imports[0] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(
            s, swashm_importtype(s, m, 0), upmk, 0));
        imports[1] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(
            s, swashm_importtype(s, m, 1), uphost, 0));
        swashm_Result r = swashm_instantiate(x, m, imports, 2);
        EXPECT(r.status == SWASHM_OK);
        swashm_Instance *inst = r.instance;
        up.tag   = swashm_export(inst, S("tag")).as.tag;
        up.work  = exportfunc(inst, "work");
        up.burn  = exportfunc(inst, "burn");
        up.inner = exportfunc(inst, "inner");
        swashm_Val a = i32v(UP_WORK);
        swashm_setfuel(x, DT_FUEL);
        EXPECT(!swashm_call(x, up.work, &a, 1, 0, 0).status);
        up.budget = DT_FUEL - swashm_fuel(x);

        // In grants of any size a call does what it does in one go. It
        // takes the same, too, if no host function does its work again
        for (int i = 0; i < COUNT(names); i++) {
            swashm_Func *f = exportfunc(inst, names[i]);
            for (int how = UP_NONE; how < UP_COUNT; how++) {
                long long whole = upcall(x, f, how, DT_FUEL, 0, 0);
                int       again = how>=UP_TWO;
                int       calls = how==UP_NONE ? 0 : how==UP_YIELD ? 2 : 1;
                used[debug][i][how] = whole;
                EXPECT(up.calls == calls);
                EXPECT(upcall(x, f, how, 0, 0, 1)==whole || again);
                for (int q = 0; q < COUNT(quanta); q++) {
                    long long n = upcall(x, f, how, quanta[q], quanta[q],
                                         again);
                    EXPECT(n==whole || again);
                }

                // A debugger's hook can bring the fuel, in a nested call,
                // too. It doesn't hear of a host function's own charge
                swashm_debughook(x, uphook, 0);
                long long n = upcall(x, f, how, 0, 0, how==UP_TWO);
                EXPECT(how==UP_TWO || (n==whole && up.calls==calls));
                EXPECT(up.nofuel);
                swashm_debughook(x, 0, 0);
            }
        }

        // The stop is the caller's, and needs what is owed, no more
        swashm_Func *run  = exportfunc(inst, "run");
        long long    none = upcall(x, exportfunc(inst, "none"), UP_NONE,
                                   DT_FUEL, 0, 0);
        long long    due  = used[debug][0][UP_NONE] - none;
        swashm_Frame fr[4];
        swashm_Val   v    = i32v(-1);
        a = i32v(UP_BUDGET);
        for (int i = 0; i < 2; i++) {
            up.made  = 0;
            up.calls = 0;
            swashm_setfuel(x, 100);
            r = swashm_call(x, run, &a, 1, &v, 1);
            EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
            EXPECT(!swashm_fuel(x) && up.made==1 && !up.calls);
            EXPECT(r.need>due-100 && r.need<due);
            EXPECT(swashm_backtrace(x, fr, 4)==1 && fr[0].func==run);
            swashm_setfuel(x, r.need-1);
            r = swashm_resume(x);
            EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && r.need==1);
            EXPECT(!swashm_fuel(x) && up.made==1 && !up.calls);
            EXPECT(swashm_backtrace(x, fr, 4)==1 && fr[0].func==run);
            if (i) {
                break;
            }
            swashm_setfuel(x, r.need);
            r = swashm_resume(x);
            EXPECT(up.made==1 && up.calls==1);
            EXPECT(r.status==SWASHM_OK && !v.as.i32 && !swashm_fuel(x));
        }

        // An interrupt comes after it, and given up there it leaves nothing
        // to a later call
        swashm_interrupt(x);
        swashm_setfuel(x, 0);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.need==1 && !up.calls);
        swashm_abandon(x);
        swashm_setfuel(x, DT_FUEL);
        r = swashm_call(x, up.work, &a, 1, 0, 0);
        EXPECT(r.status==SWASHM_INTERRUPTED && r.resumable);
        EXPECT(swashm_resume(x).status == SWASHM_OK);
        EXPECT(upcall(x, run, UP_BUDGET, DT_FUEL, 0, 0) ==
               used[debug][0][UP_BUDGET]);

        // So with a host function called by the host itself, once it is
        // called again, but not with one that it calls in another: the
        // burn's debt is dropped as the call ends
        swashm_Func *h = imports[1].as.func;
        for (int q = 0; q < COUNT(quanta); q++) {
            upcall(x, h, UP_YIELD, quanta[q], quanta[q], 0);
            EXPECT(up.calls>=2 && up.made==1);
        }

        // A nested call that is over doesn't stop for what it owes, but one
        // that has a host function to call does. The host function that
        // passes this on isn't run again until that is paid
        up.calls = 0;
        swashm_setfuel(x, 100);
        EXPECT(swashm_call(x, up.burn, 0, 0, 0, 0).status == SWASHM_OK);
        EXPECT(!swashm_fuel(x));
        a = i32v(UP_INNER);
        swashm_setfuel(x, 100);
        r = swashm_call(x, exportfunc(inst, "none"), &a, 1, &v, 1);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && up.calls==1);
        EXPECT(swashm_backtrace(x, fr, 4) == 3);
        EXPECT(fr[0].func==up.inner && fr[1].func==h);
        swashm_setfuel(x, 1);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && up.calls==1);
        EXPECT(r.need>0 && r.need<due);
        EXPECT(swashm_backtrace(x, fr, 4)==2 && fr[0].func==h);
        swashm_setfuel(x, r.need);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable && up.calls==2);
        swashm_setfuel(x, DT_FUEL);
        r = swashm_resume(x);
        EXPECT(r.status==SWASHM_OK && !v.as.i32 && up.calls==3);
        swashm_abandon(x);
        free(mem.beg);
    }
    EXPECT(!memcmp(used[0], used[1], sizeof(used[0])));
}

// A stop in a host function: the resume runs the function again from its
// start, so the stop's need is also what that has cost until then. With
// just its need each time, the call gets past where it stopped if the
// function does the same again, and nothing is left there (design §7.5).
// Up to 0.5.0 need was the step's alone, and a host function that charged
// twice stopped at the second charge for ever. The module is test_debt's,
// whose "loop" n i calls h(i), h(i+8) and so on: here only h(0) to h(2) do
// something, so "loop" n 3 is Wasm that runs for a while.
enum {                              // what they do, with a number n:
    ND_END,
    ND_CHARGE,                      // swashm_charge of n
    ND_NEVER,                       // ... of more than there can be
    ND_ARRAY,                       // swashm_newarray of n bytes
    ND_WASM,                        // a nested call: "loop" n 3
    ND_NEST,                        // ... "loop" 1 n, that is h(n)
    ND_BIG,                         // ... "big" n
    ND_THROW,                       // ... test_search's f(n), which throws
    ND_OWN,                         // ... "loop" 3 3 on n units of its own
    ND_SIDE,                        // ... "loop" n 3 on an exec without fuel
    ND_ADD,                         // n more units, or -n fewer
    ND_SET,                         // n units, whatever it had
    ND_STOP,                        // a bare SWASHM_OUTOFFUEL
    ND_MAY  = 64                    // flag: goes on if it fails
};

typedef struct {
    int kind;
    int n;
} NdStep;

enum {                              // what to expect of a case:
    ND_EXACT = 1,                   // each need is just enough, at least
                                    //   once h(0) has all that it takes off
    ND_OWES  = 2,                   //   but may shrink: a debt counts twice,
                                    //   to pay it and to run into it again
    ND_LIVE  = 4,                   // it collects, with 20,000 structs live
    ND_TAKEN = 8,                   //   each time, since side takes the room
    ND_NOEND = 16                   // h(0) stops on its own account
};

static struct {
    NdStep       steps[3][4];       // h(i)'s are steps[i], and h()'s steps[0]
    int          how;
    swashm_Func *loop;
    swashm_Func *big;
    swashm_Func *f;                 // test_search's
    swashm_Type  bytes;             // (ref null $b)
    swashm_Exec *side;
    int          stopped;           // is it h(0) that stopped?
    long long    want;              //   and if at a charge of its own, what
                                    //   it needs by the fuel it saw, unless
                                    //   it owes any
    int          nofuel;            // the debug hook's events
} nd;

static int ndcall(swashm_Exec *x, swashm_Func *f, int n, int arg)
{
    swashm_Val    args[2] = {i32v(n), i32v(arg)};
    swashm_Result r       = swashm_call(x, f, args, f==nd.big ? 1 : 2, 0, 0);
    if (r.resumable) {
        swashm_abandon(x);
    }
    return r.status;
}

static int ndstep(swashm_Call *call, NdStep s)
{
    swashm_Exec *x   = call->exec;
    long long    had = swashm_fuel(x);
    swashm_Val   args[3];
    int          status;
    switch (s.kind & ~ND_MAY) {
    case ND_CHARGE:
        return swashm_charge(call, s.n);
    case ND_NEVER:
        return swashm_charge(call, LLONG_MAX);
    case ND_ARRAY:
        return swashm_newarray(call, nd.bytes, s.n).status;
    case ND_WASM:
        return ndcall(x, nd.loop, s.n, 3);
    case ND_NEST:
        return ndcall(x, nd.loop, 1, s.n);
    case ND_BIG:
        return ndcall(x, nd.big, s.n, 0);
    case ND_THROW:
        args[0] = i32v(s.n);
        args[1] = i32v(0);
        args[2] = i32v(0);
        return swashm_call(x, nd.f, args, 3, args, 1).status;
    case ND_OWN:
        swashm_setfuel(x, s.n);
        status = ndcall(x, nd.loop, 3, 3);
        swashm_setfuel(x, had);
        return status;
    case ND_SIDE:
        swashm_setfuel(nd.side, 0);
        return ndcall(nd.side, nd.loop, s.n, 3);
    case ND_ADD:
        swashm_setfuel(x, had + s.n);
        return SWASHM_OK;
    case ND_SET:
        swashm_setfuel(x, s.n);
        return SWASHM_OK;
    }
    return SWASHM_OUTOFFUEL;
}

static int ndhost(swashm_Call *call)
{
    int       i   = call->nparams ? (int)call->slots[0] : 0;
    long long had = swashm_fuel(call->exec);
    nd.stopped |= !i;
    for (int k = 0; i<3 && k<4 && nd.steps[i][k].kind; k++) {
        NdStep s      = nd.steps[i][k];
        int    status = ndstep(call, s);
        if (status && !(s.kind & ND_MAY)) {
            long long cost = had - swashm_fuel(call->exec);
            nd.want = s.kind!=ND_CHARGE ? 0 : cost>0 ? s.n+cost : s.n;
            return status;
        }
    }
    nd.stopped &= !!i;
    return SWASHM_OK;
}

static int ndhook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event == SWASHM_EV_OUTOFFUEL) {
        nd.nofuel++;
        swashm_setfuel(e->exec, e->need);
    }
    return SWASHM_DEBUG_CONTINUE;
}

// Resume x with just its need, each time, until it ends or needs nothing.
// It gets on: where h(0) stops again it needs more, since it does and pays
// for all that it did before, and then gets further. Returns the last
// result, but with h(0)'s last need.
static swashm_Result ndresume(swashm_Exec *x, swashm_Result r)
{
    long long need = 0;
    for (int i = 0; r.resumable && r.need && i<200; i++) {
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.need>swashm_fuel(x));
        if (nd.how & ND_TAKEN) {
            swashm_setfuel(nd.side, DT_FUEL);
            EXPECT(ndcall(nd.side, nd.big, 600000, 0) == SWASHM_OK);
        }
        if (nd.stopped) {
            int more = r.need>need || (nd.how & (ND_OWES | ND_TAKEN));
            EXPECT(more);
            EXPECT(!(nd.how&ND_EXACT) || !nd.want || r.need==nd.want);
            if (!more) {
                break;                  // it never will
            }
            need = r.need;
        }
        swashm_setfuel(x, r.need);
        r = swashm_resume(x);
    }
    EXPECT(!r.resumable || !r.need);    // it took 200 resumes at most
    r.need = need;
    return r;
}

// Did r, ndresume's, end as the case should, whose h(0) costs whole?
static int ndended(swashm_Exec *x, swashm_Result r, long long whole)
{
    int ok = nd.how&ND_NOEND ? r.status==SWASHM_OUTOFFUEL && r.resumable
                             : r.status==SWASHM_OK;
    ok &= !(nd.how&ND_EXACT) || (r.need==whole && !swashm_fuel(x));
    swashm_abandon(x);
    return ok;
}

// f(1, 0) on fuel units, then as ndresume. The host calls h(0) with that,
// and "loop" does.
static swashm_Result ndrun(swashm_Exec *x, swashm_Func *f, long long fuel)
{
    swashm_Val args[2] = {i32v(f==nd.loop), i32v(0)};
    nd.stopped = 0;
    swashm_setfuel(x, fuel);
    return ndresume(x, swashm_call(x, f, args, f==nd.loop ? 2 : 1, 0, 0));
}

static void test_need(void)
{
    static struct {
        int    how;
        NdStep steps[3][4];
    } cases[] = {
        {ND_EXACT, {{{ND_CHARGE, 10}, {ND_CHARGE, 20}}}},
        {ND_EXACT, {{{ND_ARRAY, 320}, {ND_CHARGE, 20}}}},
        {ND_EXACT, {{{ND_CHARGE, 5}, {ND_ARRAY, 320}, {ND_ARRAY, 640}}}},
        {ND_EXACT, {{{ND_WASM, 3}, {ND_CHARGE, 20}}}},
        {ND_EXACT, {{{ND_WASM, 2}, {ND_ARRAY, 320}, {ND_WASM, 2}}}},
        {ND_EXACT, {{{ND_CHARGE, 5}, {ND_NEST, 1}, {ND_CHARGE, 5}},
                    {{ND_CHARGE, 7}, {ND_NEST, 2}, {ND_ARRAY, 320}},
                    {{ND_WASM, 2}, {ND_CHARGE, 9}}}},
        // A failure that it goes on from, further each time
        {ND_EXACT, {{{ND_WASM|ND_MAY, 3}, {ND_CHARGE, 20}}}},
        // It sets the fuel: a budget for a nested call, and then its own
        // back; some taken away, but at first more than it has, so that it
        // stops there twice; some added, and more than it costs
        {ND_EXACT, {{{ND_CHARGE, 10}, {ND_OWN, 500}, {ND_CHARGE, 20}}}},
        {ND_EXACT, {{{ND_CHARGE, 10}, {ND_ADD, -6}, {ND_CHARGE, 20}}}},
        {ND_EXACT, {{{ND_ADD, 4}, {ND_CHARGE, 10}, {ND_CHARGE, 20}}}},
        {0,        {{{ND_ADD, 50}, {ND_CHARGE, 10}, {ND_CHARGE, 100}}}},
        // It passes on what stopped a call on another exec or a budget of
        // its own, or nothing. No fuel helps
        {ND_NOEND, {{{ND_CHARGE, 10}, {ND_SIDE, 1}}}},
        {ND_NOEND, {{{ND_CHARGE, 10}, {ND_OWN, 1}}}},
        {ND_NOEND, {{{ND_CHARGE, 10}, {ND_STOP, 0}}}},
        // Its nested call throws, and what the search costs past the fuel
        // is owed, until the resume, or the fuel that h(0) adds (20 less
        // than it then needs, which no failed call leaves)
        {ND_EXACT|ND_OWES, {{{ND_THROW, 9}, {ND_CHARGE, 20}}}},
        {ND_EXACT, {{{ND_THROW|ND_MAY, 9}, {ND_ADD, 40}, {ND_CHARGE, 60}}}},
        // It collects, and can't pay for that at first
        {ND_LIVE,  {{{ND_BIG, 600000}, {ND_CHARGE, 20}}}},
        {ND_LIVE,  {{{ND_BIG|ND_MAY, 600000}, {ND_CHARGE, 20}}}},
        {ND_LIVE,  {{{ND_CHARGE, 9}, {ND_NEST, 1}, {ND_CHARGE, 9}},
                    {{ND_BIG, 600000}, {ND_CHARGE, 9}}}},
    };
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Module *m      = M16LOAD(debtwasm, 0, 0);
    swashm_Module *search = LOAD(searchwasm);
    swashm_Module *start  = LOAD(hoststartwasm);
    swashm_Type    ti     = SWASHM_I32;
    swashm_Config  conf;
    memset(&conf, 0, sizeof(conf));
    conf.gcmax = 1<<20;
    swashm_Arena  mem = heapregion(12<<20);
    swashm_Arena  reg = mem;
    swashm_Store *s   = swashm_newstore(&reg, &conf);
    swashm_Exec  *x   = s ? swashm_newexec(s, 0) : 0;
    memset(&nd, 0, sizeof(nd));
    nd.side = x ? swashm_newexec(s, 0) : 0;
    EXPECT(m && search && start && nd.side);
    if (!m || !search || !start || !nd.side) {
        free(mem.beg);
        return;
    }
    swashm_FuncType *th = swashm_newfunctype(s, &ti, 1, 0, 0);
    swashm_FuncType *t0 = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Extern    h0 = ext(SWASHM_EXTERN_FUNC,
                              swashm_newfunc(s, t0, ndhost, 0));
    swashm_Extern    imports[2];
    imports[0] = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, th, ndhost, 0));
    imports[1] = ext(SWASHM_EXTERN_TAG, swashm_newtag(s, th));
    swashm_Func  *h = imports[0].as.func;
    swashm_Result r = swashm_instantiate(x, search, imports, 2);
    EXPECT(r.status == SWASHM_OK);
    nd.f = exportfunc(r.instance, "f");
    r = swashm_instantiate(x, m, imports, 1);
    EXPECT(r.status == SWASHM_OK);
    nd.loop  = exportfunc(r.instance, "loop");
    nd.big   = exportfunc(r.instance, "big");
    nd.bytes = swashm_storetype(s, m, 2, 1);
    swashm_Val   a    = i32v(20000);
    swashm_Func *keep = exportfunc(r.instance, "keep");
    for (int i = 0; i < COUNT(cases); i++) {
        int before = failures;
        nd.how = cases[i].how;
        memcpy(nd.steps, cases[i].steps, sizeof(nd.steps));
        if (nd.how & ND_LIVE) {
            swashm_setfuel(x, SWASHM_FUELMAX);
            EXPECT(swashm_call(x, keep, &a, 1, 0, 0).status == SWASHM_OK);
        }
        r = ndrun(x, h, DT_FUEL);
        long long whole = DT_FUEL - swashm_fuel(x);
        EXPECT(!r.need);                // it had enough
        swashm_abandon(x);

        // Begun on nothing, on half of what h(0) costs, and on a unit less,
        // then called by Wasm, and by a start function
        EXPECT(ndended(x, ndrun(x, h, 0), whole));
        EXPECT(ndended(x, ndrun(x, h, whole/2), whole));
        EXPECT(ndended(x, ndrun(x, h, whole-1), whole));
        EXPECT(ndended(x, ndrun(x, nd.loop, 0), whole));
        nd.stopped = 0;
        swashm_setfuel(x, 0);
        r = ndresume(x, swashm_instantiate(x, start, &h0, 1));
        EXPECT(ndended(x, r, whole));

        // Though another exec takes the room that a nested call has made,
        // each time, so that it has to collect again
        if (nd.how & ND_LIVE) {
            nd.how |= ND_TAKEN;
            EXPECT(ndended(x, ndrun(x, h, 0), whole));
        }
        if (failures != before) {
            fprintf(stderr, "api: need: case %d\n", i);
        }
    }

    // What a debug hook brings to a nested call, a resume has to bring
    // itself: here all of it at once. The second function first goes on
    // from a call that found no room and couldn't pay for its collection,
    // so the hook's first fuel for the next call goes there
    NdStep hooked[][4] = {
        {{ND_WASM, 3}, {ND_CHARGE, 20}},
        {{ND_BIG|ND_MAY, 2000000}, {ND_WASM, 3}, {ND_CHARGE, 20}},
    };
    a = i32v(0);
    for (int i = 0; i < COUNT(hooked); i++) {
        memcpy(nd.steps[0], hooked[i], sizeof(hooked[i]));
        long long whole = 0;
        for (int k = 0; k < 3; k++) {   // then every object is old
            swashm_setfuel(x, DT_FUEL);
            r = swashm_call(x, h, &a, 1, 0, 0);
            EXPECT(r.status == SWASHM_OK);
            whole = DT_FUEL - swashm_fuel(x);
        }
        EXPECT(!i || whole>10000);
        for (int less = 0; less < 2; less++) {
            nd.nofuel = 0;
            swashm_debughook(x, ndhook, 0);
            swashm_setfuel(x, 0);
            r = swashm_call(x, h, &a, 1, 0, 0);
            EXPECT(r.status==SWASHM_OUTOFFUEL && r.resumable);
            EXPECT(nd.nofuel>3 && r.need==whole && !swashm_fuel(x));
            swashm_debughook(x, 0, 0);
            swashm_setfuel(x, r.need - less);
            r = swashm_resume(x);
            EXPECT(r.status == (less ? SWASHM_OUTOFFUEL : SWASHM_OK));
            EXPECT(less || !swashm_fuel(x));
            swashm_abandon(x);
        }
    }

    // No grant helps if it leaves itself too little, and need is always
    // more than the last one, which it takes to have been spent
    NdStep little[] = {{ND_SET, 10}, {ND_CHARGE, 20}, {ND_END, 0}};
    memcpy(nd.steps, little, sizeof(little));
    swashm_setfuel(x, 100);
    r = swashm_call(x, h, &a, 1, 0, 0);
    for (int i = 1; i < 5; i++) {
        EXPECT(r.status==SWASHM_OUTOFFUEL && r.need==100+10*i);
        swashm_setfuel(x, r.need);
        r = swashm_resume(x);
    }
    swashm_setfuel(x, SWASHM_FUELMAX);
    r = swashm_resume(x);
    EXPECT(r.status==SWASHM_OUTOFFUEL && r.need==SWASHM_FUELMAX+10);
    swashm_abandon(x);

    // need stays at the most it can say, though what a nested call has
    // spent, and what it owes for its collection, come on top
    NdStep never[] = {{ND_BIG|ND_MAY, 600000}, {ND_NEVER, 0}};
    memcpy(nd.steps, never, sizeof(never));
    swashm_setfuel(x, 1000);
    r = swashm_call(x, h, &a, 1, 0, 0);
    EXPECT(r.status==SWASHM_OUTOFFUEL && r.need==LLONG_MAX);
    EXPECT(!swashm_fuel(x));
    swashm_abandon(x);
    free(mem.beg);
}

// The room a collection makes for a stopped call isn't kept for it: another
// exec of the store may take it before the resume, which then collects,
// and owes, again (design §11.8). share.wat:
//   (type $b (array (mut i8)))  (type $s (struct (field (ref null $s))))
//   "keep" n: a list of n $s, held by a global
//   "big" n: for ever a $b of n bytes, dropped, which global "n" counts
//   "small": for ever an $s, dropped
static unsigned char sharewasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x10, 0x04, 0x5e,
    0x78, 0x01, 0x5f, 0x01, 0x63, 0x01, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60,
    0x00, 0x00, 0x03, 0x04, 0x03, 0x02, 0x02, 0x03, 0x06, 0x0c, 0x02, 0x63,
    0x01, 0x01, 0xd0, 0x01, 0x0b, 0x7f, 0x01, 0x41, 0x00, 0x0b, 0x07, 0x1a,
    0x04, 0x01, 0x6e, 0x03, 0x01, 0x04, 0x6b, 0x65, 0x65, 0x70, 0x00, 0x00,
    0x03, 0x62, 0x69, 0x67, 0x00, 0x01, 0x05, 0x73, 0x6d, 0x61, 0x6c, 0x6c,
    0x00, 0x02, 0x0a, 0x38, 0x03, 0x15, 0x00, 0x03, 0x40, 0x23, 0x00, 0xfb,
    0x00, 0x01, 0x24, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d,
    0x00, 0x0b, 0x0b, 0x14, 0x00, 0x03, 0x40, 0x20, 0x00, 0xfb, 0x07, 0x00,
    0x1a, 0x23, 0x01, 0x41, 0x01, 0x6a, 0x24, 0x01, 0x0c, 0x00, 0x0b, 0x0b,
    0x0b, 0x00, 0x03, 0x40, 0xfb, 0x01, 0x01, 0x1a, 0x0c, 0x00, 0x0b, 0x0b,
};

// The same for a bulk op and for throws. turn.wat:
//   (type $s (struct))  (type $r (array (mut (ref null $s))))
//   "young": fills an $r of 5,000, held by a global, with a new $s
//   "copy": for ever copies that $r into another, which global "n" counts
//   "one", "four": for ever a throw of so many i64s, caught with its
//     exnref (catch_all_ref), which "n" counts
static unsigned char turnwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x15, 0x05, 0x5f,
    0x00, 0x5e, 0x63, 0x00, 0x01, 0x60, 0x01, 0x7e, 0x00, 0x60, 0x04, 0x7e,
    0x7e, 0x7e, 0x7e, 0x00, 0x60, 0x00, 0x00, 0x03, 0x05, 0x04, 0x04, 0x04,
    0x04, 0x04, 0x0d, 0x05, 0x02, 0x00, 0x02, 0x00, 0x03, 0x06, 0x1a, 0x03,
    0x7f, 0x01, 0x41, 0x00, 0x0b, 0x64, 0x01, 0x00, 0x41, 0x88, 0x27, 0xfb,
    0x07, 0x01, 0x0b, 0x64, 0x01, 0x00, 0x41, 0x88, 0x27, 0xfb, 0x07, 0x01,
    0x0b, 0x07, 0x21, 0x05, 0x01, 0x6e, 0x03, 0x00, 0x05, 0x79, 0x6f, 0x75,
    0x6e, 0x67, 0x00, 0x00, 0x04, 0x63, 0x6f, 0x70, 0x79, 0x00, 0x01, 0x03,
    0x6f, 0x6e, 0x65, 0x00, 0x02, 0x04, 0x66, 0x6f, 0x75, 0x72, 0x00, 0x03,
    0x0a, 0x71, 0x04, 0x0f, 0x00, 0x23, 0x02, 0x41, 0x00, 0xfb, 0x00, 0x00,
    0x41, 0x88, 0x27, 0xfb, 0x10, 0x01, 0x0b, 0x1d, 0x00, 0x03, 0x40, 0x23,
    0x01, 0x41, 0x00, 0x23, 0x02, 0x41, 0x00, 0x41, 0x88, 0x27, 0xfb, 0x11,
    0x01, 0x01, 0x23, 0x00, 0x41, 0x01, 0x6a, 0x24, 0x00, 0x0c, 0x00, 0x0b,
    0x0b, 0x1d, 0x00, 0x03, 0x40, 0x02, 0x69, 0x1f, 0x40, 0x01, 0x03, 0x00,
    0x42, 0x00, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x1a, 0x23, 0x00, 0x41, 0x01,
    0x6a, 0x24, 0x00, 0x0c, 0x00, 0x0b, 0x0b, 0x23, 0x00, 0x03, 0x40, 0x02,
    0x69, 0x1f, 0x40, 0x01, 0x03, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00,
    0x42, 0x00, 0x08, 0x01, 0x0b, 0x00, 0x0b, 0x1a, 0x23, 0x00, 0x41, 0x01,
    0x6a, 0x24, 0x00, 0x0c, 0x00, 0x0b, 0x0b,
};

typedef struct {
    swashm_Exec     *x;
    swashm_Instance *inst;
    int              status;        // at its latest stop, or end
    int              on;            // did it get on with its last grant?
    long long        need;
    swashm_Size      at;            // where in the module it stopped
} Sharer;

// n execs in a store of len bytes that share an instance of m. Returns the
// store's memory, or null if that doesn't hold them.
static void *sharers(Sharer *e, int n, swashm_Module *m, swashm_Size len,
                     swashm_Config *conf, swashm_ExecConfig *ec)
{
    swashm_Arena     mem  = heapregion(len);
    swashm_Arena     reg  = mem;
    swashm_Store    *s    = swashm_newstore(&reg, conf);
    swashm_Instance *inst = 0;
    memset(e, 0, (size_t)n*sizeof(*e));
    for (int k = 0; s && k<n; k++) {
        e[k].x = swashm_newexec(s, ec);
        inst   = k ? inst : swashm_instantiate(e[k].x, m, 0, 0).instance;
        e[k].inst = inst;
    }
    if (inst && e[n-1].x) {
        return mem.beg;
    }
    free(mem.beg);
    return 0;
}

static int sharecount(Sharer *e)
{
    return swashm_globalget(swashm_export(e->inst, S("n")).as.global).as.i32;
}

// Call name(arg), an arg of 0 being none, or without a name resume, on fuel
// units. Returns what it has spent of them at its next stop or its end.
static long long share(Sharer *e, char const *name, int arg, long long fuel)
{
    swashm_Val    a     = i32v(arg);
    swashm_Frame  f     = {0};
    int           count = sharecount(e);
    swashm_setfuel(e->x, fuel);
    swashm_Result r = name ? swashm_call(e->x, exportfunc(e->inst, name), &a,
                                         arg!=0, 0, 0)
                           : swashm_resume(e->x);
    swashm_backtrace(e->x, &f, 1);
    e->on     = !r.resumable || f.offset!=e->at || sharecount(e)!=count;
    e->status = r.status;
    e->need   = r.need;
    e->at     = f.offset;
    return fuel - swashm_fuel(e->x);
}

// A turn of a quantum, or what the next step needs if that is more, and
// then at once just its new need, as runquanta in the guide (§5) ends
// each of its turns. Did it get on?
static int shareturn(Sharer *e, long long quantum)
{
    share(e, 0, 0, quantum>e->need ? quantum : e->need);
    int on = e->on;
    if (e->need) {
        share(e, 0, 0, e->need);
    }
    return on || e->on;
}

static void test_starve(void)
{
    static struct {
        int                size;    // the large arrays'
        int                live;    // structs
        unsigned long long young;
    } cases[] = {
        {1<<20,  0,    0},          // a minor collection, for next to nothing
        {100000, 7500, 4096},       // a major one, for more than the array
    };
    static int const quanta[] = {1, 1000, 100000};
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Module *m = M16LOAD(sharewasm, 0, 0);
    swashm_Config  conf;
    Sharer         e[5];
    for (int i = 0; m && i<COUNT(cases); i++) {
        memset(&conf, 0, sizeof(conf));
        conf.gcyoung = cases[i].young;
        void *mem = sharers(e, 5, m, 16<<20, &conf, 0);
        EXPECT(mem);
        if (!mem) {
            return;
        }
        if (cases[i].live) {
            share(e+0, "keep", cases[i].live, SWASHM_FUELMAX);
            EXPECT(e[0].status == SWASHM_OK);
        }

        // With another that makes a struct before each of its resumes, a
        // call that gets its need alone never gets its array. It pays for
        // all it causes: a collection a grant, always the same
        long long cost = 0;
        share(e+1, "small", 0, 0);
        share(e+0, "big", cases[i].size, 0);
        for (int k = 0; k < 500; k++) {
            long long need = e[0].need;
            long long had  = e[1].need;
            EXPECT(share(e+1, 0, 0, had) == had);
            long long used = share(e+0, 0, 0, need);
            EXPECT(e[0].on==!k && e[0].status==SWASHM_OUTOFFUEL);
            EXPECT(k<3 || (used==cost && e[0].need==need));
            cost = used;
        }
        EXPECT(cost > 0);
        EXPECT((cost > cases[i].size/32) == (cases[i].live > 0));
        EXPECT(sharecount(e) == 0);

        // Nor does it with any amount of fuel, if swashm_interrupt asks it
        // to stop before the collection is done. But then that is paid, so
        // a resume at once has only the array to pay
        for (int k = 0; k < 100; k++) {
            share(e+1, 0, 0, e[1].need);
            swashm_interrupt(e[0].x);
            long long used = share(e+0, 0, 0, SWASHM_FUELMAX);
            EXPECT(!e[0].on && e[0].status==SWASHM_INTERRUPTED);
            EXPECT(k<1 || used==cost);
        }
        share(e+0, 0, 0, 0);
        EXPECT(e[0].need == cases[i].size/32);
        share(e+0, 0, 0, e[0].need);
        EXPECT(sharecount(e)==1 && !swashm_fuel(e[0].x));

        // A grant for one more collection besides is enough, to the unit
        share(e+0, 0, 0, e[0].need);                // to the next array
        for (int less = 1; less >= 0; less--) {
            share(e+1, 0, 0, e[1].need);
            share(e+0, 0, 0, e[0].need+cost-less);
            EXPECT(sharecount(e) == 2-less);
        }
        EXPECT(!swashm_fuel(e[0].x));

        // So is a fixed quantum of a collection and the array, once it has
        // paid what the call owes. A unit less never is
        share(e+0, 0, 0, e[0].need);
        for (int k = 0; k < 50; k++) {
            share(e+1, 0, 0, e[1].need);
            share(e+0, 0, 0, cost + cases[i].size/32 - (k<49));
            EXPECT(sharecount(e) == (k<49 ? 2 : 3));
        }

        // So is its need, if the other doesn't run in between: each turn
        // that ends with that gets an array, whatever the quantum
        for (int k = 0; k < 60; k++) {
            int count = sharecount(e);
            share(e+1, 0, 0, e[1].need);
            EXPECT(shareturn(e+0, quanta[k%COUNT(quanta)]));
            EXPECT(sharecount(e) > count);
        }
        free(mem);
    }

    // Calls that each get just their need, in turn, can't keep one another
    // from getting on. The room made for one does for a smaller one too, so
    // after others took it all, each of n collects once, here for a larger
    // array each time, and then the first gets its own
    memset(&conf, 0, sizeof(conf));
    conf.gcyoung = 4096;
    conf.gcmax   = 4<<20;
    void *mem = m ? sharers(e, 4, m, 16<<20, &conf, 0) : 0;
    EXPECT(mem);
    if (!mem) {
        return;
    }
    for (int k = 0; k < 3; k++) {
        share(e+k, "big", 100000 + 100000*k, 0);
        share(e+k, 0, 0, e[k].need);                // to the array
    }
    swashm_Size array = e[0].at;
    share(e+3, "small", 0, 0);
    for (int round = 0; round < 20; round++) {
        if (e[0].at != array) {
            share(e+0, 0, 0, e[0].need);
        }
        share(e+3, 0, 0, 150000);
        for (int k = 0; k < 4; k++) {
            share(e+k%3, 0, 0, e[k%3].need);
            EXPECT(e[k%3].on == (k==3));
        }
        EXPECT(sharecount(e) == round+1);
    }

    // An allocation that finds no room even after its collection takes back
    // what the others had, but its next resume ends its call. So one of n
    // gets on, or ends, at the 2n-th resume at the latest
    for (int k = 0; k < 3; k++) {
        swashm_abandon(e[k].x);
    }
    for (int k = 0; k < 2; k++) {
        share(e+k, "big", k ? 2700000 : 2400000, 0);
        share(e+k, 0, 0, e[k].need);                // there is room yet
        EXPECT(e[k].at==array && e[k].status==SWASHM_OUTOFFUEL);
    }
    share(e+2, "keep", 200000, SWASHM_FUELMAX);     // none for the second
    for (int k = 0; k < 5; k++) {
        share(e+k%2, 0, 0, e[k%2].need);
        EXPECT(e[k%2].on == (k>=3));
        EXPECT(e[k%2].status == (k==3 ? SWASHM_OOM : SWASHM_OUTOFFUEL));
    }
    EXPECT(sharecount(e) == 21);
    free(mem);

    // A bulk op whose source the other fills with young objects. It has to
    // collect them first, since the store buffer can't take the 5,000 slots
    // of either array. A quantum that covers the copy alone never gets it
    // on, and with a second grant each turn does
    m = M16LOAD(turnwasm, 0, 0);
    conf.gcyoung = 64;
    mem = m ? sharers(e, 2, m, 4<<20, &conf, 0) : 0;
    EXPECT(mem);
    if (!mem) {
        return;
    }
    for (int k = 0; k < 20; k++) {                  // makes both arrays old
        share(e+1, "young", 0, SWASHM_FUELMAX);
    }
    share(e+0, "copy", 0, 0);
    for (int k = 0; k < 200; k++) {
        share(e+1, "young", 0, SWASHM_FUELMAX);
        EXPECT(e[1].status == SWASHM_OK);
        if (k < 100) {
            share(e+0, 0, 0, 1000>e[0].need ? 1000 : e[0].need);
        } else {
            EXPECT(shareturn(e+0, 1000));
        }
        EXPECT(sharecount(e) == (k<100 ? 0 : k-99));
    }
    free(mem);

    // Two throws whose exceptions differ in size, so that they can't share a
    // block, in regions with room for none, for one and for more. With a
    // second grant each turn gets on, also where the two have one block
    swashm_ExecConfig ec;
    memset(&ec, 0, sizeof(ec));
    ec.stack  = 1<<14;
    ec.frames = 16;
    swashm_Size least  = swashm_storebytes() + 2*swashm_execbytes(&ec, 0) +
                         swashm_instancebytes(m, 0);
    int         ends[2] = {0, 0};
    for (int kib = 0; kib < 160; kib += 4) {
        mem = sharers(e, 2, m, least + 1024*kib, 0, &ec);
        if (!mem) {
            continue;                               // not even the module's
        }
        share(e+0, "one", 0, 0);
        share(e+1, "four", 0, 0);
        for (int k = 0; k<100 && e[0].need && e[1].need; k++) {
            EXPECT(shareturn(e+k%2, 1));
        }
        ends[sharecount(e) > 0]++;
        free(mem);
    }
    EXPECT(ends[0]>0 && ends[1]>4);
}

// A call stopped at a branch keeps no exception alive that it has let go
// of, though optimized code writes the slot which that was in, or whose
// number looks like its handle, only once the branch is paid for (§11.7).
// Without GC only, where a map says less. stopkeep.wat, where $new makes
// an exception that holds its argument and three i64s:
//   (global $g (mut exnref) (ref.null exn))
//   "list" n: a list of n exceptions, held by $g
//   "garbage" n: n exceptions, each dropped
//   (func (export "temp") (param $n i32)
//     (local $null exnref)
//     (block $b
//       (global.get $g)
//       (global.set $g (ref.null exn))
//       drop
//       (local.get $null)
//       (br $b))
//     (global.set $g (local.get $null)))
//   (func $set (param exnref) (param $n i32) (param exnref) (result i32)
//     (local $zero i32)
//     (global.set $g (ref.null exn))
//     (block $b
//       (local.set $n (local.get $zero))
//       (br $b))
//     (local.get $n))
//   (func $step (param exnref) (param $n i32) (param exnref) (result i32)
//     (global.set $g (ref.null exn))
//     (block $b
//       (br_if $b (local.tee $n (i32.add (local.get $n) (i32.const 1))))
//       (unreachable))
//     (local.get $n))
//   "set" n, "step" n: call these with n between two nulls
static unsigned char stopkeepwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x20, 0x05, 0x60,
    0x04, 0x7e, 0x7e, 0x7e, 0x69, 0x00, 0x60, 0x01, 0x69, 0x01, 0x69, 0x60,
    0x00, 0x05, 0x7e, 0x7e, 0x7e, 0x69, 0x69, 0x60, 0x01, 0x7f, 0x00, 0x60,
    0x03, 0x69, 0x7f, 0x69, 0x01, 0x7f, 0x03, 0x09, 0x08, 0x01, 0x03, 0x03,
    0x03, 0x04, 0x04, 0x03, 0x03, 0x0d, 0x03, 0x01, 0x00, 0x00, 0x06, 0x0b,
    0x02, 0x69, 0x01, 0xd0, 0x69, 0x0b, 0x7f, 0x00, 0x41, 0x00, 0x0b, 0x07,
    0x2e, 0x07, 0x04, 0x6c, 0x69, 0x73, 0x74, 0x00, 0x01, 0x07, 0x67, 0x61,
    0x72, 0x62, 0x61, 0x67, 0x65, 0x00, 0x02, 0x04, 0x74, 0x65, 0x6d, 0x70,
    0x00, 0x03, 0x03, 0x73, 0x65, 0x74, 0x00, 0x06, 0x04, 0x73, 0x74, 0x65,
    0x70, 0x00, 0x07, 0x01, 0x6e, 0x03, 0x01, 0x01, 0x67, 0x03, 0x00, 0x0a,
    0x9c, 0x01, 0x08, 0x18, 0x00, 0x02, 0x02, 0x1f, 0x40, 0x01, 0x01, 0x00,
    0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x20, 0x00, 0x08, 0x00, 0x0b,
    0x00, 0x0b, 0x0f, 0x0b, 0x14, 0x00, 0x03, 0x40, 0x23, 0x00, 0x10, 0x00,
    0x24, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b,
    0x0b, 0x13, 0x00, 0x03, 0x40, 0xd0, 0x69, 0x10, 0x00, 0x1a, 0x20, 0x00,
    0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b, 0x16, 0x01, 0x01,
    0x69, 0x02, 0x40, 0x23, 0x00, 0xd0, 0x69, 0x24, 0x00, 0x1a, 0x20, 0x01,
    0x0c, 0x00, 0x0b, 0x20, 0x01, 0x24, 0x00, 0x0b, 0x13, 0x01, 0x01, 0x7f,
    0xd0, 0x69, 0x24, 0x00, 0x02, 0x40, 0x20, 0x03, 0x21, 0x01, 0x0c, 0x00,
    0x0b, 0x20, 0x01, 0x0b, 0x15, 0x00, 0xd0, 0x69, 0x24, 0x00, 0x02, 0x40,
    0x20, 0x01, 0x41, 0x01, 0x6a, 0x22, 0x01, 0x0d, 0x00, 0x00, 0x0b, 0x20,
    0x01, 0x0b, 0x0b, 0x00, 0xd0, 0x69, 0x20, 0x00, 0xd0, 0x69, 0x10, 0x04,
    0x1a, 0x0b, 0x0b, 0x00, 0xd0, 0x69, 0x20, 0x00, 0xd0, 0x69, 0x10, 0x05,
    0x1a, 0x0b,
};

static void test_stopkeep(void)
{
    enum { LIST = 500, HANDLE = (LIST-1)*4 + 3 };   // its last, held by $g
    static struct {
        char const *name;
        swashm_Size at;     // the branch
    } cases[] = {{"temp", 0xcc}, {"set", 0xe2}, {"step", 0xf7}};
    swashm_Module *m = loadf(stopkeepwasm, COUNT(stopkeepwasm),
                             SWASHM_F_V3 & ~SWASHM_F_GC);
    swashm_ExecConfig ec;
    memset(&ec, 0, sizeof(ec));
    ec.stack  = 1<<14;
    ec.frames = 16;
    for (int i = 0; m && i<COUNT(cases); i++) {
        long long used[2];
        for (int k = 0; k < 2; k++) {
            Sharer e[2];
            void  *mem = sharers(e, 2, m, 256<<10, 0, &ec);
            EXPECT(mem);
            if (!mem) {
                return;
            }
            swashm_Global *g = swashm_export(e->inst, S("g")).as.global;
            share(e+1, "list", LIST, SWASHM_FUELMAX);
            EXPECT(e[1].status == SWASHM_OK);
            EXPECT((swashm_globalget(g).as.ref & 0xffffffff) == HANDLE);

            // Only in the second round does the call see the list at all
            if (!k) {
                EXPECT(!swashm_globalset(g, typed(SWASHM_EXNREF)));
            }
            share(e+0, cases[i].name, k ? HANDLE : 1, 0);
            for (int j = 0; j<5 && e[0].at!=cases[i].at; j++) {
                share(e+0, 0, 0, e[0].need);
            }
            EXPECT(e[0].at==cases[i].at && e[0].status==SWASHM_OUTOFFUEL);
            EXPECT(!swashm_globalget(g).as.ref);
            used[k] = share(e+1, "garbage", 20000, SWASHM_FUELMAX);
            EXPECT(e[1].status == SWASHM_OK);
            share(e+0, 0, 0, SWASHM_FUELMAX);
            EXPECT(e[0].status == SWASHM_OK);
            free(mem);
        }
        EXPECT(used[0] == used[1]);
        if (used[0] != used[1]) {
            fprintf(stderr, "api: stopkeep: %s: %lld, %lld\n", cases[i].name,
                    used[0], used[1]);
        }
    }
}

// What a host function calls starts at the same place on the stack in every
// translation, though optimized code reads call_indirect's index and
// call_ref's reference from a local where plain code has it in the slot
// after the arguments, over which such a call goes. So it runs out of
// stack at the same depth, for the same fuel, and the host function's stop
// after it still finds its callee and its arguments again (design §7.4).
// hosttop.wat:
//   (type $h (func (param externref i32) (result i32)))
//   (type $f (func (param externref i32 i32) (result i32)))
//   (import "env" "h" (func $h (type $h)))
//   (table $t 2 funcref)  (table $u i64 2 funcref), both with $rec, $h
//   (func $rec (export "rec") (param i32) (call $rec (local.get 0)))
//   then an $f for each of call_indirect $t and $u and call_ref, and of
//   these as tail calls, with the index or reference from a local, computed
//   and constant, such as
//   (func (export "il") (type $f) (local i64 (ref null $h))
//     (local.set 3 (i64.extend_i32_u (local.get 2)))
//     (local.set 4 (ref.func $h))
//     (call_indirect $t (type $h)
//       (local.get 0) (local.get 1) (local.get 2)))
// gcstart.wat makes the store one with GC objects, where a call to a host
// function has a copy of its arguments above them:
//   (type $b (array i8))
//   (func $s (drop (array.new_default $b (i32.const 1))))  (start $s)
static unsigned char hosttopwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x12, 0x03, 0x60,
    0x02, 0x6f, 0x7f, 0x01, 0x7f, 0x60, 0x03, 0x6f, 0x7f, 0x7f, 0x01, 0x7f,
    0x60, 0x01, 0x7f, 0x00, 0x02, 0x09, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x68, 0x00, 0x00, 0x03, 0x14, 0x13, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x04, 0x07, 0x02, 0x70, 0x00, 0x02, 0x70, 0x04, 0x02, 0x07, 0x6a,
    0x13, 0x03, 0x72, 0x65, 0x63, 0x00, 0x01, 0x02, 0x69, 0x6c, 0x00, 0x02,
    0x02, 0x69, 0x78, 0x00, 0x03, 0x02, 0x69, 0x63, 0x00, 0x04, 0x03, 0x74,
    0x69, 0x6c, 0x00, 0x05, 0x03, 0x74, 0x69, 0x78, 0x00, 0x06, 0x03, 0x74,
    0x69, 0x63, 0x00, 0x07, 0x02, 0x75, 0x6c, 0x00, 0x08, 0x02, 0x75, 0x78,
    0x00, 0x09, 0x02, 0x75, 0x63, 0x00, 0x0a, 0x03, 0x74, 0x75, 0x6c, 0x00,
    0x0b, 0x03, 0x74, 0x75, 0x78, 0x00, 0x0c, 0x03, 0x74, 0x75, 0x63, 0x00,
    0x0d, 0x02, 0x72, 0x6c, 0x00, 0x0e, 0x02, 0x72, 0x78, 0x00, 0x0f, 0x02,
    0x72, 0x63, 0x00, 0x10, 0x03, 0x74, 0x72, 0x6c, 0x00, 0x11, 0x03, 0x74,
    0x72, 0x78, 0x00, 0x12, 0x03, 0x74, 0x72, 0x63, 0x00, 0x13, 0x09, 0x17,
    0x03, 0x02, 0x00, 0x41, 0x00, 0x0b, 0x00, 0x02, 0x01, 0x00, 0x02, 0x01,
    0x42, 0x00, 0x0b, 0x00, 0x02, 0x01, 0x00, 0x03, 0x00, 0x01, 0x00, 0x0a,
    0xee, 0x03, 0x13, 0x06, 0x00, 0x20, 0x00, 0x10, 0x01, 0x0b, 0x19, 0x02,
    0x01, 0x7e, 0x01, 0x63, 0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00,
    0x21, 0x04, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x11, 0x00, 0x00, 0x0b,
    0x1c, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20, 0x02, 0xad, 0x21, 0x03,
    0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x41, 0x01,
    0x71, 0x11, 0x00, 0x00, 0x0b, 0x19, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00,
    0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20,
    0x01, 0x41, 0x01, 0x11, 0x00, 0x00, 0x0b, 0x19, 0x02, 0x01, 0x7e, 0x01,
    0x63, 0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20,
    0x00, 0x20, 0x01, 0x20, 0x02, 0x13, 0x00, 0x00, 0x0b, 0x1c, 0x02, 0x01,
    0x7e, 0x01, 0x63, 0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21,
    0x04, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x41, 0x01, 0x71, 0x13, 0x00,
    0x00, 0x0b, 0x19, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20, 0x02, 0xad,
    0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01, 0x41, 0x01,
    0x13, 0x00, 0x00, 0x0b, 0x19, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20,
    0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01,
    0x20, 0x03, 0x11, 0x00, 0x01, 0x0b, 0x1a, 0x02, 0x01, 0x7e, 0x01, 0x63,
    0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00,
    0x20, 0x01, 0x20, 0x02, 0xad, 0x11, 0x00, 0x01, 0x0b, 0x19, 0x02, 0x01,
    0x7e, 0x01, 0x63, 0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21,
    0x04, 0x20, 0x00, 0x20, 0x01, 0x42, 0x01, 0x11, 0x00, 0x01, 0x0b, 0x19,
    0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2,
    0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01, 0x20, 0x03, 0x13, 0x00, 0x01,
    0x0b, 0x1a, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20, 0x02, 0xad, 0x21,
    0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0xad,
    0x13, 0x00, 0x01, 0x0b, 0x19, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20,
    0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01,
    0x42, 0x01, 0x13, 0x00, 0x01, 0x0b, 0x18, 0x02, 0x01, 0x7e, 0x01, 0x63,
    0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00,
    0x20, 0x01, 0x20, 0x04, 0x14, 0x00, 0x0b, 0x20, 0x02, 0x01, 0x7e, 0x01,
    0x63, 0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20,
    0x00, 0x20, 0x01, 0x20, 0x04, 0xd0, 0x00, 0x20, 0x02, 0x1c, 0x01, 0x63,
    0x00, 0x14, 0x00, 0x0b, 0x18, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20,
    0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01,
    0xd2, 0x00, 0x14, 0x00, 0x0b, 0x18, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00,
    0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20,
    0x01, 0x20, 0x04, 0x15, 0x00, 0x0b, 0x20, 0x02, 0x01, 0x7e, 0x01, 0x63,
    0x00, 0x20, 0x02, 0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00,
    0x20, 0x01, 0x20, 0x04, 0xd0, 0x00, 0x20, 0x02, 0x1c, 0x01, 0x63, 0x00,
    0x15, 0x00, 0x0b, 0x18, 0x02, 0x01, 0x7e, 0x01, 0x63, 0x00, 0x20, 0x02,
    0xad, 0x21, 0x03, 0xd2, 0x00, 0x21, 0x04, 0x20, 0x00, 0x20, 0x01, 0xd2,
    0x00, 0x15, 0x00, 0x0b,
};

static unsigned char gcstartwasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x07, 0x02, 0x5e,
    0x78, 0x00, 0x60, 0x00, 0x00, 0x03, 0x02, 0x01, 0x01, 0x08, 0x01, 0x00,
    0x0a, 0x0a, 0x01, 0x08, 0x00, 0x41, 0x01, 0xfb, 0x07, 0x00, 0x1a, 0x0b,
};

static int hosttop(swashm_Call *call)
{
    swashm_Func *rec = *(swashm_Func **)call->user;
    swashm_Val   arg = i32v(12345);
    if (call->resumed) {
        EXPECT(call->slots[0] == swashm_externref(77));
        call->slots[0] = call->slots[1] + 1;
        return SWASHM_OK;
    }
    EXPECT(swashm_call(call->exec, rec, &arg, 1, 0, 0).status ==
           SWASHM_EXHAUSTED);
    return SWASHM_YIELDED;
}

static void test_hosttop(void)
{
    enum { FUNCS = 18, SIZES = 20 };
    static long long used[2][FUNCS][SIZES];
    swashm_Module *gm = LOAD(gcstartwasm);
    for (int gc = 0; gm && gc<2; gc++) {
        for (int debug = 0; debug < 2; debug++) {
            swashm_Module *m   = M16LOAD(hosttopwasm,
                                         debug ? SWASHM_LOAD_DEBUG : 0, 0);
            swashm_Arena   mem = heapregion(4<<20);
            swashm_Arena   reg = mem;
            swashm_Store  *s   = swashm_newstore(&reg, 0);
            swashm_Exec   *x   = s ? swashm_newexec(s, 0) : 0;
            swashm_Func   *rec = 0;
            EXPECT(m && x);
            if (!m || !x) {
                free(mem.beg);
                return;
            }
            if (gc) {
                EXPECT(!swashm_instantiate(x, gm, 0, 0).status);
            }
            swashm_Extern h = ext(SWASHM_EXTERN_FUNC, swashm_newfunc(
                s, swashm_importtype(s, m, 0), hosttop, &rec));
            swashm_Result r = swashm_instantiate(x, m, &h, 1);
            EXPECT(r.status == SWASHM_OK);
            swashm_Instance *inst = r.instance;
            rec = exportfunc(inst, "rec");
            for (int k = 0; k < SIZES; k++) {
                swashm_ExecConfig ec;
                memset(&ec, 0, sizeof(ec));
                ec.stack  = 512 + 8*k;
                ec.frames = 100;
                x = swashm_newexec(s, &ec);
                for (int i = 0; i < FUNCS; i++) {
                    swashm_Func *f       = swashm_exportat(inst, i+1).as.func;
                    swashm_Val   args[3] = {typed(SWASHM_EXTERNREF), i32v(k),
                                            i32v(1)};
                    swashm_Val   v       = i32v(0);
                    args[0].as.ref = swashm_externref(77);
                    swashm_setfuel(x, 1000);
                    r = swashm_call(x, f, args, 3, &v, 1);
                    EXPECT(r.status==SWASHM_YIELDED && r.resumable);
                    r = swashm_resume(x);
                    EXPECT(r.status==SWASHM_OK && v.as.i32==k+1);
                    swashm_abandon(x);
                    used[debug][i][k] = 1000 - swashm_fuel(x);
                }
            }
            free(mem.beg);
        }
        for (int i = 0; i < FUNCS; i++) {
            int same = 0;
            for (int k = 0; k < SIZES; k++) {
                same += used[0][i][k] == used[1][i][k];
            }
            EXPECT(same == SIZES);
            if (same != SIZES) {
                fprintf(stderr, "api: hosttop: function %d, gc %d: %lld, "
                        "for a debugger %lld\n", i, gc, used[0][i][0],
                        used[1][i][0]);
            }
        }
    }
}

// i32s and f32s in raw slots. Wasm made each from an i64 whose upper half
// isn't zero, by i32.wrap_i64, and nothing of that half may show where
// the host reads a whole slot: a host function's arguments, by any kind
// of call, and swashm_callraw's results, by any way out of a function.
// Nor does it change what the host reads as a value: globals, which
// another instance reads too, exceptions, GC objects, and a debugger's
// locals and operands. The other way, what the host gives has zeros
// above it too: raw arguments, and a negative i32 as a value. So has each
// negative i32 that Wasm makes where no unit test looks: constants, loads
// with a fused address or from memory 1, and grows that fail.
// hostslots.wat, where x and y are the i64 parameters, W a wrap, 3x x
// times 3 and F an f32 of the same bits:
//   (type $see (func (param i32 i64 i32 f32) (result i32)))
//   (type $s (struct (field i32) (field i8) (field f32)))
//   (type $a (array i32))
//   (import "env" "see" (func $see (type $see)))
//   (import "env" "again" (func $again (param i32) (result i32)))
//   (import "env" "i" (global $i (mut i32)))
//   (import "env" "f" (global $f (mut f32)))
//   (table $t 2 funcref) (elem (i32.const 0) $again $see)
//   (memory $m 1) (memory $n 1), both with "\80\80" at 2
//   (global $k i32 (i32.const -5))
//   (tag $e (export "e") (param i32 i64 f32))
//   "call" x y: $see of Wx, y, W3x and FWy, and so by call_indirect,
//   call_ref, return_call, return_call_indirect and return_call_ref
//   "end" x to "tail" x: Wx, or for "end3" W3x, by the way the name says:
//   the branches go to the function's label, as does a clause of
//   "try_table"; a reference follows if the branch carries one
//   "several" x: Wx, x, FWx and W3x
//   "again" x y, "tail-again" x y: $again of Wx through the table at Wy
//   "views" x y: local 2 is Wx, local 3 FWy, and W3x is on the stack
//   while $again of Wx runs
//   "pass" i f, an i32 and an f32: $see of i, 0, i and f
//   "set" x y: $i is Wx and $f FWy; "get": $see of $i, 0, $i and $f
//   "throw" x y: $e of Wx, y and FWy; "catch" e: throws e, then calls
//   $see of its values, with a 7 after the second
//   "struct" x: a $s of Wx, Wx and FWx; "array" x y: an $a of Wy Wx's
//   "signed" i, an i32 1: -5; $k; i32.load8_s and i32.load16_s at 2, of
//   $m at i + 1, of $m at i << 1, and of $n at i and an offset of 1; a
//   memory.grow of 1,000 pages; and a table.grow of 1,000,000 elements
static unsigned char hostslotswasm[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x78, 0x13, 0x60,
    0x04, 0x7f, 0x7e, 0x7f, 0x7d, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x01, 0x7f,
    0x5f, 0x03, 0x7f, 0x00, 0x78, 0x00, 0x7d, 0x00, 0x5e, 0x7f, 0x00, 0x60,
    0x03, 0x7f, 0x7e, 0x7d, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x02, 0x7e,
    0x7e, 0x01, 0x7f, 0x60, 0x01, 0x7e, 0x01, 0x7f, 0x60, 0x01, 0x7e, 0x02,
    0x7f, 0x64, 0x6c, 0x60, 0x01, 0x7e, 0x02, 0x7f, 0x6e, 0x60, 0x01, 0x7e,
    0x04, 0x7f, 0x7e, 0x7d, 0x7f, 0x60, 0x02, 0x7f, 0x7d, 0x01, 0x7f, 0x60,
    0x02, 0x7e, 0x7e, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x01, 0x69, 0x01,
    0x7f, 0x60, 0x00, 0x03, 0x7f, 0x7e, 0x7d, 0x60, 0x01, 0x7e, 0x01, 0x64,
    0x02, 0x60, 0x02, 0x7e, 0x7e, 0x01, 0x64, 0x03, 0x60, 0x01, 0x7f, 0x0a,
    0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x7f, 0x02, 0x29,
    0x04, 0x03, 0x65, 0x6e, 0x76, 0x03, 0x73, 0x65, 0x65, 0x00, 0x00, 0x03,
    0x65, 0x6e, 0x76, 0x05, 0x61, 0x67, 0x61, 0x69, 0x6e, 0x00, 0x01, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x69, 0x03, 0x7f, 0x01, 0x03, 0x65, 0x6e, 0x76,
    0x01, 0x66, 0x03, 0x7d, 0x01, 0x03, 0x25, 0x24, 0x06, 0x06, 0x06, 0x06,
    0x06, 0x06, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x08, 0x08, 0x09,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x0a, 0x06, 0x06, 0x06,
    0x0b, 0x0c, 0x0d, 0x0c, 0x0e, 0x10, 0x11, 0x12, 0x04, 0x04, 0x01, 0x70,
    0x00, 0x02, 0x05, 0x05, 0x02, 0x00, 0x01, 0x00, 0x01, 0x0d, 0x05, 0x02,
    0x00, 0x04, 0x00, 0x05, 0x06, 0x06, 0x01, 0x7f, 0x00, 0x41, 0x7b, 0x0b,
    0x07, 0xf0, 0x02, 0x25, 0x01, 0x65, 0x04, 0x00, 0x04, 0x63, 0x61, 0x6c,
    0x6c, 0x00, 0x02, 0x0d, 0x63, 0x61, 0x6c, 0x6c, 0x5f, 0x69, 0x6e, 0x64,
    0x69, 0x72, 0x65, 0x63, 0x74, 0x00, 0x03, 0x08, 0x63, 0x61, 0x6c, 0x6c,
    0x5f, 0x72, 0x65, 0x66, 0x00, 0x04, 0x0b, 0x72, 0x65, 0x74, 0x75, 0x72,
    0x6e, 0x5f, 0x63, 0x61, 0x6c, 0x6c, 0x00, 0x05, 0x14, 0x72, 0x65, 0x74,
    0x75, 0x72, 0x6e, 0x5f, 0x63, 0x61, 0x6c, 0x6c, 0x5f, 0x69, 0x6e, 0x64,
    0x69, 0x72, 0x65, 0x63, 0x74, 0x00, 0x06, 0x0f, 0x72, 0x65, 0x74, 0x75,
    0x72, 0x6e, 0x5f, 0x63, 0x61, 0x6c, 0x6c, 0x5f, 0x72, 0x65, 0x66, 0x00,
    0x07, 0x03, 0x65, 0x6e, 0x64, 0x00, 0x08, 0x04, 0x65, 0x6e, 0x64, 0x33,
    0x00, 0x09, 0x06, 0x72, 0x65, 0x74, 0x75, 0x72, 0x6e, 0x00, 0x0a, 0x02,
    0x62, 0x72, 0x00, 0x0b, 0x05, 0x62, 0x72, 0x5f, 0x69, 0x66, 0x00, 0x0c,
    0x08, 0x62, 0x72, 0x5f, 0x74, 0x61, 0x62, 0x6c, 0x65, 0x00, 0x0d, 0x0a,
    0x62, 0x72, 0x5f, 0x6f, 0x6e, 0x5f, 0x6e, 0x75, 0x6c, 0x6c, 0x00, 0x0e,
    0x0e, 0x62, 0x72, 0x5f, 0x6f, 0x6e, 0x5f, 0x6e, 0x6f, 0x6e, 0x5f, 0x6e,
    0x75, 0x6c, 0x6c, 0x00, 0x0f, 0x0a, 0x62, 0x72, 0x5f, 0x6f, 0x6e, 0x5f,
    0x63, 0x61, 0x73, 0x74, 0x00, 0x10, 0x0f, 0x62, 0x72, 0x5f, 0x6f, 0x6e,
    0x5f, 0x63, 0x61, 0x73, 0x74, 0x5f, 0x66, 0x61, 0x69, 0x6c, 0x00, 0x11,
    0x09, 0x74, 0x72, 0x79, 0x5f, 0x74, 0x61, 0x62, 0x6c, 0x65, 0x00, 0x12,
    0x05, 0x62, 0x6c, 0x6f, 0x63, 0x6b, 0x00, 0x13, 0x02, 0x69, 0x66, 0x00,
    0x14, 0x06, 0x73, 0x65, 0x6c, 0x65, 0x63, 0x74, 0x00, 0x15, 0x05, 0x6c,
    0x6f, 0x63, 0x61, 0x6c, 0x00, 0x16, 0x06, 0x67, 0x6c, 0x6f, 0x62, 0x61,
    0x6c, 0x00, 0x17, 0x06, 0x63, 0x61, 0x6c, 0x6c, 0x65, 0x65, 0x00, 0x18,
    0x04, 0x74, 0x61, 0x69, 0x6c, 0x00, 0x19, 0x07, 0x73, 0x65, 0x76, 0x65,
    0x72, 0x61, 0x6c, 0x00, 0x1a, 0x05, 0x61, 0x67, 0x61, 0x69, 0x6e, 0x00,
    0x1b, 0x0a, 0x74, 0x61, 0x69, 0x6c, 0x2d, 0x61, 0x67, 0x61, 0x69, 0x6e,
    0x00, 0x1c, 0x05, 0x76, 0x69, 0x65, 0x77, 0x73, 0x00, 0x1d, 0x04, 0x70,
    0x61, 0x73, 0x73, 0x00, 0x1e, 0x03, 0x73, 0x65, 0x74, 0x00, 0x1f, 0x03,
    0x67, 0x65, 0x74, 0x00, 0x20, 0x05, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00,
    0x21, 0x05, 0x63, 0x61, 0x74, 0x63, 0x68, 0x00, 0x22, 0x06, 0x73, 0x74,
    0x72, 0x75, 0x63, 0x74, 0x00, 0x23, 0x05, 0x61, 0x72, 0x72, 0x61, 0x79,
    0x00, 0x24, 0x06, 0x73, 0x69, 0x67, 0x6e, 0x65, 0x64, 0x00, 0x25, 0x09,
    0x08, 0x01, 0x00, 0x41, 0x00, 0x0b, 0x02, 0x01, 0x00, 0x0a, 0xbf, 0x04,
    0x24, 0x13, 0x00, 0x20, 0x00, 0xa7, 0x20, 0x01, 0x20, 0x00, 0x42, 0x03,
    0x7e, 0xa7, 0x20, 0x01, 0xa7, 0xbe, 0x10, 0x00, 0x0b, 0x16, 0x00, 0x20,
    0x00, 0xa7, 0x20, 0x01, 0x20, 0x00, 0x42, 0x03, 0x7e, 0xa7, 0x20, 0x01,
    0xa7, 0xbe, 0x41, 0x01, 0x11, 0x00, 0x00, 0x0b, 0x15, 0x00, 0x20, 0x00,
    0xa7, 0x20, 0x01, 0x20, 0x00, 0x42, 0x03, 0x7e, 0xa7, 0x20, 0x01, 0xa7,
    0xbe, 0xd2, 0x00, 0x14, 0x00, 0x0b, 0x13, 0x00, 0x20, 0x00, 0xa7, 0x20,
    0x01, 0x20, 0x00, 0x42, 0x03, 0x7e, 0xa7, 0x20, 0x01, 0xa7, 0xbe, 0x12,
    0x00, 0x0b, 0x16, 0x00, 0x20, 0x00, 0xa7, 0x20, 0x01, 0x20, 0x00, 0x42,
    0x03, 0x7e, 0xa7, 0x20, 0x01, 0xa7, 0xbe, 0x41, 0x01, 0x13, 0x00, 0x00,
    0x0b, 0x15, 0x00, 0x20, 0x00, 0xa7, 0x20, 0x01, 0x20, 0x00, 0x42, 0x03,
    0x7e, 0xa7, 0x20, 0x01, 0xa7, 0xbe, 0xd2, 0x00, 0x15, 0x00, 0x0b, 0x05,
    0x00, 0x20, 0x00, 0xa7, 0x0b, 0x08, 0x00, 0x20, 0x00, 0x42, 0x03, 0x7e,
    0xa7, 0x0b, 0x06, 0x00, 0x20, 0x00, 0xa7, 0x0f, 0x0b, 0x07, 0x00, 0x20,
    0x00, 0xa7, 0x0c, 0x00, 0x0b, 0x09, 0x00, 0x20, 0x00, 0xa7, 0x41, 0x01,
    0x0d, 0x00, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0xa7, 0x41, 0x00, 0x0e, 0x01,
    0x00, 0x00, 0x0b, 0x0a, 0x00, 0x20, 0x00, 0xa7, 0xd0, 0x02, 0xd5, 0x00,
    0x00, 0x0b, 0x0c, 0x00, 0x20, 0x00, 0xa7, 0x41, 0x07, 0xfb, 0x1c, 0xd6,
    0x00, 0x00, 0x0b, 0x10, 0x00, 0x20, 0x00, 0xa7, 0x41, 0x07, 0xfb, 0x1c,
    0xfb, 0x18, 0x01, 0x00, 0x6e, 0x6c, 0x00, 0x0b, 0x10, 0x00, 0x20, 0x00,
    0xa7, 0x41, 0x07, 0xfb, 0x1c, 0xfb, 0x19, 0x01, 0x00, 0x6e, 0x6b, 0x00,
    0x0b, 0x0f, 0x00, 0x1f, 0x40, 0x01, 0x00, 0x01, 0x00, 0x20, 0x00, 0xa7,
    0x08, 0x01, 0x0b, 0x00, 0x0b, 0x08, 0x00, 0x02, 0x7f, 0x20, 0x00, 0xa7,
    0x0b, 0x0b, 0x0e, 0x00, 0x20, 0x00, 0x50, 0x04, 0x7f, 0x41, 0x01, 0x05,
    0x20, 0x00, 0xa7, 0x0b, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0xa7, 0x41, 0x01,
    0x20, 0x00, 0xa7, 0x1b, 0x0b, 0x0b, 0x01, 0x01, 0x7f, 0x20, 0x00, 0xa7,
    0x21, 0x01, 0x20, 0x01, 0x0b, 0x09, 0x00, 0x20, 0x00, 0xa7, 0x24, 0x00,
    0x23, 0x00, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x10, 0x08, 0x0b, 0x06, 0x00,
    0x20, 0x00, 0x12, 0x08, 0x0b, 0x11, 0x00, 0x20, 0x00, 0xa7, 0x20, 0x00,
    0x20, 0x00, 0xa7, 0xbe, 0x20, 0x00, 0x42, 0x03, 0x7e, 0xa7, 0x0b, 0x0b,
    0x00, 0x20, 0x00, 0xa7, 0x20, 0x01, 0xa7, 0x11, 0x01, 0x00, 0x0b, 0x0b,
    0x00, 0x20, 0x00, 0xa7, 0x20, 0x01, 0xa7, 0x13, 0x01, 0x00, 0x0b, 0x1d,
    0x02, 0x01, 0x7f, 0x01, 0x7d, 0x20, 0x00, 0xa7, 0x21, 0x02, 0x20, 0x01,
    0xa7, 0xbe, 0x21, 0x03, 0x20, 0x00, 0x42, 0x03, 0x7e, 0xa7, 0x20, 0x00,
    0xa7, 0x10, 0x01, 0x1a, 0x0b, 0x0c, 0x00, 0x20, 0x00, 0x42, 0x00, 0x20,
    0x00, 0x20, 0x01, 0x10, 0x00, 0x0b, 0x0d, 0x00, 0x20, 0x00, 0xa7, 0x24,
    0x00, 0x20, 0x01, 0xa7, 0xbe, 0x24, 0x01, 0x0b, 0x0c, 0x00, 0x23, 0x00,
    0x42, 0x00, 0x23, 0x00, 0x23, 0x01, 0x10, 0x00, 0x0b, 0x0d, 0x00, 0x20,
    0x00, 0xa7, 0x20, 0x01, 0x20, 0x01, 0xa7, 0xbe, 0x08, 0x00, 0x0b, 0x1a,
    0x01, 0x01, 0x7d, 0x02, 0x0f, 0x1f, 0x40, 0x01, 0x00, 0x00, 0x00, 0x20,
    0x00, 0x0a, 0x0b, 0x00, 0x0b, 0x21, 0x01, 0x41, 0x07, 0x20, 0x01, 0x10,
    0x00, 0x0b, 0x0f, 0x00, 0x20, 0x00, 0xa7, 0x20, 0x00, 0xa7, 0x20, 0x00,
    0xa7, 0xbe, 0xfb, 0x00, 0x02, 0x0b, 0x0b, 0x00, 0x20, 0x00, 0xa7, 0x20,
    0x01, 0xa7, 0xfb, 0x06, 0x03, 0x0b, 0x40, 0x00, 0x41, 0x7b, 0x23, 0x02,
    0x20, 0x00, 0x41, 0x01, 0x6a, 0x2c, 0x00, 0x00, 0x20, 0x00, 0x41, 0x01,
    0x6a, 0x2e, 0x01, 0x00, 0x20, 0x00, 0x41, 0x01, 0x74, 0x2c, 0x00, 0x00,
    0x20, 0x00, 0x41, 0x01, 0x74, 0x2e, 0x01, 0x00, 0x20, 0x00, 0x2c, 0x40,
    0x01, 0x01, 0x20, 0x00, 0x2e, 0x41, 0x01, 0x01, 0x41, 0xe8, 0x07, 0x40,
    0x00, 0xd0, 0x70, 0x41, 0xc0, 0x84, 0x3d, 0xfc, 0x0f, 0x00, 0x0b, 0x0b,
    0x10, 0x02, 0x00, 0x41, 0x02, 0x0b, 0x02, 0x80, 0x80, 0x02, 0x01, 0x41,
    0x02, 0x0b, 0x02, 0x80, 0x80,
};

#define SLOTJUNK    0x9e3779b600000000ull   // above results: ignored
#define SLOTLOW(v)  ((v) & 0xffffffffull)

static unsigned long long slotseen[4];      // the last call's, whole
static int                slotresumed;

static int slotsee(swashm_Call *call)
{
    memcpy(slotseen, call->slots, sizeof(slotseen));
    call->slots[0] = SLOTJUNK | SLOTLOW(call->slots[2]);
    return SWASHM_OK;
}

// Yields, and when called again returns its argument plus one.
static int slotagain(swashm_Call *call)
{
    slotseen[0] = call->slots[0];
    slotresumed = call->resumed;
    if (!call->resumed) {
        return SWASHM_YIELDED;
    }
    call->slots[0] = SLOTJUNK | SLOTLOW(call->slots[0] + 1);
    return SWASHM_OK;
}

// Did the last $see get i, y, j and the bits f, with zeros above?
static int slotsaw(unsigned long long i, unsigned long long y,
                   unsigned long long j, unsigned long long f)
{
    return slotseen[0]==SLOTLOW(i) && slotseen[1]==y &&
           slotseen[2]==SLOTLOW(j) && slotseen[3]==SLOTLOW(f);
}

static swashm_Result slotcall(swashm_Exec *x, swashm_Instance *inst,
                              char const *name, unsigned long long *slots)
{
    memset(slotseen, 0xff, sizeof(slotseen));
    swashm_Result r = swashm_callraw(x, exportfunc(inst, name), slots, 4);
    EXPECT(r.status==SWASHM_OK || r.status==SWASHM_YIELDED ||
           r.status==SWASHM_EXCEPTION);
    return r;
}

// Instantiate hostslots.wat in s with the shared globals.
static swashm_Instance *slotinst(swashm_Exec *x, swashm_Store *s,
                                 swashm_Module *m, swashm_Global *gi,
                                 swashm_Global *gf)
{
    swashm_Type     i32 = SWASHM_I32;
    swashm_Type     see[4] = {
        SWASHM_I32, SWASHM_I64, SWASHM_I32, SWASHM_F32,
    };
    swashm_FuncType *ts = swashm_newfunctype(s, see, 4, &i32, 1);
    swashm_FuncType *ta = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_Extern imports[4] = {
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, ts, slotsee, 0)),
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, ta, slotagain, 0)),
        ext(SWASHM_EXTERN_GLOBAL, gi),
        ext(SWASHM_EXTERN_GLOBAL, gf),
    };
    swashm_Result r = swashm_instantiate(x, m, imports, 4);
    EXPECT(r.status == SWASHM_OK);
    return r.instance;
}

static void test_hostslots(void)
{
    static char const *calls[] = {
        "call", "call_indirect", "call_ref",
        "return_call", "return_call_indirect", "return_call_ref",
    };
    static struct {
        char const *name;
        unsigned    times;
        int         nresults;
    } ways[] = {
        {"end",        1, 1}, {"end3",            3, 1},
        {"return",     1, 1}, {"br",              1, 1},
        {"br_if",      1, 1}, {"br_table",        1, 1},
        {"br_on_null", 1, 1}, {"br_on_non_null",  1, 2},
        {"br_on_cast", 1, 2}, {"br_on_cast_fail", 1, 2},
        {"try_table",  1, 1}, {"block",           1, 1},
        {"if",         1, 1}, {"select",          1, 1},
        {"local",      1, 1}, {"global",          1, 1},
        {"callee",     1, 1}, {"tail",            1, 1},
    };
    static unsigned long long values[][2] = {   // x and y
        {0x9e3779b600000005ull, 0x7f4a7c153fc00000ull},
        {0x7f4a7c15ffffffffull, 0x9e3779b6bfc00000ull},
        {0x0000000180000001ull, 0x8000000000000001ull},
    };

    M16Bytes       mem = m16bytes(4<<20);
    swashm_Arena   r   = {(char *)mem.data, (char *)mem.data + mem.cap};
    swashm_Module *m   = LOAD(hostslotswasm);
    swashm_Store  *s   = swashm_newstore(&r, 0);
    swashm_Exec   *x   = s ? swashm_newexec(s, 0) : 0;
    EXPECT(m && x);
    if (!m || !x) {
        free(mem.data);
        return;
    }
    swashm_ExternType t = limits(SWASHM_EXTERN_GLOBAL, SWASHM_I32, 0, 0,
                                 SWASHM_MUTABLE);
    swashm_Global *gi = swashm_newglobal(s, &t, i32v(0));
    t.type = SWASHM_F32;
    swashm_Global *gf = swashm_newglobal(s, &t, typed(SWASHM_F32));
    swashm_Instance *inst  = slotinst(x, s, m, gi, gf);
    swashm_Instance *other = slotinst(x, s, m, gi, gf);
    for (int i = 0; inst && other && i < (int)COUNT(values); i++) {
        unsigned long long vx = values[i][0];
        unsigned long long vy = values[i][1];
        unsigned long long slots[4];
        swashm_Val         v[3];
        swashm_Result      res;

        // Arguments, and a host function's result passed on
        for (int k = 0; k < (int)COUNT(calls); k++) {
            slots[0] = vx;
            slots[1] = vy;
            slotcall(x, inst, calls[k], slots);
            int ok = slotsaw(vx, vy, 3*vx, vy) && slots[0]==SLOTLOW(3*vx);
            EXPECT(ok);
            if (!ok) {
                fprintf(stderr, "api: hostslots: %s\n", calls[k]);
            }
        }

        // Results, raw and as values
        for (int k = 0; k < (int)COUNT(ways); k++) {
            slots[0] = vx;
            slotcall(x, inst, ways[k].name, slots);
            int ok = slots[0] == SLOTLOW(vx*ways[k].times);
            v[0] = typed(SWASHM_I64);
            v[0].as.i64 = (long long)vx;
            res = swashm_call(x, exportfunc(inst, ways[k].name), v, 1, v+1,
                              ways[k].nresults);
            ok &= res.status==SWASHM_OK && v[1].type==SWASHM_I32 &&
                  (unsigned)v[1].as.i32==SLOTLOW(vx*ways[k].times);
            EXPECT(ok);
            if (!ok) {
                fprintf(stderr, "api: hostslots: %s\n", ways[k].name);
            }
        }
        slots[0] = vx;
        slotcall(x, inst, "several", slots);
        EXPECT(slots[0]==SLOTLOW(vx) && slots[1]==vx);
        EXPECT(slots[2]==SLOTLOW(vx) && slots[3]==SLOTLOW(3*vx));

        // A stop in the host function: the rerun finds the callee by the
        // same index, so it is told that it was resumed, and the results
        // are swashm_resume's to write
        for (int tail = 0; tail < 2; tail++) {
            slots[0] = vx;
            slots[1] = SLOTJUNK;
            res = slotcall(x, inst, tail ? "tail-again" : "again", slots);
            EXPECT(res.status==SWASHM_YIELDED && !slotresumed);
            EXPECT(slotseen[0] == SLOTLOW(vx));
            res = swashm_resume(x);
            EXPECT(res.status==SWASHM_OK && slotresumed);
            EXPECT(slotseen[0] == SLOTLOW(vx));
            EXPECT(slots[0] == SLOTLOW(vx + 1));
        }

        // Globals: as values, and whole in another instance
        slots[0] = vx;
        slots[1] = vy;
        slotcall(x, inst, "set", slots);
        EXPECT((unsigned)swashm_globalget(gi).as.i32 == SLOTLOW(vx));
        EXPECT(swashm_globalget(gf).as.f32 == SLOTLOW(vy));
        slotcall(x, other, "get", slots);
        EXPECT(slotsaw(vx, 0, vx, vy));

        // An exception: its values, and whole where Wasm catches it
        slots[0] = vx;
        slots[1] = vy;
        res = slotcall(x, inst, "throw", slots);
        EXPECT(res.status==SWASHM_EXCEPTION &&
               swashm_exnargs(s, res.exn, v, 3)==3);
        EXPECT((unsigned)v[0].as.i32==SLOTLOW(vx) &&
               (unsigned long long)v[1].as.i64==vy &&
               v[2].as.f32==SLOTLOW(vy));
        slots[0] = res.exn;
        slotcall(x, inst, "catch", slots);
        EXPECT(slotsaw(vx, vy, 7, vy));

        // GC objects' fields, elements and length
        slots[0] = vx;
        slotcall(x, inst, "struct", slots);
        EXPECT((unsigned)swashm_gcget(s, slots[0], 0).as.i32==SLOTLOW(vx));
        EXPECT((unsigned)swashm_gcget(s, slots[0], 1).as.i32==(vx & 0xff));
        EXPECT(swashm_gcget(s, slots[0], 2).as.f32 == SLOTLOW(vx));
        slots[0] = vx;
        slots[1] = SLOTJUNK | 3;
        slotcall(x, inst, "array", slots);
        swashm_ArrayView a = swashm_arrayview(s, slots[0]);
        EXPECT(a.len==3 && a.size==4);
        for (int k = 0; k<a.len && k<3; k++) {
            unsigned e;
            memcpy(&e, (char *)a.data + 4*k, 4);
            EXPECT(e == SLOTLOW(vx));
        }
    }

    // What the host gives: raw arguments, whose upper bits are ignored,
    // then values: arguments, a global's, an exception's
    if (inst && other) {
        unsigned long long slots[4] = {
            SLOTJUNK | 5, SLOTJUNK | 0x3fc00000, 0, 0,
        };
        slotcall(x, inst, "pass", slots);
        EXPECT(slotsaw(5, 0, 5, 0x3fc00000) && slots[0]==5);

        swashm_Val v[3] = {i32v(-1), typed(SWASHM_F32), i32v(0)};
        v[1].as.f32 = 0xbfc00000;
        swashm_Result res = swashm_call(x, exportfunc(inst, "pass"), v, 2,
                                        v+2, 1);
        EXPECT(res.status==SWASHM_OK && v[2].as.i32==-1);
        EXPECT(slotsaw(0xffffffff, 0, 0xffffffff, 0xbfc00000));
        EXPECT(swashm_globalset(gi, v[0]) == SWASHM_OK);
        EXPECT(swashm_globalset(gf, v[1]) == SWASHM_OK);
        slotcall(x, other, "get", slots);
        EXPECT(slotsaw(0xffffffff, 0, 0xffffffff, 0xbfc00000));
        v[2]        = v[1];
        v[1]        = typed(SWASHM_I64);
        v[1].as.i64 = -2;
        slots[0] = swashm_newexn(s, swashm_export(inst, S("e")).as.tag, v, 3);
        EXPECT(slots[0]);
        slotcall(x, inst, "catch", slots);
        EXPECT(slotsaw(0xffffffff, ~1ull, 7, 0xbfc00000));
    }

    // Signs that must not reach the upper half. The region has no room
    // for either grow
    if (inst) {
        static unsigned want[10] = {
            0xfffffffb, 0xfffffffb, 0xffffff80, 0xffff8080, 0xffffff80,
            0xffff8080, 0xffffff80, 0xffff8080, 0xffffffff, 0xffffffff,
        };
        unsigned long long slots[COUNT(want)] = {1};
        swashm_Result      res = swashm_callraw(x, exportfunc(inst, "signed"),
                                                slots, (int)COUNT(want));
        EXPECT(res.status == SWASHM_OK);
        for (int k = 0; k < (int)COUNT(want); k++) {
            EXPECT(slots[k] == want[k]);
        }
    }

    // A debug load's locals and operand stack, in a caller that waits
    m = m16load(hostslotswasm, COUNT(hostslotswasm), SWASHM_LOAD_DEBUG, 0);
    inst = m ? slotinst(x, s, m, gi, gf) : 0;
    if (inst) {
        swashm_Arena scratch = {
            m16scratch, m16scratch + sizeof(m16scratch),
        };
        swashm_Val         v[4];
        unsigned long long slots[4] = {values[0][0], values[0][1], 0, 0};
        swashm_Result      res = slotcall(x, inst, "views", slots);
        EXPECT(res.status == SWASHM_YIELDED);
        EXPECT(swashm_debuglocals(x, 1, v, 4) == 4);
        EXPECT(v[2].type==SWASHM_I32 && v[2].as.i32==5);
        EXPECT(v[3].type==SWASHM_F32 && v[3].as.f32==0x3fc00000);
        EXPECT(swashm_debugstack(x, 1, v, 4, scratch) == 1);
        EXPECT(v[0].type==SWASHM_I32 && v[0].as.i32==15);
        res = swashm_resume(x);
        EXPECT(res.status==SWASHM_OK && slots[0]==15);
    }
    free(mem.data);
}

// swashm_gcbytes counts the store's list of the host's roots, which
// doubles as it grows: n roots, each of an object of its own, fit a
// region of exactly the bounds' sum. With a cage hook that list alone is
// in the region, for 32 bytes a root. rooted.wat:
//   (type $s (struct (field i32)))
//   "make" v: a new $s of v
//   "churn" n: n more, each dropped at once
static void test_gcroots(void)
{
    static unsigned char wasm[] = {
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0f, 0x03,
        0x5f, 0x01, 0x7f, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x64, 0x00, 0x60,
        0x01, 0x7f, 0x00, 0x03, 0x03, 0x02, 0x01, 0x02, 0x07, 0x10, 0x02,
        0x04, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x00, 0x05, 0x63, 0x68, 0x75,
        0x72, 0x6e, 0x00, 0x01, 0x0a, 0x1e, 0x02, 0x07, 0x00, 0x20, 0x00,
        0xfb, 0x00, 0x00, 0x0b, 0x14, 0x00, 0x03, 0x40, 0x20, 0x00, 0xfb,
        0x00, 0x00, 0x1a, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d,
        0x00, 0x0b, 0x0b,
    };
    static int const counts[] = {10000, 1000000};
    if (swashm_gcbytes(0, 0, 0) <= 0) {
        return;
    }
    swashm_Module *m = LOAD(wasm);
    if (!m) {
        return;
    }
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<12;
    xc.frames = 16;
    for (int i = 0; i < 2*(int)COUNT(counts); i++) {
        int           n    = counts[i/2];
        int           hook = i%2;
        swashm_Size   heap = swashm_gcbytes(8*(n + 1), 0, n + 1);
        swashm_Config c;
        memset(&c, 0, sizeof(c));
        c.gcmax      = 64<<20;
        c.gcalloc    = hook ? m13hook : 0;
        c.gcallocctx = &m13hookfrees;
        m13hooklimit = 0;
        swashm_Size   len  = swashm_storebytes() + swashm_execbytes(&xc, &c) +
                             swashm_instancebytes(m, &c) +
                             (hook ? 32*(swashm_Size)n : heap);
        swashm_Arena  mem  = heapregion(len);
        int          *root = (int *)malloc((size_t)n*sizeof(*root));
        swashm_Arena  r    = mem;
        swashm_Store *s    = swashm_newstore(&r, &c);
        swashm_Exec  *x    = s ? swashm_newexec(s, &xc) : 0;
        EXPECT(root && x);
        if (!root || !x) {
            return;
        }
        swashm_Result res = swashm_instantiate(x, m, 0, 0);
        EXPECT(res.status == SWASHM_OK);
        swashm_Func *make  = exportfunc(res.instance, "make");
        swashm_Func *churn = exportfunc(res.instance, "churn");
        int k = 0;
        for (; k < n; k++) {
            swashm_Val v = i32v(k);
            swashm_Val o;
            res     = swashm_call(x, make, &v, 1, &o, 1);
            root[k] = res.status ? 0 : swashm_root(s, o.as.ref);
            if (!root[k]) {
                break;
            }
        }
        EXPECT(k == n);
        if (k != n) {
            fprintf(stderr, "api: gcroots: root %d of %d failed, hook %d\n",
                    k, n, hook);
        } else {
            swashm_Val v = i32v(3*n);
            res = swashm_call(x, churn, &v, 1, 0, 0);
            EXPECT(res.status == SWASHM_OK);
            int wrong = 0;
            for (k = 0; k < n; k++) {
                v = swashm_gcget(s, swashm_rootget(s, root[k]), 0);
                wrong += v.type!=SWASHM_I32 || v.as.i32!=k;
            }
            EXPECT(!wrong);
            EXPECT(!hook || m13committed<=heap+(1<<16));
        }
        swashm_release(s);
        free(root);
        free(mem.beg);
    }
}

// Every index, offset and count that a host may pass, in an argument, a
// signature or a config, at the ends of its type, where a sum with it
// overflows, which Debug builds trap: no index there names anything, and
// the largest count is refused or takes all there is
static swashm_Size const endsizes[] = {
    PTRDIFF_MIN, PTRDIFF_MIN+1, -1, PTRDIFF_MAX-1, PTRDIFF_MAX,
};
static int const endints[] = {INT_MIN, INT_MIN+1, -1, INT_MAX-1, INT_MAX};

// The views of an exec in its hook, or suspended: two frames, the first
// with a local and an operand
static void endviews(swashm_Exec *x)
{
    swashm_Arena      sc = {m16scratch, m16scratch + sizeof(m16scratch)};
    swashm_DebugFrame fr[2];
    swashm_Val        v[4];
    for (int i = 0; i < (int)COUNT(endsizes); i++) {
        swashm_Size far = endsizes[i];
        EXPECT(swashm_debuglocals(x, far, v, 4) == -1);
        EXPECT(swashm_debugstack(x, far, v, 4, sc) == -1);
        EXPECT(swashm_debugframes(x, fr, far) == (far<0 ? 0 : 2));
        EXPECT(swashm_debuglocals(x, 0, v, far) == (far<0 ? -1 : 1));
        EXPECT(swashm_debuglocals(x, 1, v, far) == (far<0 ? -1 : 1));
        EXPECT(swashm_debugstack(x, 0, v, far, sc) == (far<0 ? -1 : 1));
        EXPECT(swashm_debugpayload(x, v, far) == -1);
    }
}

static int endthrows;           // THROW events, each with two values

static int endhook(void *ctx, swashm_DebugEvent *e)
{
    (void)ctx;
    if (e->event == SWASHM_EV_THROW) {
        endthrows++;
        for (int i = 0; i < (int)COUNT(endsizes); i++) {
            swashm_Size far = endsizes[i];
            swashm_Val  v[2];
            EXPECT(swashm_debugpayload(e->exec, v, far) == (far<0 ? -1 : 2));
        }
        return SWASHM_DEBUG_CONTINUE;
    }
    EXPECT(e->event == SWASHM_EV_BREAK);
    endviews(e->exec);
    return SWASHM_DEBUG_SUSPEND;
}

static void test_ends(void)
{
    swashm_Module *m  = M16LOAD(m14wasm, SWASHM_LOAD_DEBUG, 0);
    swashm_Module *tm = M16LOAD(m16typeswasm, SWASHM_LOAD_CUSTOM, 0);
    swashm_Arena   mem = heapregion(4<<20);
    swashm_Arena   r   = mem;
    swashm_Store  *s   = swashm_newstore(&r, 0);
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 64;
    swashm_Exec *x = swashm_newexec(s, &xc);
    EXPECT(m && tm && x);
    if (!m || !tm || !x) {
        return;
    }
    swashm_Extern imp[2] = {
        ext(SWASHM_EXTERN_FUNC,
            swashm_newfunc(s, swashm_importtype(s, m, 0), nop, 0)),
        ext(SWASHM_EXTERN_FUNC,
            swashm_newfunc(s, swashm_importtype(s, m, 1), nop, 0)),
    };
    swashm_Instance *inst = swashm_instantiate(x, m, imp, 2).instance;
    swashm_Instance *ti   = swashm_instantiate(x, tm, 0, 0).instance;
    EXPECT(inst && ti);
    if (!inst || !ti) {
        return;
    }

    // Suspended in "inner", called by "outer", after its first operand
    swashm_Val arg = i32v(4);
    swashm_Val out[2];
    swashm_debughook(x, endhook, 0);
    EXPECT(swashm_debugmark(inst, 0x10f, SWASHM_MARK_BREAK) == 0);
    swashm_Result res = swashm_call(x, exportfunc(inst, "outer"), &arg, 1,
                                    out, 1);
    EXPECT(res.status==SWASHM_DEBUGSTOP && res.resumable);
    endviews(x);
    swashm_Frame bt[2];
    EXPECT(swashm_backtrace(x, bt, PTRDIFF_MAX) == 2);
    EXPECT(swashm_backtrace(x, bt, PTRDIFF_MIN) == 0);
    swashm_abandon(x);
    endthrows = 0;
    res = swashm_call(x, exportfunc(inst, "thrower"), &arg, 1, 0, 0);
    EXPECT(res.status==SWASHM_EXCEPTION && endthrows==1);
    swashm_Tag *tag = swashm_exntag(s, res.exn);
    swashm_debughook(x, 0, 0);

    // A struct of 14 fields, another that holds arrays, and a root
    arg = typed(SWASHM_EXTERNREF);
    res = swashm_call(x, exportfunc(ti, "mk"), &arg, 1, out, 2);
    EXPECT(res.status == SWASHM_OK);
    unsigned long long obj   = out[0].as.ref;
    unsigned long long array = swashm_gcget(s, out[1].as.ref, 0).as.ref;
    unsigned long long exn   = swashm_gcget(s, obj, 13).as.ref;
    EXPECT(swashm_gckind(s, array)==SWASHM_GC_ARRAY && swashm_exntag(s, exn));
    int           root = swashm_root(s, obj);
    swashm_Type   st   = swashm_storetype(s, tm, 0, 0);
    swashm_Type   at   = swashm_storetype(s, tm, 1, 0);
    swashm_Call   call;
    memset(&call, 0, sizeof(call));
    call.exec = x;

    swashm_Type       any = SWASHM_ANYREF;
    swashm_ExternType tt  = limits(SWASHM_EXTERN_TABLE, any, 1, 0, 0);
    swashm_ExternType mt  = limits(SWASHM_EXTERN_MEMORY, 0, 1, 0, 0);
    swashm_Table     *tab = swashm_newtable(s, &tt, typed(any));
    swashm_Memory    *mm  = swashm_newmemory(s, &mt);
    EXPECT(tab && mm);

    swashm_Type       i32 = SWASHM_I32;
    swashm_ExternType ft  = limits(SWASHM_EXTERN_FUNC, 0, 0, 0, 0);
    swashm_Linker    *l   = swashm_newlinker(s);
    swashm_Extern     got[2];
    ft.sig.params  = &i32;
    ft.sig.results = &i32;
    EXPECT(swashm_externbytes(&ft, 0) > 0);
    EXPECT(swashm_define(l, S("env"), S("cb"), imp[0]) == SWASHM_OK);
    EXPECT(swashm_define(l, S("env"), S("boom"), imp[1]) == SWASHM_OK);

    swashm_Size first = swashm_debugsite(m, 0);
    for (int i = 0; i < (int)COUNT(endsizes); i++) {
        swashm_Size far = endsizes[i];
        EXPECT(swashm_debugmark(inst, far, -1) == -1);
        EXPECT(swashm_debugsite(m, far) == (far<0 ? first : -1));
        EXPECT(swashm_debugfuncat(m, far).funcidx == -1);
        EXPECT(!swashm_importinfo(m, far).type.kind);
        EXPECT(!swashm_exportinfo(m, far).type.kind);
        EXPECT(!swashm_exportat(inst, far).kind);
        EXPECT(!swashm_modulesig(m, far).params);
        EXPECT(!swashm_moduletype(m, far).kind);
        EXPECT(!swashm_customat(tm, far).name.data);
        EXPECT(!swashm_modulefield(tm, far, 0).type);
        EXPECT(!swashm_modulefield(tm, 0, far).type);
        EXPECT(!swashm_typefield(s, st, far).type);
        EXPECT(!swashm_storetype(s, tm, far, 0));
        EXPECT(!swashm_importtype(s, m, far));
        EXPECT(!swashm_instancetype(ti, far, 0));
        EXPECT(!swashm_gcget(s, obj, far).type);
        EXPECT(!swashm_gcget(s, array, far).type);
        EXPECT(swashm_newarray(&call, at, far).status ==
               (far<0 ? SWASHM_BADCALL : SWASHM_OOM));
        EXPECT(swashm_instantiate(x, m, imp, far).status == SWASHM_BADCALL);
        EXPECT(swashm_resolve(l, m, got, far).status ==
               (far<0 ? SWASHM_BADCALL : SWASHM_OK));
        EXPECT((swashm_linkerbytes(far, far) < 0) == (far < 0));
        EXPECT((swashm_exnbytes(far, 1, far) < 0) == (far < 0));
        EXPECT((swashm_gcbytes(far, far, far) < 0) == (far < 0));
        memset(&xc, 0, sizeof(xc));
        xc.stack = far;
        EXPECT((swashm_execbytes(&xc, 0) < 0) == (far < 0));
        EXPECT(!swashm_newexec(s, &xc));
    }
    for (int i = 0; i < (int)COUNT(endints); i++) {
        int far = endints[i];
        EXPECT(swashm_debugmark(inst, first, far) == (far==-1 ? 0 : -1));
        EXPECT(swashm_debugstep(x, far, 0) == SWASHM_BADCALL);
        EXPECT(swashm_debugstep(x, SWASHM_STEP_INTO, far) == SWASHM_BADCALL);
        EXPECT(swashm_debugfunc(m, far).funcidx == -1);
        EXPECT(!swashm_memoryof(inst, far) && !swashm_tableof(inst, far));
        EXPECT(!swashm_globalof(inst, far) && !swashm_funcof(inst, far));
        EXPECT(!swashm_rootget(s, far));
        swashm_unroot(s, far);
        EXPECT(swashm_exnargs(s, exn, out, far) == (far<0 ? -1 : 1));
        EXPECT((swashm_exnbytes(0, far, 0) < 0));
        EXPECT(!swashm_newexn(s, tag, out, far));
        EXPECT(!swashm_newfunctype(s, &i32, far, &i32, 1));
        EXPECT(!swashm_newfunctype(s, &i32, 1, &i32, far));
        EXPECT(!swashm_newfunctype(s, &i32, far, &i32, far));
        ft.sig.nparams  = far;
        EXPECT(swashm_externbytes(&ft, 0) == -1);
        ft.sig.nresults = far;
        EXPECT(swashm_externbytes(&ft, 0) == -1);
        ft.sig.nparams  = 0;
        EXPECT(swashm_externbytes(&ft, 0) == -1);
        ft.sig.nresults = 0;
        swashm_Config c;
        memset(&c, 0, sizeof(c));
        c.reentry = far;
        EXPECT((swashm_execbytes(0, &c) < 0) == (far < 0));
        memset(&xc, 0, sizeof(xc));
        xc.frames = far;
        EXPECT((swashm_execbytes(&xc, 0) < 0) == (far < 0));
        EXPECT(!swashm_newexec(s, &xc));
        EXPECT(swashm_call(x, exportfunc(inst, "add"), &arg, far, out,
                           far).status == SWASHM_BADCALL);
        EXPECT(swashm_callraw(x, exportfunc(inst, "add"), 0, far).status ==
               SWASHM_BADCALL);
    }
    EXPECT(swashm_rootget(s, root) == obj);
    EXPECT(!swashm_tableget(tab, ~0ull).type);
    EXPECT(swashm_tableset(tab, ~0ull, typed(any)) == SWASHM_BADCALL);
    EXPECT(swashm_tablegrow(tab, ~0ull, typed(any)) == -1);
    EXPECT(swashm_memgrow(mm, ~0ull) == -1);
    tt.min = ~0ull;
    mt.min = ~0ull;
    EXPECT(swashm_externbytes(&tt, 0) == -1);
    EXPECT(swashm_externbytes(&mt, 0) == -1);
    EXPECT(!swashm_newtable(s, &tt, typed(any)) && !swashm_newmemory(s, &mt));
    EXPECT(swashm_charge(&call, LLONG_MIN) == SWASHM_BADCALL);
    EXPECT(swashm_charge(&call, LLONG_MAX) == SWASHM_OUTOFFUEL);
    swashm_setfuel(x, LLONG_MIN);
    EXPECT(swashm_fuel(x) == 0);
    swashm_setfuel(x, LLONG_MAX);
    EXPECT(swashm_fuel(x) == SWASHM_FUELMAX);
    free(mem.beg);

    // A store and an exec whose configs have their limits there
    swashm_Config c;
    memset(&c, 0, sizeof(c));
    c.mempages   = ~0ull;
    c.tableelems = ~0ull;
    c.gcyoung    = ~0ull;
    c.gcmax      = ~0ull;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 64;
    xc.slice  = LLONG_MAX;
    mem = heapregion(1<<20);
    r   = mem;
    s   = swashm_newstore(&r, &c);
    x   = swashm_newexec(s, &xc);
    ti  = swashm_instantiate(x, tm, 0, 0).instance;
    EXPECT(ti != 0);
    if (ti) {
        call.exec = x;
        at        = swashm_storetype(s, tm, 1, 0);
        EXPECT(swashm_newarray(&call, at, 100).status == SWASHM_OK);
        res = swashm_call(x, exportfunc(ti, "f"), 0, 0, 0, 0);
        EXPECT(res.status == SWASHM_OK);
    }
    free(mem.beg);
}

static void test_m16(void)
{
    EXPECT(SWASHM_DEBUGSTOP==SWASHM_YIELDED+1 &&
           SWASHM_BADCALL==SWASHM_DEBUGSTOP+1);
    EXPECT(streq(swashm_statusname(SWASHM_DEBUGSTOP), "debug stop"));
    unsigned       dbg = SWASHM_LOAD_DEBUG | SWASHM_LOAD_NAMES;
    swashm_Module *m   = M16LOAD(m14wasm, dbg, 0);
    if (!m) {
        return;
    }
    m16layout(m);

    // A store with three execs, each with the hook: x, the other exec,
    // and xi, whose short slice refills often
    swashm_Arena      r  = region(4<<20);
    swashm_Store     *s  = swashm_newstore(&r, 0);
    swashm_ExecConfig xc;
    memset(&xc, 0, sizeof(xc));
    xc.stack  = 1<<16;
    xc.frames = 256;
    swashm_ExecConfig ic = xc;
    ic.slice = 64;
    swashm_Exec *x  = swashm_newexec(s, &xc);
    swashm_Exec *xi = swashm_newexec(s, &ic);
    m16other = swashm_newexec(s, &xc);
    EXPECT(s && x && xi && m16other);
    if (!m16other) {
        return;
    }
    swashm_Type      i32 = SWASHM_I32;
    swashm_FuncType *ii  = swashm_newfunctype(s, &i32, 1, &i32, 1);
    swashm_FuncType *vv  = swashm_newfunctype(s, 0, 0, 0, 0);
    swashm_Func     *cb  = swashm_newfunc(s, ii, m16cb, 0);
    swashm_Extern    imp[2] = {
        ext(SWASHM_EXTERN_FUNC, cb),
        ext(SWASHM_EXTERN_FUNC, swashm_newfunc(s, vv, nop, 0)),
    };
    swashm_Result res = swashm_instantiate(x, m, imp, 2);
    EXPECT(res.status == SWASHM_OK);
    swashm_Instance *inst = res.instance;
    if (!inst) {
        return;
    }
    m16inner = exportfunc(inst, "inner");
    m16tables(s, x);
    swashm_debughook(x, m16hook, 0);
    swashm_debughook(xi, m16hook, 0);
    swashm_debughook(m16other, m16hook, 0);
    m16cbmode = M16CB_PLAIN;
    m16funcs(x, inst, cb);
    m16marks(x, inst);

    // Suspending at each kind of site: as continuing, in events, results
    // and fuel
    swashm_Val a5[1]   = {i32v(5)};
    swashm_Val a2[1]   = {i32v(2)};
    swashm_Val a4[1]   = {i32v(4)};
    swashm_Val a6[1]   = {i32v(6)};
    swashm_Val a23[2]  = {i32v(2), i32v(3)};
    m16compare(x, inst, "sum", a5, 1, 0xeb, 0, 0, 5, 15);
    m16compare(x, inst, "add", a23, 2, -1, SWASHM_STEP_INTO, 0, 4, 5);
    m16compare(x, inst, "outer", a4, 1, -1, SWASHM_STEP_INTO, 0, 9, 108);
    m16compare(x, inst, "viahost", a6, 1, -1, SWASHM_STEP_INTO, 0, 5, 1007);
    m16compare(x, inst, "outer", a4, 1, 0x107, SWASHM_STEP_OVER, 0, 3, 108);
    m16compare(x, inst, "outer", a4, 1, 0x10f, SWASHM_STEP_OUT, 0, 2, 108);
    m16compare(x, inst, "add", a23, 2, -1, 0, 1, 1, 5);
    m16compare(x, inst, "sum", a2, 1, 0xeb, SWASHM_STEP_OVER, 0, 26, 3);

    m16suspended(x, xi, inst, cb);
    m16continue(x, inst);
    m16lifetime(x, inst, m);
    m16start(x, s);
    m16gc();
    m16exn();
    m16forge();
    forgefunc();
    m16loadbound();
}


int main(void)
{
    #if SWASHM_API_PLAIN
    swashm_Test t;
    memset(&t, 0, sizeof(t));
    t.plain = 1;
    swashm_testset(&t);
    #endif
    test_store();
    test_link();
    test_init();
    test_hook();
    test_m7();
    test_m9();
    test_m9nofunc();
    test_m10();
    #if SWASHM_API_EXEC
    test_m10tee();
    test_search();
    test_rethrow();
    test_hostret();
    test_exnroots();
    test_m11();
    test_m11cage();
    test_m11mix();
    test_m12();
    test_m12need();
    test_ownrec();
    test_m13();
    test_m14();
    test_copybreak();
    test_m16();
    test_ends();
    test_debugscratch();
    test_loadwork();
    test_fuelsplit();
    test_looplimit();
    test_tracesites();
    test_growlast();
    test_exnbound();
    test_exnrivals();
    test_gcbound();
    test_gcdeadexn();
    test_debt();
    test_unpaid();
    test_need();
    test_starve();
    test_stopkeep();
    test_hosttop();
    test_hostslots();
    test_gcroots();
    test_exec();
    test_v128();
    test_nest();
    test_reenter();
    test_stale();
    test_misc();
    test_borrow();
    test_startstatus();
    test_hostfuel();
    test_backtrace();
    test_tailbt();
    test_own();
    test_left();
    test_keep();
    test_framelimit();
    test_features();
    test_misuse();
    test_suspendother();
    test_region();
    #endif
    printf("api%s: %d checks, %d failed\n", SWASHM_API_PLAIN ? "-plain" : "",
           checks, failures);
    return failures != 0;
}
