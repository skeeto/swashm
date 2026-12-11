;; multimem.wast: several memories in one instance, multi-memory (§11.4)
;;
;; runner: --level 3.0
;;
;; Memory 0 lives in run()'s registers and every other memory is read
;; from the instance on each access (the M ops), so these check that the
;; two never disagree: one memory imported as both memory 0 and memory
;; 1, written through one and read through the other, and grown through
;; memory 1, after which memory 0's registers must see the new page
;; (§17: any memory.grow reloads them). Accesses to four memories of
;; both address types alternate with swashm.yield, so every runner mode
;; stops and resumes between them, and the chunked ones at each charge.
;; Data segments name their memories, and one that traps leaves the
;; earlier ones written. memory.copy across memories of different
;; address types takes the narrower type for its length, and charges
;; n / 32 as memory.copy does, measured from inside as in fuel.wast.
;;
;; This is free and unencumbered software released into the public domain.

(module $M
  (memory (export "mem") 1 4))
(register "M" $M)

(module $X
  (import "swashm" "yield" (func $yield))
  (import "swashm" "fuel" (func $fuel (result i64)))
  (import "M" "mem" (memory $a 1 4))
  (import "M" "mem" (memory $b 1 4))
  (memory $c 1 2)
  (memory $d i64 1)
  (data (memory $c) (i32.const 0) "\0a\0b\0c\0d")
  (data (memory $d) (i64.const 8) "\11\12")
  (data $p "pq")

  (func (export "load-a") (param i32) (result i32)
    (i32.load8_u $a (local.get 0)))
  (func (export "load-c") (param i32) (result i32)
    (i32.load8_u $c (local.get 0)))
  (func (export "load-d") (param i64) (result i32)
    (i32.load8_u $d (local.get 0)))
  (func (export "alias") (param i32 i32) (result i32)
    (i32.store $b (local.get 0) (local.get 1))
    (i32.load $a (local.get 0)))
  (func (export "grow-alias") (result i32)
    (drop (memory.grow $b (i32.const 1)))
    (i32.store $b (i32.const 0x1fffc) (i32.const 77))
    (i32.add (memory.size $a) (i32.load $a (i32.const 0x1fffc))))
  (func (export "sizes") (result i64)
    (i64.add
      (i64.add (i64.extend_i32_u (memory.size $a))
               (i64.shl (i64.extend_i32_u (memory.size $b)) (i64.const 8)))
      (i64.add (i64.shl (i64.extend_i32_u (memory.size $c)) (i64.const 16))
               (i64.shl (memory.size $d) (i64.const 24)))))
  (func (export "grow-c") (param i32) (result i32)
    (memory.grow $c (local.get 0)))
  (func (export "yields") (result i32)
    (i32.store8 $c (i32.const 100) (i32.load8_u $d (i64.const 8)))
    (call $yield)
    (i32.store8 $d (i64.const 100) (i32.load8_u $c (i32.const 1)))
    (call $yield)
    (i32.store8 $a (i32.const 100) (i32.load8_u $c (i32.const 100)))
    (call $yield)
    (i32.add (i32.load8_u $a (i32.const 100))
      (i32.add (i32.load8_u $b (i32.const 100))
               (i32.load8_u $d (i64.const 100)))))
  (func (export "copy-cd") (param i32 i64 i32)
    (memory.copy $c $d (local.get 0) (local.get 1) (local.get 2)))
  (func (export "copy-dc") (param i64 i32 i32)
    (memory.copy $d $c (local.get 0) (local.get 1) (local.get 2)))
  (func (export "fill-c") (param i32 i32 i32)
    (memory.fill $c (local.get 0) (local.get 1) (local.get 2)))
  (func (export "init-d") (param i64 i32 i32)
    (memory.init $d $p (local.get 0) (local.get 1) (local.get 2)))
  (func (export "drop") (data.drop $p))
  ;; The fuel of copying n bytes from $c to $d, less that of copying 0
  (func (export "copy-cost") (param i32) (result i64)
    (local i64 i64 i64)
    (local.set 1 (call $fuel))
    (memory.copy $d $c (i64.const 0) (i32.const 0) (local.get 0))
    (local.set 2 (call $fuel))
    (memory.copy $d $c (i64.const 0) (i32.const 0) (i32.const 0))
    (local.set 3 (call $fuel))
    (i64.sub (i64.sub (local.get 1) (local.get 2))
             (i64.sub (local.get 2) (local.get 3)))))

(assert_return (invoke "load-c" (i32.const 1)) (i32.const 0x0b))
(assert_return (invoke "load-d" (i64.const 9)) (i32.const 0x12))
(assert_return (invoke "load-a" (i32.const 8)) (i32.const 0))
(assert_return (invoke "alias" (i32.const 12) (i32.const 0x12345678))
               (i32.const 0x12345678))
(assert_return (invoke "yields") (i32.const 0x2d))
(assert_return (invoke "load-c" (i32.const 100)) (i32.const 0x11))
(assert_return (invoke "sizes") (i64.const 0x01010101))
(assert_return (invoke "grow-alias") (i32.const 79))
(assert_return (invoke "sizes") (i64.const 0x01010202))
(assert_return (invoke "grow-c" (i32.const 2)) (i32.const -1))
(assert_return (invoke "grow-c" (i32.const 1)) (i32.const 1))
(assert_return (invoke "sizes") (i64.const 0x01020202))
(assert_trap (invoke "load-c" (i32.const 0x20000))
             "out of bounds memory access")
(assert_trap (invoke "load-d" (i64.const 0x10000))
             "out of bounds memory access")

;; Bulk operations across memories: n by the narrower address type
(assert_return (invoke "copy-cd" (i32.const 200) (i64.const 8)
                                 (i32.const 2)))
(assert_return (invoke "load-c" (i32.const 201)) (i32.const 0x12))
(assert_trap (invoke "copy-cd" (i32.const 200) (i64.const 0x100000008)
                               (i32.const 2))
             "out of bounds memory access")
(assert_return (invoke "copy-dc" (i64.const 0xfffc) (i32.const 0)
                                 (i32.const 4)))
(assert_return (invoke "load-d" (i64.const 0xffff)) (i32.const 0x0d))
(assert_trap (invoke "copy-dc" (i64.const 0xfffd) (i32.const 0)
                               (i32.const 4))
             "out of bounds memory access")
(assert_return (invoke "fill-c" (i32.const 0x1fffe) (i32.const 0x5a)
                                (i32.const 2)))
(assert_return (invoke "load-c" (i32.const 0x1ffff)) (i32.const 0x5a))
(assert_trap (invoke "fill-c" (i32.const 0x1ffff) (i32.const 0)
                              (i32.const 2))
             "out of bounds memory access")
(assert_return (invoke "init-d" (i64.const 0xfffe) (i32.const 0)
                                (i32.const 2)))
(assert_return (invoke "load-d" (i64.const 0xfffe)) (i32.const 0x70))
(assert_trap (invoke "init-d" (i64.const 0x100000000) (i32.const 0)
                              (i32.const 0))
             "out of bounds memory access")
(assert_return (invoke "drop"))
(assert_trap (invoke "init-d" (i64.const 0) (i32.const 0) (i32.const 1))
             "out of bounds memory access")
(assert_return (invoke "copy-cost" (i32.const 96)) (i64.const 3))

;; A data segment that traps leaves the earlier ones, in other memories
;; too, written
(assert_trap (module
  (import "M" "mem" (memory 1))
  (memory 1)
  (data (memory 0) (i32.const 50) "z")
  (data (memory 1) (i32.const 0x10000) "q"))
  "out of bounds memory access")
(assert_return (invoke $X "load-a" (i32.const 50)) (i32.const 0x7a))
