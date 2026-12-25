// unit_region.inc: unit tests for region sizing and the steady state
// (§3.8): the sizing functions' contracts and refusals; a region of
// exactly their sum holding a store and everything made in it, at every
// base alignment, in any order, hooked or not; the shared lists'
// amortization; the exception heap's bound against a fragmenting
// adversary; exnroom giving back a partial doubling; a throw's fuel in a
// full region, against the work it does (§9.5); the collection at an
// outermost call's entry; what throws have to do again after the
// collections of the host's exceptions, and what an instantiation does,
// against what it takes (§9.5). unit_steady is the long run, its own
// CTest (unit-steady): a million mixed calls of every outcome reach a
// fixed point in a region sized exactly, and replaying up to each growth
// with the region then full gives a clean SWASHM_OOM or a success.
//
// Included by unit.cpp after unit_store.inc, whose storeload, storetype
// and vali32 it uses. Owner: the lead. The modules are wasm-tools
// parse's output of the WAT above each.
//
// This is free and unencumbered software released into the public domain.

// (module
//   (import "env" "host" (func $host (param i32) (result i32)))
//   (tag $e (param i32))
//   (tag $big (param i64 i64 i64 i64))
//   (global $g (mut exnref) (ref.null exn))
//   (memory 1 2)
//   (export "e" (tag $e))
//   (func (export "ok") (result i32) (i32.const 7))
//   (func (export "trap") (unreachable))
//   (func (export "throw") (param i32) (throw $e (local.get 0)))
//   (func (export "throwbig")
//     (throw $big (i64.const 1) (i64.const 2) (i64.const 3) (i64.const 4)))
//   (func (export "catchref") (result i32)
//     (block $h (result i32 exnref)
//       (try_table (catch_ref $e $h) (throw $e (i32.const 5)))
//       (unreachable))
//     (drop))
//   (func (export "keep")
//     (block $h (result exnref)
//       (try_table (catch_all_ref $h) (throw $e (i32.const 9)))
//       (unreachable))
//     (global.set $g))
//   (func (export "rethrow") (throw_ref (global.get $g)))
//   (func $deep (export "deep") (param i32) (result i32)
//     (call $deep (i32.add (local.get 0) (i32.const 1))))
//   (func (export "spin") (loop $l (br $l)))
//   (func (export "callhost") (param i32) (result i32)
//     (call $host (local.get 0)))
//   (func (export "callhostcatch") (param i32) (result i32)
//     (block $h (result i32)
//       (try_table (result i32) (catch $e $h) (call $host (local.get 0)))))
//   (func (export "takeexn") (param exnref) (result i32)
//     (ref.is_null (local.get 0)))
//   (func (export "intthrow")
//     (drop (call $host (i32.const 9)))
//     (throw $e (i32.const 1)))
//   (func (export "wide") (param i64 i64))
// )
static u8 rsteady[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x27, 0x08, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x04, 0x7e, 0x7e,
    0x7e, 0x7e, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x60, 0x00, 0x00, 0x60, 0x00,
    0x02, 0x7f, 0x69, 0x60, 0x01, 0x69, 0x01, 0x7f, 0x60, 0x02, 0x7e, 0x7e,
    0x00, 0x02, 0x0c, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x04, 0x68, 0x6f, 0x73,
    0x74, 0x00, 0x00, 0x03, 0x0f, 0x0e, 0x03, 0x04, 0x01, 0x04, 0x03, 0x04,
    0x04, 0x00, 0x04, 0x00, 0x00, 0x06, 0x04, 0x07, 0x05, 0x04, 0x01, 0x01,
    0x01, 0x02, 0x0d, 0x05, 0x02, 0x00, 0x01, 0x00, 0x02, 0x06, 0x06, 0x01,
    0x69, 0x01, 0xd0, 0x69, 0x0b, 0x07, 0x85, 0x01, 0x0f, 0x01, 0x65, 0x04,
    0x00, 0x02, 0x6f, 0x6b, 0x00, 0x01, 0x04, 0x74, 0x72, 0x61, 0x70, 0x00,
    0x02, 0x05, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x03, 0x08, 0x74, 0x68,
    0x72, 0x6f, 0x77, 0x62, 0x69, 0x67, 0x00, 0x04, 0x08, 0x63, 0x61, 0x74,
    0x63, 0x68, 0x72, 0x65, 0x66, 0x00, 0x05, 0x04, 0x6b, 0x65, 0x65, 0x70,
    0x00, 0x06, 0x07, 0x72, 0x65, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x00, 0x07,
    0x04, 0x64, 0x65, 0x65, 0x70, 0x00, 0x08, 0x04, 0x73, 0x70, 0x69, 0x6e,
    0x00, 0x09, 0x08, 0x63, 0x61, 0x6c, 0x6c, 0x68, 0x6f, 0x73, 0x74, 0x00,
    0x0a, 0x0d, 0x63, 0x61, 0x6c, 0x6c, 0x68, 0x6f, 0x73, 0x74, 0x63, 0x61,
    0x74, 0x63, 0x68, 0x00, 0x0b, 0x07, 0x74, 0x61, 0x6b, 0x65, 0x65, 0x78,
    0x6e, 0x00, 0x0c, 0x08, 0x69, 0x6e, 0x74, 0x74, 0x68, 0x72, 0x6f, 0x77,
    0x00, 0x0d, 0x04, 0x77, 0x69, 0x64, 0x65, 0x00, 0x0e, 0x0a, 0x89, 0x01,
    0x0e, 0x04, 0x00, 0x41, 0x07, 0x0b, 0x03, 0x00, 0x00, 0x0b, 0x06, 0x00,
    0x20, 0x00, 0x08, 0x00, 0x0b, 0x0c, 0x00, 0x42, 0x01, 0x42, 0x02, 0x42,
    0x03, 0x42, 0x04, 0x08, 0x01, 0x0b, 0x12, 0x00, 0x02, 0x05, 0x1f, 0x40,
    0x01, 0x01, 0x00, 0x00, 0x41, 0x05, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x1a,
    0x0b, 0x12, 0x00, 0x02, 0x69, 0x1f, 0x40, 0x01, 0x03, 0x00, 0x41, 0x09,
    0x08, 0x00, 0x0b, 0x00, 0x0b, 0x24, 0x00, 0x0b, 0x05, 0x00, 0x23, 0x00,
    0x0a, 0x0b, 0x09, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6a, 0x10, 0x08, 0x0b,
    0x07, 0x00, 0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b, 0x06, 0x00, 0x20, 0x00,
    0x10, 0x00, 0x0b, 0x10, 0x00, 0x02, 0x7f, 0x1f, 0x7f, 0x01, 0x00, 0x00,
    0x00, 0x20, 0x00, 0x10, 0x00, 0x0b, 0x0b, 0x0b, 0x05, 0x00, 0x20, 0x00,
    0xd1, 0x0b, 0x0b, 0x00, 0x41, 0x09, 0x10, 0x00, 0x1a, 0x41, 0x01, 0x08,
    0x00, 0x0b, 0x02, 0x00, 0x0b, 0x00, 0x3c, 0x04, 0x6e, 0x61, 0x6d, 0x65,
    0x01, 0x0d, 0x02, 0x00, 0x04, 0x68, 0x6f, 0x73, 0x74, 0x08, 0x04, 0x64,
    0x65, 0x65, 0x70, 0x03, 0x15, 0x04, 0x05, 0x01, 0x00, 0x01, 0x68, 0x06,
    0x01, 0x00, 0x01, 0x68, 0x09, 0x01, 0x00, 0x01, 0x6c, 0x0b, 0x01, 0x00,
    0x01, 0x68, 0x07, 0x04, 0x01, 0x00, 0x01, 0x67, 0x0b, 0x09, 0x02, 0x00,
    0x01, 0x65, 0x01, 0x03, 0x62, 0x69, 0x67,
};

// (module
//   (tag $t0)
//   (tag $t2 (param i64 i64))
//   (tag $t6 (param i64 i64 i64 i64 i64 i64))
//   (tag $t14 (param i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64))
//   (table $keep 4096 exnref)
//   (global $next (mut i32) (i32.const 0))
//   (func $one (param $tag i32) (result exnref)
//     (block $h (result exnref)
//       (try_table (catch_all_ref $h)
//         (block
//           (block
//             (block
//               (block
//                 (br_table 0 1 2 3 (local.get $tag)))
//               (throw $t0))
//             (throw $t2 (i64.const 0) (i64.const 0)))
//           (throw $t6 (i64.const 0) (i64.const 0) (i64.const 0)
//                      (i64.const 0) (i64.const 0) (i64.const 0)))
//         (throw $t14 (i64.const 0) (i64.const 0) (i64.const 0)
//                     (i64.const 0) (i64.const 0) (i64.const 0)
//                     (i64.const 0) (i64.const 0) (i64.const 0)
//                     (i64.const 0) (i64.const 0) (i64.const 0)
//                     (i64.const 0) (i64.const 0)))
//       (unreachable)))
//   (func (export "reset") (param i32) (global.set $next (local.get 0)))
//   (func (export "fill") (param $tag i32) (param $n i32) (param $every i32)
//     (local $i i32) (local $e exnref)
//     (loop $l
//       (local.set $e (call $one (local.get $tag)))
//       (if (i32.eqz (i32.rem_u (local.get $i) (local.get $every)))
//         (then
//           (table.set $keep (global.get $next) (local.get $e))
//           (global.set $next (i32.add (global.get $next) (i32.const 1)))))
//       (local.set $i (i32.add (local.get $i) (i32.const 1)))
//       (br_if $l (i32.lt_u (local.get $i) (local.get $n)))))
// )
static u8 rfrag[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x32, 0x07, 0x60,
    0x00, 0x00, 0x60, 0x02, 0x7e, 0x7e, 0x00, 0x60, 0x06, 0x7e, 0x7e, 0x7e,
    0x7e, 0x7e, 0x7e, 0x00, 0x60, 0x0e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e,
    0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x00, 0x60, 0x01, 0x7f,
    0x01, 0x69, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x03, 0x7f, 0x7f, 0x7f, 0x00,
    0x03, 0x04, 0x03, 0x04, 0x05, 0x06, 0x04, 0x05, 0x01, 0x69, 0x00, 0x80,
    0x20, 0x0d, 0x09, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03,
    0x06, 0x06, 0x01, 0x7f, 0x01, 0x41, 0x00, 0x0b, 0x07, 0x10, 0x02, 0x05,
    0x72, 0x65, 0x73, 0x65, 0x74, 0x00, 0x01, 0x04, 0x66, 0x69, 0x6c, 0x6c,
    0x00, 0x02, 0x0a, 0x91, 0x01, 0x03, 0x54, 0x00, 0x02, 0x69, 0x1f, 0x40,
    0x01, 0x03, 0x00, 0x02, 0x40, 0x02, 0x40, 0x02, 0x40, 0x02, 0x40, 0x20,
    0x00, 0x0e, 0x03, 0x00, 0x01, 0x02, 0x03, 0x0b, 0x08, 0x00, 0x0b, 0x42,
    0x00, 0x42, 0x00, 0x08, 0x01, 0x0b, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00,
    0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x08, 0x02, 0x0b, 0x42, 0x00, 0x42,
    0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42,
    0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42, 0x00, 0x42,
    0x00, 0x08, 0x03, 0x0b, 0x00, 0x0b, 0x0b, 0x06, 0x00, 0x20, 0x00, 0x24,
    0x00, 0x0b, 0x33, 0x02, 0x01, 0x7f, 0x01, 0x69, 0x03, 0x40, 0x20, 0x00,
    0x10, 0x00, 0x21, 0x04, 0x20, 0x03, 0x20, 0x02, 0x70, 0x45, 0x04, 0x40,
    0x23, 0x00, 0x20, 0x04, 0x26, 0x00, 0x23, 0x00, 0x41, 0x01, 0x6a, 0x24,
    0x00, 0x0b, 0x20, 0x03, 0x41, 0x01, 0x6a, 0x21, 0x03, 0x20, 0x03, 0x20,
    0x01, 0x49, 0x0d, 0x00, 0x0b, 0x0b, 0x00, 0x61, 0x04, 0x6e, 0x61, 0x6d,
    0x65, 0x01, 0x06, 0x01, 0x00, 0x03, 0x6f, 0x6e, 0x65, 0x02, 0x1f, 0x02,
    0x00, 0x01, 0x00, 0x03, 0x74, 0x61, 0x67, 0x02, 0x05, 0x00, 0x03, 0x74,
    0x61, 0x67, 0x01, 0x01, 0x6e, 0x02, 0x05, 0x65, 0x76, 0x65, 0x72, 0x79,
    0x03, 0x01, 0x69, 0x04, 0x01, 0x65, 0x03, 0x0b, 0x02, 0x00, 0x01, 0x00,
    0x01, 0x68, 0x02, 0x01, 0x00, 0x01, 0x6c, 0x05, 0x07, 0x01, 0x00, 0x04,
    0x6b, 0x65, 0x65, 0x70, 0x07, 0x07, 0x01, 0x00, 0x04, 0x6e, 0x65, 0x78,
    0x74, 0x0b, 0x12, 0x04, 0x00, 0x02, 0x74, 0x30, 0x01, 0x02, 0x74, 0x32,
    0x02, 0x02, 0x74, 0x36, 0x03, 0x03, 0x74, 0x31, 0x34,
};

// (module
//   (type $v (func))
//   (table $t 1000 funcref)
//   (func $a) (func $b) (func $c)
//   (elem (table $t) (i32.const 0) func $a $b $c)
//   (elem func $a $b)
//   (elem declare func $c)
//   (func (export "f") (call_indirect (type $v) (i32.const 0)))
// )
static u8 rtable[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60,
    0x00, 0x00, 0x03, 0x05, 0x04, 0x00, 0x00, 0x00, 0x00, 0x04, 0x05, 0x01,
    0x70, 0x00, 0xe8, 0x07, 0x07, 0x05, 0x01, 0x01, 0x66, 0x00, 0x03, 0x09,
    0x14, 0x03, 0x02, 0x00, 0x41, 0x00, 0x0b, 0x00, 0x03, 0x00, 0x01, 0x02,
    0x01, 0x00, 0x02, 0x00, 0x01, 0x03, 0x00, 0x01, 0x02, 0x0a, 0x12, 0x04,
    0x02, 0x00, 0x0b, 0x02, 0x00, 0x0b, 0x02, 0x00, 0x0b, 0x07, 0x00, 0x41,
    0x00, 0x11, 0x00, 0x00, 0x0b, 0x00, 0x1d, 0x04, 0x6e, 0x61, 0x6d, 0x65,
    0x01, 0x0a, 0x03, 0x00, 0x01, 0x61, 0x01, 0x01, 0x62, 0x02, 0x01, 0x63,
    0x04, 0x04, 0x01, 0x00, 0x01, 0x76, 0x05, 0x04, 0x01, 0x00, 0x01, 0x74,
};

// (module
//   (tag $e (param i32))
//   (tag $f)
//   (export "e" (tag $e))
//   (global $g (mut exnref) (ref.null exn))
//   (global $h (mut exnref) (ref.null exn))
//   (table $t 10 exnref)
//   (func (export "f") (result i32)
//     (block $h (result i32)
//       (try_table (catch $e $h) (throw $e (i32.const 1)))
//       (i32.const 0)))
// )
static u8 rexn[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x03, 0x60,
    0x01, 0x7f, 0x00, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x03, 0x02,
    0x01, 0x02, 0x04, 0x04, 0x01, 0x69, 0x00, 0x0a, 0x0d, 0x05, 0x02, 0x00,
    0x00, 0x00, 0x01, 0x06, 0x0b, 0x02, 0x69, 0x01, 0xd0, 0x69, 0x0b, 0x69,
    0x01, 0xd0, 0x69, 0x0b, 0x07, 0x09, 0x02, 0x01, 0x65, 0x04, 0x00, 0x01,
    0x66, 0x00, 0x00, 0x0a, 0x14, 0x01, 0x12, 0x00, 0x02, 0x7f, 0x1f, 0x40,
    0x01, 0x00, 0x00, 0x00, 0x41, 0x01, 0x08, 0x00, 0x0b, 0x41, 0x00, 0x0b,
    0x0b, 0x00, 0x25, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x03, 0x06, 0x01, 0x00,
    0x01, 0x00, 0x01, 0x68, 0x05, 0x04, 0x01, 0x00, 0x01, 0x74, 0x07, 0x07,
    0x02, 0x00, 0x01, 0x67, 0x01, 0x01, 0x68, 0x0b, 0x07, 0x02, 0x00, 0x01,
    0x65, 0x01, 0x01, 0x66,
};

// (module
//   (rec
//     (type $a (sub (func)))
//     (type $b (sub $a (func)))
//     (type $c (sub $b (func))))
//   (type $d (func (param i32) (result i32)))
//   (func (type $c))
//   (func (type $d) (local.get 0))
// )
static u8 rsub[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x19, 0x02, 0x4e,
    0x03, 0x50, 0x00, 0x60, 0x00, 0x00, 0x50, 0x01, 0x00, 0x60, 0x00, 0x00,
    0x50, 0x01, 0x01, 0x60, 0x00, 0x00, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x03,
    0x03, 0x02, 0x02, 0x03, 0x0a, 0x09, 0x02, 0x02, 0x00, 0x0b, 0x04, 0x00,
    0x20, 0x00, 0x0b, 0x00, 0x14, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x04, 0x0d,
    0x04, 0x00, 0x01, 0x61, 0x01, 0x01, 0x62, 0x02, 0x01, 0x63, 0x03, 0x01,
    0x64,
};

// (module
//   (memory 2 4)
//   (data (i32.const 8) "hello")
//   (func (export "size") (result i32) (memory.size))
// )
static u8 rmem[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60,
    0x00, 0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x05, 0x04, 0x01, 0x01, 0x02,
    0x04, 0x07, 0x08, 0x01, 0x04, 0x73, 0x69, 0x7a, 0x65, 0x00, 0x00, 0x0a,
    0x06, 0x01, 0x04, 0x00, 0x3f, 0x00, 0x0b, 0x0b, 0x0b, 0x01, 0x00, 0x41,
    0x08, 0x0b, 0x05, 0x68, 0x65, 0x6c, 0x6c, 0x6f,
};

// (module
//   (import "env" "f" (func (param i32) (result i32)))
//   (import "env" "t" (table 1 funcref))
//   (import "env" "m" (memory 1 2))
//   (import "env" "g" (global i32))
//   (import "env" "x" (global (mut exnref)))
//   (import "env" "xt" (table 2 exnref))
//   (import "env" "e" (tag (param i32)))
//   (func (export "g") (param i32) (result i32) (call 0 (local.get 0)))
// )
static u8 rimports[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60,
    0x01, 0x7f, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x00, 0x02, 0x43, 0x07, 0x03,
    0x65, 0x6e, 0x76, 0x01, 0x66, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x01,
    0x74, 0x01, 0x70, 0x00, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x6d, 0x02,
    0x01, 0x01, 0x02, 0x03, 0x65, 0x6e, 0x76, 0x01, 0x67, 0x03, 0x7f, 0x00,
    0x03, 0x65, 0x6e, 0x76, 0x01, 0x78, 0x03, 0x69, 0x01, 0x03, 0x65, 0x6e,
    0x76, 0x02, 0x78, 0x74, 0x01, 0x69, 0x00, 0x02, 0x03, 0x65, 0x6e, 0x76,
    0x01, 0x65, 0x04, 0x00, 0x01, 0x03, 0x02, 0x01, 0x00, 0x07, 0x05, 0x01,
    0x01, 0x67, 0x00, 0x01, 0x0a, 0x08, 0x01, 0x06, 0x00, 0x20, 0x00, 0x10,
    0x00, 0x0b,
};


// (module
//   (tag (param i64 ...30))
//   (table (export "kept") 4000 exnref)
//   (func (result exnref) (local i64)
//     (block (result exnref)
//       (try_table (catch_all_ref 0) (throw 0 (local.get 0) ...30))
//       (unreachable)))
//   (func (export "keep") (param i32)
//     (table.set (local.get 0) (call 0)))
//   (func (export "drop") (param i32)
//     (loop
//       (drop (call 0))
//       (br_if 0 (local.tee 0 (i32.sub (local.get 0) (i32.const 1)))))))
static u8 rfull[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x2a, 0x03, 0x60,
    0x1e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e,
    0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e,
    0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x7e, 0x00, 0x60, 0x00, 0x01, 0x69,
    0x60, 0x01, 0x7f, 0x00, 0x03, 0x04, 0x03, 0x01, 0x02, 0x02, 0x04, 0x05,
    0x01, 0x69, 0x00, 0xa0, 0x1f, 0x0d, 0x03, 0x01, 0x00, 0x00, 0x07, 0x16,
    0x03, 0x04, 0x6b, 0x65, 0x70, 0x74, 0x01, 0x00, 0x04, 0x6b, 0x65, 0x65,
    0x70, 0x00, 0x01, 0x04, 0x64, 0x72, 0x6f, 0x70, 0x00, 0x02, 0x0a, 0x69,
    0x03, 0x4c, 0x01, 0x01, 0x7e, 0x02, 0x69, 0x1f, 0x40, 0x01, 0x03, 0x00,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00,
    0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00,
    0x08, 0x00, 0x0b, 0x00, 0x0b, 0x0b, 0x08, 0x00, 0x20, 0x00, 0x10, 0x00,
    0x26, 0x00, 0x0b, 0x11, 0x00, 0x03, 0x40, 0x10, 0x00, 0x1a, 0x20, 0x00,
    0x41, 0x01, 0x6b, 0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b,
};

// (module
//   (import "env" "mk" (func $mk (param i32) (result exnref)))
//   (func (export "loop") (param $n i32) (result exnref) (local $e exnref)
//     (loop $l
//       (local.set $e (call $mk (local.get $n)))
//       (local.set $n (i32.sub (local.get $n) (i32.const 1)))
//       (br_if $l (local.get $n)))
//     (local.get $e)))
static u8 rhostloop[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x60,
    0x01, 0x7f, 0x01, 0x69, 0x02, 0x0a, 0x01, 0x03, 0x65, 0x6e, 0x76, 0x02,
    0x6d, 0x6b, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0x07, 0x08, 0x01, 0x04,
    0x6c, 0x6f, 0x6f, 0x70, 0x00, 0x01, 0x0a, 0x1c, 0x01, 0x1a, 0x01, 0x01,
    0x69, 0x03, 0x40, 0x20, 0x00, 0x10, 0x00, 0x21, 0x01, 0x20, 0x00, 0x41,
    0x01, 0x6b, 0x21, 0x00, 0x20, 0x00, 0x0d, 0x00, 0x0b, 0x20, 0x01, 0x0b,
    0x00, 0x1f, 0x04, 0x6e, 0x61, 0x6d, 0x65, 0x01, 0x05, 0x01, 0x00, 0x02,
    0x6d, 0x6b, 0x02, 0x09, 0x01, 0x01, 0x02, 0x00, 0x01, 0x6e, 0x01, 0x01,
    0x65, 0x03, 0x06, 0x01, 0x01, 0x01, 0x00, 0x01, 0x6c,
};

// (module
//   (import "env" "make" (func $make))
//   (tag $e (export "e"))
//   (func (export "throws") (param $n i32)
//     (loop $l
//       (call $make)
//       (block $h (result exnref)
//         (try_table (catch_all_ref $h) (throw $e))
//         (unreachable))
//       (drop)
//       (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))))
static u8 rthrows[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x60,
    0x00, 0x00, 0x60, 0x01, 0x7f, 0x00, 0x02, 0x0c, 0x01, 0x03, 0x65, 0x6e,
    0x76, 0x04, 0x6d, 0x61, 0x6b, 0x65, 0x00, 0x00, 0x03, 0x02, 0x01, 0x01,
    0x0d, 0x03, 0x01, 0x00, 0x00, 0x07, 0x0e, 0x02, 0x01, 0x65, 0x04, 0x00,
    0x06, 0x74, 0x68, 0x72, 0x6f, 0x77, 0x73, 0x00, 0x01, 0x0a, 0x1f, 0x01,
    0x1d, 0x00, 0x03, 0x40, 0x10, 0x00, 0x02, 0x69, 0x1f, 0x40, 0x01, 0x03,
    0x00, 0x08, 0x00, 0x0b, 0x00, 0x0b, 0x1a, 0x20, 0x00, 0x41, 0x01, 0x6b,
    0x22, 0x00, 0x0d, 0x00, 0x0b, 0x0b,
};

// (module
//   (type $a (array i64))
//   (global (ref $a) (array.new $a (i64.const 1) (i32.const 100000))))
static u8 rinit[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x5e,
    0x7e, 0x00, 0x06, 0x0e, 0x01, 0x64, 0x00, 0x00, 0x42, 0x01, 0x41, 0xa0,
    0x8d, 0x06, 0xfb, 0x06, 0x00, 0x0b,
};

// Regions from one pool, each at off past a 64-byte boundary, so that a
// replay at the same off sees the same pads. Starting over (used = 0)
// is for when every store in the pool is dead.
alignas(64) static byte unit_regionpool[40<<20];
static iz               unit_regionused;

static swashm_Arena regionat(iz len, i32 off)
{
    iz at = (unit_regionused + 63) & ~(iz)63;
    if (len<0 || len>countof(unit_regionpool) - at - off) {
        __builtin_trap();
    }
    swashm_Arena r = {};
    r.beg = (char *)unit_regionpool + at + off;
    r.end = r.beg + len;
    unit_regionused = at + off + len;
    return r;
}

// A swashm_Alloc hook reserving max bytes up front from a static buffer.
struct RegionHook {
    iz  used;
    i32 live;
};
alignas(16) static byte unit_regionhookbuf[1<<21];

static void *regionhook(void *ctx, void *ptr, iz old, iz size, iz max)
{
    RegionHook *h = (RegionHook *)ctx;
    if (!ptr) {
        iz res = (max + 15) & ~(iz)15;
        if (size>max || res>countof(unit_regionhookbuf) - h->used) {
            return 0;
        }
        byte *p = unit_regionhookbuf + h->used;
        h->used += res;
        h->live++;
        xset(p, 0, size);
        return p;
    } else if (!size) {
        h->live--;
        return 0;
    }
    xset((byte *)ptr+old, 0, size-old);
    return ptr;
}

static i32 regionhostfn(swashm_Call *c)
{
    for (i32 i = 0; i < c->nresults; i++) {
        c->slots[i] = 0;
    }
    return SWASHM_OK;
}

// An extern of type t made by the host, as for an import; as.ptr is 0
// when it could not be made.
static swashm_Extern regionextern(swashm_Store *s, swashm_ExternType *t)
{
    swashm_Extern    e  = {};
    swashm_Signature g  = t->sig;
    swashm_FuncType *ft = 0;
    e.kind = t->kind;
    switch (t->kind) {
    case SWASHM_EXTERN_FUNC:
        ft = swashm_newfunctype(s, g.params, g.nparams, g.results, g.nresults);
        e.as.func = ft ? swashm_newfunc(s, ft, regionhostfn, 0) : 0;
        break;
    case SWASHM_EXTERN_TAG:
        ft = swashm_newfunctype(s, g.params, g.nparams, g.results, g.nresults);
        e.as.tag = ft ? swashm_newtag(s, ft) : 0;
        break;
    case SWASHM_EXTERN_TABLE:
        e.as.table = swashm_newtable(s, t, valtyped(t->type));
        break;
    case SWASHM_EXTERN_MEMORY:
        e.as.memory = swashm_newmemory(s, t);
        break;
    case SWASHM_EXTERN_GLOBAL:
        e.as.global = swashm_newglobal(s, t, valtyped(t->type));
        break;
    }
    return e;
}

static swashm_ExecConfig regionxc()
{
    swashm_ExecConfig xc = {};
    xc.stack  = 1<<16;
    xc.frames = 512;
    return xc;
}

// make's size for one T, with its alignment pad.
template<typename T>
static iz regionobj()
{
    return (iz)sizeof(T) + (iz)alignof(T) - 1;
}

// The sizing functions' results, refusals and saturation.
static void regionapi(swashm_Module *mem, swashm_Module *sub,
                      swashm_Module *table)
{
    iz sb = swashm_storebytes();
    expect(sb>(iz)sizeof(swashm_Store) && sb==swashm_storebytes());

    // Execs: the defaults, an exact small one, refusals
    swashm_ExecConfig xc = {};
    swashm_Config     c  = {};
    iz eb = swashm_execbytes(0, 0);
    expect(eb == swashm_execbytes(&xc, &c));
    expect(eb > (1<<20) + 16384*(iz)sizeof(Frame));
    xc.stack  = 4096 + 7;
    xc.frames = 8;
    c.reentry = 3;
    expect(swashm_execbytes(&xc, &c) ==
           regionobj<swashm_Exec>() +
           512*(iz)sizeof(u64) + (iz)alignof(u64) - 1 +
           8*(iz)sizeof(Frame) + (iz)alignof(Frame) - 1 +
           3*(iz)sizeof(Activation) + (iz)alignof(Activation) - 1);
    swashm_ExecConfig bx = xc;
    bx.stack = -1;
    expect(swashm_execbytes(&bx, 0) == -1);
    bx = xc;
    bx.frames = -1;
    expect(swashm_execbytes(&bx, 0) == -1);
    bx = xc;
    bx.slice = -1;
    expect(swashm_execbytes(&bx, 0) == -1);
    bx = xc;
    bx.stack = 4;
    expect(swashm_execbytes(&bx, 0) == -1);
    swashm_Config bad = {};
    bad.reentry = -1;
    expect(swashm_execbytes(0, &bad) == -1);
    expect(swashm_instancebytes(mem, &bad) == -1);

    // An exec of exactly execbytes fits a store of exactly storebytes
    for (i32 off = 0; off < 16; off++) {
        unit_regionused = 0;
        swashm_Arena r = regionat(sb + swashm_execbytes(&xc, &c), off);
        swashm_Store *s = swashm_newstore(&r, &c);
        expect(s && swashm_newexec(s, &xc));
    }

    // Instances: refusals, purity, the hook
    swashm_Module zero = {};
    expect(swashm_instancebytes(0, 0) == -1);
    expect(swashm_instancebytes(&zero, 0) == -1);
    iz ib = swashm_instancebytes(sub, 0);
    expect(ib>0 && ib==swashm_instancebytes(sub, 0));
    swashm_Config hooked = {};
    hooked.alloc = regionhook;
    iz un = swashm_instancebytes(mem, 0);
    iz hk = swashm_instancebytes(mem, &hooked);
    expect(hk>0 && un-hk>=2*65536 - (iz)sizeof(u8 *) - 16);

    // Linkers
    iz lb = regionobj<swashm_Linker>();
    iz le = regionobj<LinkEntry>();
    expect(swashm_linkerbytes(-1, 0) == -1);
    expect(swashm_linkerbytes(0, -1) == -1);
    expect(swashm_linkerbytes(0, 0) == lb);
    expect(swashm_linkerbytes(3, 10) == lb + 3*le + 10);
    iz max = (iz)((uz)-1 >> 1);
    expect(swashm_linkerbytes(max, 0) == max);
    expect(swashm_linkerbytes(0, max) == max);

    // Externs, by kind: exact sizes, then refusals
    swashm_Type       i32t = SWASHM_I32;
    swashm_ExternType ft   = {};
    ft.kind = SWASHM_EXTERN_FUNC;
    ft.sig  = swashm_Signature{&i32t, &i32t, 1, 1};
    expect(swashm_externbytes(&ft, 0) ==
           canonhostbytes(2) + regionobj<swashm_Func>() +
           4*(iz)sizeof(swashm_Func *));        // funcs' growth
    swashm_ExternType tt = ft;
    tt.kind = SWASHM_EXTERN_TAG;
    tt.sig.nresults = 0;
    expect(swashm_externbytes(&tt, 0) ==
           canonhostbytes(1) + regionobj<swashm_Tag>());
    swashm_ExternType mt = memtype(3, 0, 0);
    expect(swashm_externbytes(&mt, 0) ==
           regionobj<swashm_Memory>() + 3*65536 + 15);
    expect(swashm_externbytes(&mt, &hooked) == regionobj<swashm_Memory>());
    swashm_ExternType tf = tabletype(SWASHM_FUNCREF, 5, 0, 0);
    expect(swashm_externbytes(&tf, 0) == regionobj<swashm_Table>() + 40 + 7);
    swashm_ExternType tx = tabletype(SWASHM_EXNREF, 5, 9, 1);
    expect(swashm_externbytes(&tx, 0) == regionobj<swashm_Table>() + 40 + 7 +
                                         4*(iz)sizeof(swashm_Table *));
    swashm_ExternType gi = globaltype(SWASHM_I32, 0);
    expect(swashm_externbytes(&gi, 0) == regionobj<swashm_Global>());
    swashm_ExternType gx = globaltype(SWASHM_EXNREF, 1);
    expect(swashm_externbytes(&gx, 0) == regionobj<swashm_Global>() +
                                         4*(iz)sizeof(swashm_Global *));

    // M11: a GC-traced type but exnref is the GC heap's root, in every
    // store (gcrooted); i31 and the bottom types are not traced
    swashm_Type gcroots[] = {
        SWASHM_ANYREF, SWASHM_EQREF|SWASHM_NONNULL, SWASHM_STRUCTREF,
        SWASHM_ARRAYREF, SWASHM_EXTERNREF, SWASHM_EXTERNREF|SWASHM_NONNULL,
    };
    for (i32 i = 0; i < countof(gcroots); i++) {
        swashm_ExternType g = globaltype(gcroots[i], i&1);
        expect(swashm_externbytes(&g, 0) == regionobj<swashm_Global>() +
                                            gcrootbound(1, 0, 0));
        swashm_ExternType t = tabletype(gcroots[i], 5, 0, 0);
        expect(swashm_externbytes(&t, 0) == regionobj<swashm_Table>() +
                                            40 + 7 + gcrootbound(0, 1, 0));
    }
    swashm_Type gcplain[] = {
        SWASHM_I31REF, SWASHM_NULLREF, SWASHM_NULLEXTERNREF,
    };
    for (i32 i = 0; i < countof(gcplain); i++) {
        swashm_ExternType g = globaltype(gcplain[i], 0);
        expect(swashm_externbytes(&g, 0) == regionobj<swashm_Global>());
    }
    swashm_Config young = {};               // M12: sizes nothing here
    young.gcyoung = 1;
    expect(swashm_externbytes(&gi, &young) == swashm_externbytes(&gi, 0));
    expect(swashm_execbytes(0, &young) == swashm_execbytes(0, 0));
    expect(swashm_instancebytes(mem, &young) == swashm_instancebytes(mem, 0));

    swashm_ExternType b = {};
    expect(swashm_externbytes(0, 0) == -1);
    expect(swashm_externbytes(&b, 0) == -1);
    b.kind = 99;
    expect(swashm_externbytes(&b, 0) == -1);
    expect(swashm_externbytes(&ft, &bad) == -1);
    b = ft;
    b.sig.nparams = SWASHM_MAXPARAMS + 1;
    expect(swashm_externbytes(&b, 0) == -1);
    b = ft;
    b.sig.params = 0;
    expect(swashm_externbytes(&b, 0) == -1);
    b = ft;
    b.sig.nresults = -1;
    expect(swashm_externbytes(&b, 0) == -1);
    b = ft;
    b.kind = SWASHM_EXTERN_TAG;             // a tag's type has no results
    expect(swashm_externbytes(&b, 0) == -1);
    b = tabletype(SWASHM_I32, 1, 0, 0);
    expect(swashm_externbytes(&b, 0) == -1);
    swashm_Config small = {};
    small.tableelems = 10;
    small.mempages   = 4;
    b = tabletype(SWASHM_FUNCREF, 11, 0, 0);
    expect(swashm_externbytes(&b, &small) == -1);
    b = tabletype(SWASHM_FUNCREF, 10, 0, 0);
    expect(swashm_externbytes(&b, &small) > 0);
    b = tabletype(SWASHM_FUNCREF, 5, 4, 1);
    expect(swashm_externbytes(&b, 0) == -1);
    b = tabletype(SWASHM_FUNCREF, 1, 0, 0);
    b.flags = SWASHM_MUTABLE;
    expect(swashm_externbytes(&b, 0) == -1);
    b = memtype(5, 0, 0);
    expect(swashm_externbytes(&b, &small) == -1);
    b = memtype(2, 1, 1);
    expect(swashm_externbytes(&b, 0) == -1);
    b = memtype(1, 2, 1);
    b.flags |= SWASHM_SHARED;
    expect(swashm_externbytes(&b, 0) == -1);
    b = globaltype(SWASHM_I32, 0);
    b.flags = SWASHM_HASMAX;
    expect(swashm_externbytes(&b, 0) == -1);

    // Types the constructors refuse, but for a concrete reference's
    // index, which needs a store
    swashm_Type junk[] = {
        0, 0x55, 0x1234, SWASHM_FUNCREF | (swashm_Type)1<<32,
        SWASHM_I32 | SWASHM_NONNULL,
    };
    for (i32 i = 0; i < countof(junk); i++) {
        b = globaltype(junk[i], 0);
        expect(swashm_externbytes(&b, 0) == -1);
        b = ft;
        b.sig.params = junk + i;
        expect(swashm_externbytes(&b, 0) == -1);
        b.sig.params  = &i32t;
        b.sig.results = junk + i;
        expect(swashm_externbytes(&b, 0) == -1);
        b = tt;
        b.sig.params = junk + i;
        expect(swashm_externbytes(&b, 0) == -1);
        b = tabletype(junk[i], 1, 0, 0);
        expect(swashm_externbytes(&b, 0) == -1);
    }
    swashm_Type conc = SWASHM_CONCRETE | 1 | (swashm_Type)5<<32;
    b = globaltype(conc, 0);
    expect(swashm_externbytes(&b, 0) > 0);
    b = tabletype(conc, 1, 0, 0);
    expect(swashm_externbytes(&b, 0) > 0);

    // A module whose own memory or table its config refuses (SWASHM_LIMIT)
    swashm_Config caps = {};
    caps.mempages = 1;
    expect(swashm_instancebytes(mem, &caps) == -1);
    caps.mempages = 2;
    expect(swashm_instancebytes(mem, &caps) > 0);
    caps.tableelems = 999;
    expect(swashm_instancebytes(table, &caps) == -1);
    caps.tableelems = 1000;
    expect(swashm_instancebytes(table, &caps) > 0);
}

// exnbound as swashm.h and §3.8 state it, recomputed separately.
static i64 regionexnref(i64 l, i32 slots, i64 roots)
{
    i64 t = 8*(roots + l/32);
    t = t>l ? t : l;
    t = t>65536 ? t : 65536;
    i64 b    = l + t;
    i64 size = 16 + 8*(i64)slots;
    i64 nb   = 0;
    for (i32 k = 0; k < EXN_NCLASS; k++) {
        i64 c = exnclasses[k];
        nb += b/(16384/c*c) + 1;
        if (c >= size) {
            break;
        }
    }
    i64 n  = l/32 + t/16;
    i64 r  = nb*(16384 + 15);
    i64 ns[] = {n, n, nb, nb, nb, l/32};
    i64 sz[] = {(i64)sizeof(ExnSlot), 4, (i64)sizeof(u8 *), 1, 4, 8};
    for (i32 i = 0; i < 6; i++) {
        r += (4*ns[i] + 32)*sz[i] + 15*32;
    }
    return r;
}

static void regionexnbound()
{
    iz max = (iz)((uz)-1 >> 1);
    expect(swashm_exnbytes(-1, 0, 0) == -1);
    expect(swashm_exnbytes(0, -1, 0) == -1);
    expect(swashm_exnbytes(0, 0, -1) == -1);
    expect(swashm_exnbytes(0, 2*SWASHM_MAXPARAMS+1, 0) == -1);
    expect(swashm_exnbytes(0, 2*SWASHM_MAXPARAMS, 0) > 0);
    expect(swashm_exnbytes(max, 0, 0) == max);
    expect(swashm_exnbytes(0, 0, max) == max);

    // Prospero's typical heap: a few small exceptions
    expect(swashm_exnbytes(1024, 1, 0) < 1<<20);
    expect(swashm_exnbytes(1024, 1, 0) == swashm_exnbytes(1024, 1, 8160));

    static i64 const lives[]  = {0, 1, 1000, 65536, 100000, 1<<20, 1<<26};
    static i32 const slotss[] = {0, 1, 2, 4, 14, 100, 1000, 2000};
    static i64 const rootss[] = {0, 100, 8192, 100000, 1<<22};
    for (i32 i = 0; i < countof(lives); i++) {
        for (i32 j = 0; j < countof(slotss); j++) {
            for (i32 k = 0; k < countof(rootss); k++) {
                iz  l = (iz)lives[i];       // swashm_Size: 32-bit hosts
                i32 n = slotss[j];
                iz  r = (iz)rootss[k];
                iz  e = swashm_exnbytes(l, n, r);
                i64 w = regionexnref(l, n, r);  // saturated at max
                expect(e == (w<max ? w : max));
                expect(e <= swashm_exnbytes(2*l+1, n, r));
                expect(e <= swashm_exnbytes(l, n, 2*r+1));
                if (n < 2000) {
                    expect(e <= swashm_exnbytes(l, n+1, r));
                }
            }
        }
    }
}

struct RegionCase {
    swashm_Module *m;
    b32            calls;       // no exceptions: calls must take nothing
};

// One exec and one instance of m with its imports made by the host, in
// a region of exactly the sum of their bounds, at each base offset, the
// exec made first or last. Then calls of every export, with zero
// arguments, take nothing.
static void regiongrid(RegionCase rc, b32 hook)
{
    swashm_Module *m = rc.m;
    for (i32 off = 0; off < 16; off++) {
        unit_regionused = 0;
        RegionHook        h  = {};
        swashm_Config     c  = {};
        swashm_ExecConfig xc = regionxc();
        if (hook) {
            c.alloc    = regionhook;
            c.allocctx = &h;
        }
        iz n   = swashm_importcount(m);
        iz sum = swashm_storebytes() + swashm_execbytes(&xc, &c);
        iz ib  = swashm_instancebytes(m, &c);
        expect(ib > 0);
        sum += ib;
        for (iz i = 0; i < n; i++) {
            swashm_ExternType t = swashm_importinfo(m, i).type;
            iz e = swashm_externbytes(&t, &c);
            expect(e > 0);
            sum += e;
        }
        swashm_Arena  r = regionat(sum, off);
        swashm_Store *s = swashm_newstore(&r, &c);
        expect(s != 0);
        if (!s) {
            continue;
        }
        swashm_Exec  *x = off&1 ? swashm_newexec(s, &xc) : 0;
        swashm_Extern imports[16] = {};
        expect(n <= countof(imports));
        for (iz i = 0; i < n && i < countof(imports); i++) {
            swashm_ExternType t = swashm_importinfo(m, i).type;
            imports[i] = regionextern(s, &t);
            expect(imports[i].as.ptr != 0);
        }
        x = x ? x : swashm_newexec(s, &xc);
        expect(x != 0);
        swashm_Result res = x ? swashm_instantiate(x, m, imports, n)
                              : swashm_Result{};
        expect(res.status == SWASHM_OK);

        byte *beg = s->region.beg;
        byte *end = s->region.end;
        for (iz i = 0; rc.calls && res.instance; i++) {
            swashm_Extern e = swashm_exportat(res.instance, i);
            if (!e.kind) {
                break;
            } else if (e.kind != SWASHM_EXTERN_FUNC) {
                continue;
            }
            swashm_Signature g = swashm_signature(swashm_functypeof(e.as.func));
            swashm_Val       args[8] = {};
            swashm_Val       out[8]  = {};
            for (i32 k = 0; k < g.nparams && k < 8; k++) {
                args[k] = valtyped(g.params[k]);
            }
            swashm_setfuel(x, 100000);
            swashm_call(x, e.as.func, args, g.nparams, out, g.nresults);
        }
        expect(s->region.beg==beg && s->region.end==end);
        if (hook) {
            swashm_release(s);
            expect(!h.live);
        }
    }
}

// The shared lists' amortization: hundreds of distinct host types (the
// type registry), exnref globals and tables (the heap's root lists),
// instances adding types and roots, and a linker, interleaved, all in a
// region of exactly the sum of their bounds.
static iz regionmany(swashm_Store *s, swashm_Exec *x, swashm_Linker *l,
                     swashm_Module *sub, swashm_Module *exn)
{
    swashm_Type       kinds[] = {SWASHM_I32, SWASHM_I64, SWASHM_F32,
                                 SWASHM_F64};
    swashm_Type       i32t    = SWASHM_I32;
    swashm_ExternType gx      = globaltype(SWASHM_EXNREF, 1);
    swashm_ExternType tx      = tabletype(SWASHM_EXNREF, 3, 0, 0);
    iz                sum     = 0;
    i32               i       = 0;
    for (i32 len = 0; len <= 4; len++) {
        for (i32 code = 0; code < 1<<(2*len); code++, i++) {
            swashm_Type p[4];
            for (i32 k = 0; k < len; k++) {
                p[k] = kinds[code>>(2*k) & 3];
            }
            swashm_ExternType ft = {};
            ft.kind = SWASHM_EXTERN_FUNC;
            ft.sig  = swashm_Signature{p, &i32t, len, 1};
            u8 name[16];
            i32 nlen = 0;
            name[nlen++] = 'f';
            for (i32 v = i; v || nlen==1; v /= 10) {
                name[nlen++] = (u8)('0' + v%10);
            }
            if (!s) {
                sum += swashm_externbytes(&ft, 0) + 1 + nlen;
                sum += i%3 ? 0 : swashm_externbytes(&gx, 0) +
                                 swashm_externbytes(&tx, 0);
                sum += i%8 ? 0 : swashm_instancebytes(sub, 0) +
                                 swashm_instancebytes(exn, 0);
                continue;
            }
            swashm_Extern f = regionextern(s, &ft);
            expect(f.as.func != 0);
            expect(!swashm_define(l, swashm_Str{(u8 *)"m", 1},
                                  swashm_Str{name, nlen}, f));
            if (!(i % 3)) {
                expect(regionextern(s, &gx).as.global != 0);
                expect(regionextern(s, &tx).as.table != 0);
            }
            if (!(i % 8)) {
                expect(swashm_instantiate(x, sub, 0, 0).status == SWASHM_OK);
                expect(swashm_instantiate(x, exn, 0, 0).status == SWASHM_OK);
            }
        }
    }
    return sum + swashm_linkerbytes(i, 0);
}

static void regionamortize(swashm_Module *sub, swashm_Module *exn)
{
    swashm_ExecConfig xc  = regionxc();
    iz                sum = swashm_storebytes() + swashm_execbytes(&xc, 0) +
                            regionmany(0, 0, 0, sub, exn);
    for (i32 off = 0; off < 16; off += 5) {
        unit_regionused = 0;
        swashm_Arena   r = regionat(sum, off);
        swashm_Store  *s = swashm_newstore(&r, 0);
        swashm_Exec   *x = s ? swashm_newexec(s, &xc) : 0;
        swashm_Linker *l = x ? swashm_newlinker(s) : 0;
        expect(l != 0);
        if (l) {
            regionmany(s, x, l, sub, exn);
            expect(s->ntypes>=341 && s->exns.ntables==114+43);
        }
    }
}

// Exceptions held in a table that is overwritten with ever other sizes,
// kept sparsely so every block of a class stays partly live: the heap
// stays within swashm_exnbytes of its most live bytes.
static void regionfrag(swashm_Module *m)
{
    static i32 const plan[][2] = {      // {tag, keep every}
        {0, 16}, {3, 2}, {1, 4}, {2, 8}, {0, 3}, {3, 5}, {1, 7}, {2, 2},
        {3, 3}, {0, 1}, {3, 1},
    };
    iz live = 4096*(32 + 16*14) + 512;
    for (i32 off = 0; off < 16; off += 9) {
        unit_regionused = 0;
        swashm_ExecConfig xc  = regionxc();
        iz                sum = swashm_storebytes() +
                                swashm_execbytes(&xc, 0) +
                                swashm_instancebytes(m, 0) +
                                swashm_exnbytes(live, 14, 4096 + 16);
        swashm_Arena  r = regionat(sum, off);
        swashm_Store *s = swashm_newstore(&r, 0);
        swashm_Exec  *x = s ? swashm_newexec(s, &xc) : 0;
        swashm_Result o = x ? swashm_instantiate(x, m, 0, 0) : swashm_Result{};
        expect(o.status == SWASHM_OK);
        if (o.status) {
            continue;
        }
        swashm_Instance *in    = o.instance;
        swashm_Func     *reset = swashm_export(in, swashm_str("reset")).as.func;
        swashm_Func     *fill  = swashm_export(in, swashm_str("fill")).as.func;
        i32 bad = 0;
        for (i32 i = 0; i < countof(plan); i++) {
            swashm_Val zero    = vali32(0);
            swashm_Val args[3] = {vali32(plan[i][0]),
                                  vali32(4096*plan[i][1]),
                                  vali32(plan[i][1])};
            bad += swashm_call(x, reset, &zero, 1, 0, 0).status != SWASHM_OK;
            bad += swashm_call(x, fill, args, 3, 0, 0).status != SWASHM_OK;
        }
        expect(!bad);
        expect(s->exns.ncollect > 10);
    }
}

// A failed exnroom keeps only completed doublings: the slot table and
// its marks whole or not at all, then the block lists.
static void regionrewind(swashm_Module *steady)
{
    unit_regionused = 0;
    swashm_Arena  r = regionat(4<<20, 0);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = s ? swashm_newexec(s, 0) : 0;
    swashm_ExternType ht = swashm_importinfo(steady, 0).type;
    swashm_Extern     hf = x ? regionextern(s, &ht) : swashm_Extern{};
    swashm_Result     o  = hf.as.ptr ? swashm_instantiate(x, steady, &hf, 1)
                                     : swashm_Result{};
    expect(o.status == SWASHM_OK);
    if (o.status) {
        return;
    }
    swashm_Tag *tag = swashm_export(o.instance, swashm_str("e")).as.tag;
    ExnHeap    *h   = &s->exns;
    swashm_Val  v   = vali32(1);
    expect(!h->capslots && !h->capblocks);

    char *beg   = s->region.beg;
    char *end   = s->region.end;
    iz    slots = 16*(iz)sizeof(ExnSlot);
    s->region.end = beg + 15 + slots + 15;      // no room for the marks
    expect(!swashm_newexn(s, tag, &v, 1));
    expect(s->region.beg==beg && !h->capslots);

    s->region.end = beg + 15 + slots + 15 + 64 + 15 + 8;  // not the blocks
    expect(!swashm_newexn(s, tag, &v, 1));
    expect(h->capslots==16 && !h->capblocks);
    expect(s->region.beg>beg && s->region.beg<=beg + 15 + slots + 15 + 64);
    char *kept = s->region.beg;

    s->region.end = kept + 15 + 16*(iz)sizeof(u8 *) + 15 + 16;   // nor empty
    expect(!swashm_newexn(s, tag, &v, 1));
    expect(s->region.beg==kept && !h->capblocks);

    s->region.end = end;
    expect(swashm_newexn(s, tag, &v, 1) != 0);
    expect(h->capblocks==16 && h->nblocks==1);
}

// A region full of live exceptions: each throw finds room only by a
// collection, which frees the last one, so a throw costs as much as the
// heap takes to go through, payloads and all. The count of steps (§9.5)
// says whether the fuel pays for that, and the debt what it still owes.
static void regionfull(swashm_Module *m)
{
    unit_regionused = 0;
    swashm_ExecConfig xc = regionxc();
    swashm_Arena  r = regionat(1<<20, 0);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = s ? swashm_newexec(s, &xc) : 0;
    swashm_Result o = x ? swashm_instantiate(x, m, 0, 0) : swashm_Result{};
    expect(o.status == SWASHM_OK);
    if (o.status) {
        return;
    }
    swashm_Instance *in   = o.instance;
    swashm_Func     *keep = swashm_export(in, swashm_str("keep")).as.func;
    swashm_Func     *drop = swashm_export(in, swashm_str("drop")).as.func;
    swashm_Table    *kept = swashm_export(in, swashm_str("kept")).as.table;
    i32 live = -1;
    for (; !o.status && live<4000; live++) {
        swashm_Val i = vali32(live + 1);
        o = swashm_call(x, keep, &i, 1, 0, 0);
    }
    expect(o.status==SWASHM_OOM && live>1000);
    swashm_Val null = {};
    null.type = SWASHM_EXNREF;
    expect(swashm_tableset(kept, 0, null) == SWASHM_OK);

    ExnHeap   *h = &s->exns;
    swashm_Val n = vali32(20);
    i64        c = h->ncollect;
    swashm_setfuel(x, SWASHM_FUELMAX);
    swashm_teststeps();
    o = swashm_call(x, drop, &n, 1, 0, 0);
    swashm_TestSteps t    = swashm_teststeps();
    i64              fuel = SWASHM_FUELMAX - swashm_fuel(x);
    expect(o.status==SWASHM_OK && h->ncollect>=c+20);
    expect(t.steps>20*30*(live - 1) && !t.debt && !t.types && !t.init);
    expect(t.steps <= SWASHM_STEPFUEL*fuel + SWASHM_STEPBASE);

    // Stopped with a collection made and paid in part, then resumed
    n = vali32(1);
    swashm_setfuel(x, 1000);
    o = swashm_call(x, drop, &n, 1, 0, 0);
    t = swashm_teststeps();
    expect(o.status==SWASHM_OUTOFFUEL && o.resumable && !swashm_fuel(x));
    expect(t.debt==x->debt && o.need>t.debt);
    expect(t.debt+1000 > 30*(live - 1)/EXN_WORKFUEL);
    expect(t.steps <= SWASHM_STEPFUEL*(1000 + t.debt) + SWASHM_STEPBASE);
    fuel = t.debt;
    swashm_setfuel(x, SWASHM_FUELMAX);
    expect(swashm_resume(x).status == SWASHM_OK);
    t = swashm_teststeps();
    expect(t.debt==-fuel && t.steps<100);
}

// An outermost call first collects what the host made and dropped, once
// past the threshold, charging nothing; stale and forged words are
// refused after a collection.
static void regionsettle(swashm_Module *steady)
{
    unit_regionused = 0;
    swashm_Arena  r = regionat(4<<20, 0);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = s ? swashm_newexec(s, 0) : 0;
    swashm_ExternType ht = swashm_importinfo(steady, 0).type;
    swashm_Extern     hf = x ? regionextern(s, &ht) : swashm_Extern{};
    swashm_Result     o  = hf.as.ptr ? swashm_instantiate(x, steady, &hf, 1)
                                     : swashm_Result{};
    expect(o.status == SWASHM_OK);
    if (o.status) {
        return;
    }
    swashm_Instance *inst  = o.instance;
    swashm_Tag      *tag   = swashm_export(inst, swashm_str("e")).as.tag;
    swashm_Func     *ok    = swashm_export(inst, swashm_str("ok")).as.func;
    swashm_Func     *thr   = swashm_export(inst, swashm_str("throw")).as.func;
    swashm_Func     *take  = swashm_export(inst, swashm_str("takeexn")).as.func;
    ExnHeap         *h     = &s->exns;
    swashm_Val       v     = vali32(1);
    swashm_Val       res   = {};

    swashm_setfuel(x, 1000);
    expect(swashm_call(x, ok, 0, 0, &res, 1).status == SWASHM_OK);
    i64 cost = 1000 - swashm_fuel(x);

    i64 n0 = h->ncollect;
    u64 w  = 0;
    for (i32 i = 0; i<100000 && h->allocated<=EXN_MINTHRESH; i++) {
        w = swashm_newexn(s, tag, &v, 1);
    }
    expect(w && h->allocated>EXN_MINTHRESH && h->ncollect==n0);
    expect(swashm_exntag(s, w) == tag);
    swashm_setfuel(x, 1000);
    expect(swashm_call(x, ok, 0, 0, &res, 1).status == SWASHM_OK);
    expect(h->ncollect==n0+1 && !h->allocated);
    expect(1000 - swashm_fuel(x) == cost);
    expect(!swashm_exntag(s, w));

    // A nested call doesn't collect, nor does one below the threshold
    expect(swashm_call(x, ok, 0, 0, &res, 1).status == SWASHM_OK);
    expect(h->ncollect == n0+1);

    // Nor does an outermost call of a host function, where no Wasm
    // runs: the host's words stay valid until Wasm next runs
    swashm_Val hv = vali32(0);
    for (i32 i = 0; i<100000 && h->allocated<=EXN_MINTHRESH; i++) {
        w = swashm_newexn(s, tag, &v, 1);
    }
    expect(w && h->allocated>EXN_MINTHRESH);
    expect(swashm_call(x, hf.as.func, &hv, 1, &res, 1).status == SWASHM_OK);
    u64 raw[1] = {0};
    expect(swashm_callraw(x, hf.as.func, raw, 1).status == SWASHM_OK);
    expect(h->ncollect==n0+1 && swashm_exntag(s, w)==tag);
    expect(swashm_call(x, ok, 0, 0, &res, 1).status == SWASHM_OK);
    expect(h->ncollect==n0+2 && !swashm_exntag(s, w));

    // An uncaught exception's word goes stale once its exec runs again
    // and a collection follows; a forged word never names anything
    v = vali32(4);
    o = swashm_call(x, thr, &v, 1, 0, 0);
    expect(o.status==SWASHM_EXCEPTION && swashm_exntag(s, o.exn)==tag);
    w = o.exn;
    expect(swashm_call(x, ok, 0, 0, &res, 1).status == SWASHM_OK);
    swashm_testcollect(s);
    expect(!swashm_exntag(s, w));
    u64 words[] = {w, w + ((u64)1<<32), (u64)(h->nslots + 5)<<2 | 3, w ^ 1};
    for (i32 i = 0; i < countof(words); i++) {
        swashm_Val a = {};
        a.type   = SWASHM_EXNREF;
        a.as.ref = words[i];
        expect(swashm_call(x, take, &a, 1, &res, 1).status == SWASHM_BADCALL);
    }
}


// The host import of rhostloop: an exception of tag (i32) holding its
// argument, and another made and dropped; with yield, it first yields
// after making the dropped one, and makes the result when resumed.
struct HostLoop {
    swashm_Store *s;
    swashm_Tag   *tag;
    b32           yield;
};

static i32 hostloopmk(swashm_Call *c)
{
    HostLoop  *hl = (HostLoop *)c->user;
    swashm_Val v  = vali32((i32)c->slots[0]);
    if (!c->resumed) {
        if (!swashm_newexn(hl->s, hl->tag, &v, 1)) {
            return swashm_trap(c, swashm_str("full"));
        } else if (hl->yield) {
            return SWASHM_YIELDED;
        }
    }
    c->slots[0] = swashm_newexn(hl->s, hl->tag, &v, 1);
    return c->slots[0] ? SWASHM_OK : swashm_trap(c, swashm_str("full"));
}

// One long call looping over a host function whose exceptions it drops,
// directly or across yields and resumes: the heap stays within the bound
// of its peak live exceptions, since a host function's return collects
// once they pass the threshold, and its result survives as a root.
static void regionhostloop(swashm_Module *m)
{
    for (b32 yield = 0; yield < 2; yield++) {
        unit_regionused = 0;
        swashm_Arena  r = regionat(8<<20, 0);
        swashm_Store *s = swashm_newstore(&r, 0);
        swashm_Exec  *x = s ? swashm_newexec(s, 0) : 0;
        swashm_Type   p = SWASHM_I32;
        swashm_Type   e = SWASHM_EXNREF;
        swashm_FuncType *tt = x ? swashm_newfunctype(s, &p, 1, 0, 0) : 0;
        swashm_FuncType *ft = tt ? swashm_newfunctype(s, &p, 1, &e, 1) : 0;
        HostLoop hl = {s, tt ? swashm_newtag(s, tt) : 0, yield};
        swashm_Extern mk = {};
        mk.kind    = SWASHM_EXTERN_FUNC;
        mk.as.func = ft && hl.tag ? swashm_newfunc(s, ft, hostloopmk, &hl)
                                  : 0;
        swashm_Result o = mk.as.func ? swashm_instantiate(x, m, &mk, 1)
                                     : swashm_Result{};
        expect(o.status == SWASHM_OK);
        if (o.status) {
            return;
        }
        swashm_Func *loop = swashm_export(o.instance,
                                          swashm_str("loop")).as.func;
        ExnHeap     *h    = &s->exns;
        char        *beg  = s->region.beg;
        i64          n0   = h->ncollect;
        i32          n    = yield ? 30000 : 200000;
        swashm_Val   a    = vali32(n);
        swashm_Val   res  = {};
        swashm_setfuel(x, SWASHM_FUELMAX);
        swashm_teststeps();
        o = swashm_call(x, loop, &a, 1, &res, 1);
        for (i32 i = 0; o.status==SWASHM_YIELDED && i<n; i++) {
            o = swashm_resume(x);
        }
        swashm_TestSteps t = swashm_teststeps();
        expect(o.status == SWASHM_OK);
        expect(h->ncollect > n0);
        // What h does is the host's, but its collections are paid for
        i64 fuel = SWASHM_FUELMAX - swashm_fuel(x);
        expect(t.host>n && !t.refill && !t.debt);
        expect(t.steps > 1024*(h->ncollect - n0));
        expect(t.steps <= SWASHM_STEPFUEL*fuel + SWASHM_STEPBASE);
        // At most four of 48 bytes: the local, the result, the dropped
        // one and the new one, in two exec and pin roots
        expect(s->region.beg-beg <= swashm_exnbytes(4*48, 1, 4));
        swashm_Val arg = {};
        expect(swashm_exntag(s, res.as.ref) == hl.tag);
        expect(swashm_exnargs(s, res.as.ref, &arg, 1)==1 && arg.as.i32==1);
    }
}

// The host import of rthrows: more exceptions, all dropped, than the
// heap's threshold allows.
struct HostMake {
    swashm_Store *s;
    swashm_Tag   *tag;
};

static b32 makegarbage(HostMake *hm)
{
    b32 ok = 1;
    for (i32 i = 0; ok && i<=EXN_MINTHRESH/EXN_HEADER; i++) {
        ok = swashm_newexn(hm->s, hm->tag, 0, 0) != 0;
    }
    return ok;
}

static i32 hostmake(swashm_Call *c)
{
    return makegarbage((HostMake *)c->user)
           ? SWASHM_OK : swashm_trap(c, swashm_str("full"));
}

// The host's garbage is collected where a host function returns, which its
// caller pays for, and at an outermost call, where nobody does. That
// empties the blocks, which throws then have to fill with free cells
// again: more than a throw could pay for, so what follows a collection
// that nobody paid for is counted apart (§9.5's refill).
static void regionrefill(swashm_Module *m)
{
    unit_regionused = 0;
    swashm_Arena     r  = regionat(4<<20, 0);
    swashm_Store    *s  = swashm_newstore(&r, 0);
    swashm_Exec     *x  = s ? swashm_newexec(s, 0) : 0;
    swashm_FuncType *ft = x ? swashm_newfunctype(s, 0, 0, 0, 0) : 0;
    HostMake         hm = {s, 0};
    swashm_Extern    mk = {};
    mk.kind    = SWASHM_EXTERN_FUNC;
    mk.as.func = ft ? swashm_newfunc(s, ft, hostmake, &hm) : 0;
    swashm_Result o = mk.as.func ? swashm_instantiate(x, m, &mk, 1)
                                 : swashm_Result{};
    expect(o.status == SWASHM_OK);
    if (o.status) {
        return;
    }
    hm.tag = swashm_export(o.instance, swashm_str("e")).as.tag;
    swashm_Func *throws = swashm_export(o.instance,
                                        swashm_str("throws")).as.func;
    ExnHeap    *h = &s->exns;
    swashm_Val  n = vali32(100);
    swashm_setfuel(x, SWASHM_FUELMAX);
    swashm_teststeps();
    o = swashm_call(x, throws, &n, 1, 0, 0);
    swashm_TestSteps t    = swashm_teststeps();
    i64              fuel = SWASHM_FUELMAX - swashm_fuel(x);
    expect(o.status==SWASHM_OK && h->ncollect==100);
    expect(!t.refill && !t.debt);
    expect(t.steps>100*1024 && t.steps<=SWASHM_STEPFUEL*fuel);

    expect(makegarbage(&hm));
    n = vali32(1);
    swashm_teststeps();
    expect(swashm_call(x, throws, &n, 1, 0, 0).status == SWASHM_OK);
    expect(h->ncollect==102 && swashm_teststeps().refill==exnrefill());
}

// The region bounds the objects that an initializer makes, not the
// module's size: the steps of an instantiation, which nobody pays for,
// against what it took (§9.5). First the cage has to grow for them, then
// it has room, since the first ones are dead.
static void regioninit(swashm_Module *m)
{
    unit_regionused = 0;
    swashm_Arena  r = regionat(4<<20, 0);
    swashm_Store *s = swashm_newstore(&r, 0);
    swashm_Exec  *x = s ? swashm_newexec(s, 0) : 0;
    expect(x);
    for (i32 i = 0; x && i<2; i++) {
        swashm_teststeps();
        expect(swashm_instantiate(x, m, 0, 0).status == SWASHM_OK);
        swashm_TestSteps t = swashm_teststeps();
        expect(!t.steps && t.init>8*countof(rinit)+SWASHM_STEPBASE);
        expect(t.took>800000 && t.took<1000000);
        expect(t.init <= 8*countof(rinit) + 2*t.took + SWASHM_STEPBASE);
        s->gc.nglobals = 0;
        expect(swashm_testgc(s).livebytes == 0);
    }
}


// The steady state: one store, its region exactly the bounds' sum, under
// a million mixed calls of every outcome (unit_steady).

enum {
    SF_OK, SF_TRAP, SF_THROW, SF_THROWBIG, SF_CATCHREF, SF_KEEP, SF_RETHROW,
    SF_DEEP, SF_SPIN, SF_CALLHOST, SF_CALLHOSTCATCH, SF_TAKEEXN,
    SF_INTTHROW, SF_WIDE, SF_N
};
static char const *const steadynames[SF_N] = {
    "ok", "trap", "throw", "throwbig", "catchref", "keep", "rethrow",
    "deep", "spin", "callhost", "callhostcatch", "takeexn",
    "intthrow", "wide",
};

enum : i64 { STEADY_LIVE = 2048, STEADY_ROOTS = 64 };

struct Steady {
    swashm_Store    *s;
    swashm_Exec     *x;
    swashm_Exec     *x2;            // held at a yield, for nested resumes
    swashm_Exec     *x3;            // one stack slot: EXHAUSTED at entry
    swashm_Tag      *tag;
    swashm_Func     *f[SF_N];
    b32              x2held;
    u64              lastexn;
    i64              count[SWASHM_BADCALL+1];
    i64              reentry;       // EXHAUSTED for reentry depth
    i64              resumedeep;    // EXHAUSTED resuming x2, still held
    i64              entry;         // EXHAUSTED at swashm_call's entry
    i64              intthrow;      // INTERRUPTED at a throw
    i64              fuelthrow;     // OUTOFFUEL at a throw
    swashm_Val       out[2];        // results: live until a resume ends
    u64              raw[2];        // likewise, swashm_callraw's slots
};

static u64 steadyrand(u64 *rng)
{
    *rng = *rng*0x3243f6a8885a308d + 1;
    return *rng >> 16;
}

// The host import, by its argument: every way a host function ends.
static i32 steadyhost(swashm_Call *c)
{
    Steady    *st   = (Steady *)c->user;
    i32        mode = (i32)c->slots[0];
    swashm_Val v    = vali32(1);
    swashm_Val r    = {};
    swashm_Result n = {};
    c->slots[0] = (u64)mode;
    switch (mode) {
    case 1:
        return swashm_trap(c, swashm_str("host"));
    case 2:                                 // made and dropped
        swashm_newexn(st->s, st->tag, &v, 1);
        return SWASHM_OK;
    case 3: {
        u64 w = swashm_newexn(st->s, st->tag, &v, 1);
        return w ? swashm_throw(c, w) : swashm_trap(c, swashm_str("full"));
    }
    case 4:
        return SWASHM_LIMIT;                // passed on
    case 5:                                 // a nested call when resumed
        if (!c->resumed) {
            return SWASHM_YIELDED;
        }
        n = swashm_call(c->exec, st->f[SF_OK], 0, 0, &r, 1);
        st->reentry += n.status == SWASHM_EXHAUSTED;
        return n.status;
    case 6:
        return c->resumed ? SWASHM_OK : SWASHM_OUTOFFUEL;
    case 7:                                 // resume the other exec
        if (!st->x2held) {
            return SWASHM_OK;
        }
        n = swashm_resume(st->x2);
        st->x2held = st->x2->state == EXEC_SUSPENDED;
        st->resumedeep += n.status==SWASHM_EXHAUSTED && st->x2held;
        if (n.status == SWASHM_EXCEPTION) {
            return swashm_throw(c, n.exn);
        }
        return n.status;
    case 8:
        return 77;                          // not a status: a trap
    case 9:
        swashm_interrupt(c->exec);
        return SWASHM_OK;
    case 10:                                // rethrown at the call site
        v = vali32(3);
        return swashm_call(c->exec, st->f[SF_THROW], &v, 1, 0, 0).status;
    case 11:                                // case 7 at reentry depth:
        v = vali32(7);                      //   x2 stays suspended
        return swashm_call(c->exec, st->f[SF_CALLHOST], &v, 1, &r, 1).status;
    }
    return SWASHM_OK;
}

// x3's config: one stack slot, so that a call with two fails its entry
// check.
static swashm_ExecConfig steadyx3()
{
    swashm_ExecConfig xc = {};
    xc.stack  = sizeof(u64);
    xc.frames = 1;
    return xc;
}

// The region steadynew's store takes.
static iz steadybytes(swashm_Module *m, swashm_Config *c)
{
    swashm_ExecConfig xc = regionxc();
    swashm_ExecConfig x3 = steadyx3();
    swashm_ExternType ht = swashm_importinfo(m, 0).type;
    return swashm_storebytes() + 2*swashm_execbytes(&xc, c) +
           swashm_execbytes(&x3, c) +
           swashm_externbytes(&ht, c) + swashm_instancebytes(m, c) +
           swashm_exnbytes(STEADY_LIVE, 4, STEADY_ROOTS);
}

static b32 steadynew(Steady *st, swashm_Module *m, i32 off)
{
    *st = {};
    swashm_Config c = {};
    c.reentry = 2;
    swashm_ExecConfig xc = regionxc();
    swashm_Arena      r  = regionat(steadybytes(m, &c), off);
    swashm_Store     *s  = swashm_newstore(&r, &c);
    swashm_Exec      *x  = s ? swashm_newexec(s, &xc) : 0;
    swashm_Exec      *x2 = x ? swashm_newexec(s, &xc) : 0;
    swashm_ExecConfig sx = steadyx3();
    swashm_Exec      *x3 = x2 ? swashm_newexec(s, &sx) : 0;
    swashm_ExternType ht = swashm_importinfo(m, 0).type;
    swashm_Signature  g  = ht.sig;
    swashm_FuncType  *ft = x3 ? swashm_newfunctype(s, g.params, g.nparams,
                                                   g.results, g.nresults) : 0;
    swashm_Extern hf = {};
    hf.kind    = SWASHM_EXTERN_FUNC;
    hf.as.func = ft ? swashm_newfunc(s, ft, steadyhost, st) : 0;
    swashm_Result o = hf.as.func ? swashm_instantiate(x, m, &hf, 1)
                                 : swashm_Result{};
    expect(o.status == SWASHM_OK);
    if (o.status) {
        return 0;
    }
    st->s   = s;
    st->x   = x;
    st->x2  = x2;
    st->x3  = x3;
    st->tag = swashm_export(o.instance, swashm_str("e")).as.tag;
    for (i32 i = 0; i < SF_N; i++) {
        st->f[i] = swashm_export(o.instance, cstr(steadynames[i])).as.func;
        expect(st->f[i] != 0);
    }
    return 1;
}

static swashm_Result steadycall(Steady *st, swashm_Exec *x, i32 f,
                                swashm_Val *args, i32 nargs)
{
    swashm_Signature g = swashm_signature(swashm_functypeof(st->f[f]));
    swashm_Result    o = swashm_call(x, st->f[f], args, nargs, st->out,
                                     g.nresults);
    st->count[o.status]++;
    return o;
}

// One outermost call and what follows its stops: resumes, abandons.
static void steadystep(Steady *st, u64 *rng)
{
    u64           r    = steadyrand(rng);
    i32           k    = (i32)(r % 20);
    swashm_Val    a    = vali32((i32)((r>>8) % 12));
    swashm_Exec  *x    = st->x;
    swashm_Result o    = {};
    i64           fuel = SWASHM_FUELMAX;
    swashm_setfuel(x, fuel);
    switch (k) {
    case SF_OK: case SF_TRAP: case SF_THROWBIG: case SF_CATCHREF:
    case SF_KEEP: case SF_RETHROW:
        o = steadycall(st, x, k, 0, 0);
        break;
    case SF_THROW:
        o = steadycall(st, x, k, &a, 1);
        break;
    case SF_DEEP:
        a = vali32(0);
        o = steadycall(st, x, k, &a, 1);
        break;
    case SF_SPIN:
        fuel = 64;
        swashm_setfuel(x, fuel);
        o = steadycall(st, x, k, 0, 0);
        break;
    case SF_CALLHOST:
    case SF_CALLHOSTCATCH:
        o = steadycall(st, x, k, &a, 1);
        break;
    case SF_TAKEEXN: {
        u64 words[] = {0, st->lastexn, (r>>12)<<2 | 3};
        swashm_Val w = {};
        w.type   = SWASHM_EXNREF;
        w.as.ref = words[(r>>40) % 3];
        o = steadycall(st, x, k, &w, 1);
        break;
    }
    case 12:                                // a bad call: too many args
        o = steadycall(st, x, SF_OK, &a, 1);
        break;
    case 13:                                // hold x2 at a yield, or
        a = vali32(5);                      //   resume it outermost
        if (st->x2held) {
            o = swashm_resume(st->x2);
            st->count[o.status]++;
        } else {
            o = steadycall(st, st->x2, SF_CALLHOST, &a, 1);
        }
        st->x2held = o.resumable;
        return;
    case 14:
        a = vali32(7);
        o = steadycall(st, x, SF_CALLHOST, &a, 1);
        break;
    case 15:
        a = vali32(2);
        o = steadycall(st, x, SF_CALLHOST, &a, 1);
        break;
    case 16: {                              // the raw path, any mode
        st->raw[0] = (u64)a.as.i32;
        o = swashm_callraw(x, st->f[SF_CALLHOST], st->raw, 1);
        st->count[o.status]++;
        break;
    }
    case 17: {                              // no stack for the arguments
        swashm_Val w[2] = {};
        w[0].type = w[1].type = SWASHM_I64;
        o = steadycall(st, st->x3, SF_WIDE, w, 2);
        st->entry += o.status == SWASHM_EXHAUSTED;
        return;
    }
    case 18:                                // the interrupt a host function
        o = steadycall(st, x, SF_INTTHROW, 0, 0);   // raised, at the throw
        st->intthrow += o.status == SWASHM_INTERRUPTED;
        break;
    case 19:                                // too little fuel for a throw
        fuel = (i64)((r>>20) % 8) + 1;      //   or before it
        swashm_setfuel(x, fuel);
        a = vali32(1);
        o = steadycall(st, x, SF_THROW, &a, 1);
        st->fuelthrow += o.status == SWASHM_OUTOFFUEL;
        break;
    }
    for (i32 n = 0; o.resumable && n < 3; n++) {
        if (steadyrand(rng) % 3 == 0) {
            break;
        }
        swashm_setfuel(x, fuel);
        o = swashm_resume(x);
        st->count[o.status]++;
    }
    if (o.resumable) {
        swashm_abandon(x);
    }
    if (o.status == SWASHM_EXCEPTION) {
        st->lastexn = o.exn;
    }
}

// Run n steps from seed in a new store at off. Steps where the region
// use grew go to events, at most nevents of them; the count is returned.
// The use reaches a fixed point, but not at a set step: garbage a host
// function makes can pass the threshold within one call (swashm_newexn
// never collects), and a rare mix of size classes then takes one more
// block or slot doubling, all within the bound. So fixed > 0 allows at
// most three growths from step fixed on, and none in the last 40%.
static i32 steadyrun(Steady *st, swashm_Module *m, i32 off, u64 seed,
                     i64 n, i64 fixed, i64 *events, i32 nevents)
{
    if (!steadynew(st, m, off)) {
        return 0;
    }
    u64   rng  = seed;
    i32   ne   = 0;
    i64   late = 0;
    i64   last = -1;
    char *end  = st->s->region.end;
    for (i64 i = 0; i < n; i++) {
        char *beg = st->s->region.beg;
        steadystep(st, &rng);
        if (st->s->region.beg != beg) {
            last  = i;
            late += fixed && i>=fixed;
            if (ne < nevents) {
                events[ne++] = i;
            }
        }
    }
    expect(!st->count[SWASHM_OOM] && st->s->region.end==end);
    if (fixed) {
        expect(late<=3 && last<n - 4*n/10);
    }
    return ne;
}

// Replay to step e, then run it with the region full: a clean OOM or a
// success, the exec idle, the store usable once the room is back.
static b32 steadyreplay(swashm_Module *m, u64 seed, i64 e)
{
    unit_regionused = 0;
    Steady st;
    if (!steadynew(&st, m, 0)) {
        return 0;
    }
    u64 rng = seed;
    for (i64 i = 0; i < e; i++) {
        steadystep(&st, &rng);
    }
    char *end = st.s->region.end;
    i64   oom = st.count[SWASHM_OOM];
    st.s->region.end = st.s->region.beg;
    steadystep(&st, &rng);
    st.s->region.end = end;
    expect(st.x->state == EXEC_IDLE);
    swashm_Val res = {};
    swashm_setfuel(st.x, SWASHM_FUELMAX);
    swashm_Result o = swashm_call(st.x, st.f[SF_OK], 0, 0, &res, 1);
    expect(o.status==SWASHM_OK && res.as.i32==7);
    return st.count[SWASHM_OOM] > oom;
}

static void steadyall(swashm_Module *m, i64 n, i64 fixed)
{
    u64 seed = 0x5eed;
    i64 events[64];
    unit_regionused = 0;
    Steady st;
    i32 ne = steadyrun(&st, m, 0, seed, n, fixed, events, countof(events));
    expect(ne > 0);
    for (i32 s = SWASHM_OK; s <= SWASHM_BADCALL; s++) {
        b32 never = s==SWASHM_MALFORMED || s==SWASHM_INVALID ||
                    s==SWASHM_LINKERR   || s==SWASHM_OOM ||
                    s==SWASHM_DEBUGSTOP;    // no debug hook here
        expect(never == !st.count[s]);
    }
    expect(st.reentry > 0);
    expect(st.resumedeep>0 && st.entry>0);
    expect(st.intthrow>0 && st.fuelthrow>0);

    // Worker stores, sized exactly, at other offsets and seeds
    static i32 const offs[] = {3, 8, 13, 15};
    for (i32 i = 0; i < countof(offs); i++) {
        unit_regionused = 0;
        Steady w;
        steadyrun(&w, m, offs[i], seed + 1 + (u64)i, n/10, 0, 0, 0);
    }

    // Each growth replayed with the region full
    i32 ooms = 0;
    for (i32 i = 0; i < ne; i += ne/8 + 1) {
        ooms += steadyreplay(m, seed, events[i]);
    }
    expect(ooms > 0);
}

static void unit_region()
{
    swashm_Module *steady  = storeload(rsteady, countof(rsteady));
    swashm_Module *frag    = storeload(rfrag, countof(rfrag));
    swashm_Module *table   = storeload(rtable, countof(rtable));
    swashm_Module *exn     = storeload(rexn, countof(rexn));
    swashm_Module *sub     = storeload(rsub, countof(rsub));
    swashm_Module *mem     = storeload(rmem, countof(rmem));
    swashm_Module *imports = storeload(rimports, countof(rimports));
    swashm_Module *hostloop = storeload(rhostloop, countof(rhostloop));
    swashm_Module *full    = storeload(rfull, countof(rfull));
    swashm_Module *throws  = storeload(rthrows, countof(rthrows));
    swashm_Module *init    = storeload(rinit, countof(rinit));

    regionapi(mem, sub, table);
    regionexnbound();
    RegionCase cases[] = {
        {steady, 0}, {frag, 0}, {table, 1}, {exn, 0}, {sub, 1}, {mem, 1},
        {imports, 1},
    };
    for (i32 i = 0; i < countof(cases); i++) {
        regiongrid(cases[i], 0);
        regiongrid(cases[i], 1);
    }
    regionamortize(sub, exn);
    regionfrag(frag);
    regionrewind(steady);
    regionfull(full);
    regionsettle(steady);
    regionhostloop(hostloop);
    regionrefill(throws);
    regioninit(init);
    steadyall(steady, 20000, 0);
}

// swashm-unit steady: the long run (CTest unit-steady).
static void unit_steady()
{
    steadyall(storeload(rsteady, countof(rsteady)), 1000000, 100000);
}
