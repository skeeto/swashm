;; fuel.wast: exact fuel costs (§6.6, SWASHM_FUELVERSION 1)
;;
;; Each export measures one call. Its own body is a single region,
;; since calls do not end regions, so its entry prepays all of it
;; before the first swashm.fuel reads the fuel; the difference of the
;; two reads is exactly the callee's consumption: every non-free Wasm
;; instruction it executes (block, loop, else and end are free), the
;; locals' zeroing at zcount/4, and the dynamic charges (memory.fill,
;; memory.copy: n/32 bytes; table.fill, table.grow: n/4 elements;
;; memory.grow: 2048 per page, once the limit check has passed). Code
;; skipped by a branch costs nothing. fuelout.wast checks the same
;; schedule from outside, with --fuel.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (import "swashm" "reenter"
    (func $reenter (param funcref i32) (result i32)))
  (memory 1)
  (table $t 4 funcref)
  (elem declare func $inc)

  (func $straight (result i32)              ;; 3
    (i32.add (i32.const 1) (i32.const 2)))
  (func $countdown (param i32)              ;; 5 per iteration
    (loop $l
      (br_if $l (local.tee 0 (i32.sub (local.get 0) (i32.const 1))))))
  (func $choose (param i32) (result i32)    ;; 3 either way
    (if (result i32) (local.get 0)
      (then (i32.const 1))
      (else (i32.const 2))))
  (func $calls (result i32)                 ;; 1 + 3
    (call $straight))
  (func $brtable (param i32) (result i32)   ;; 0: 3, else 4
    (block $a
      (block $b
        (br_table $a $b (local.get 0)))
      (return (i32.const 1)))
    (i32.const 2))
  (func $dead                               ;; 1: the nops never run
    (block $b
      (br $b)
      (nop)
      (nop)))
  (func $locals                             ;; 1 + 8/4
    (local i64 i64 i64 i64 i64 i64 i64 i64)
    (nop))
  (func $fill (param i32)                   ;; 4 + n/32
    (memory.fill (i32.const 0) (i32.const 0) (local.get 0)))
  (func $copy (param i32)                   ;; 4 + n/32
    (memory.copy (i32.const 0) (i32.const 1000) (local.get 0)))
  (func $grow (param i32) (result i32)      ;; 2 + 2048 per page
    (memory.grow (local.get 0)))
  (func $tablefill (param i32)              ;; 4 + n/4
    (table.fill $t (i32.const 0) (ref.null func) (local.get 0)))
  (func $tablegrow (param i32) (result i32) ;; 3 + n/4
    (table.grow $t (ref.null func) (local.get 0)))
  (func $host                               ;; 2: the call instruction
    (drop (call $fuel)))
  (func $inc (param i32) (result i32)       ;; 3
    (i32.add (local.get 0) (i32.const 1)))
  (func $nested (result i32)                ;; 3 + $inc's 3
    (call $reenter (ref.func $inc) (i32.const 1)))

  (func (export "straight") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (drop (call $straight))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "countdown") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (call $countdown (local.get 0))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "choose") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $choose (local.get 0)))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "calls") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (drop (call $calls))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "brtable") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $brtable (local.get 0)))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "dead") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (call $dead)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "locals") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (call $locals)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "fill") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (call $fill (local.get 0))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "copy") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (call $copy (local.get 0))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "grow") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $grow (local.get 0)))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "tablefill") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (call $tablefill (local.get 0))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "tablegrow") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $tablegrow (local.get 0)))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "host") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (call $host)
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "nested") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (drop (call $nested))
    (i64.sub (local.get 0) (call $fuel)))
  (func (export "size") (result i32) (memory.size)))

(assert_return (invoke "straight") (i64.const 3))
(assert_return (invoke "countdown" (i32.const 1)) (i64.const 5))
(assert_return (invoke "countdown" (i32.const 10)) (i64.const 50))
(assert_return (invoke "countdown" (i32.const 1000)) (i64.const 5000))
(assert_return (invoke "choose" (i32.const 0)) (i64.const 3))
(assert_return (invoke "choose" (i32.const 1)) (i64.const 3))
(assert_return (invoke "calls") (i64.const 4))
(assert_return (invoke "brtable" (i32.const 0)) (i64.const 3))
(assert_return (invoke "brtable" (i32.const 1)) (i64.const 4))
(assert_return (invoke "brtable" (i32.const 7)) (i64.const 4))
(assert_return (invoke "dead") (i64.const 1))
(assert_return (invoke "locals") (i64.const 3))
(assert_return (invoke "fill" (i32.const 0)) (i64.const 4))
(assert_return (invoke "fill" (i32.const 31)) (i64.const 4))
(assert_return (invoke "fill" (i32.const 32)) (i64.const 5))
(assert_return (invoke "fill" (i32.const 100)) (i64.const 7))
(assert_return (invoke "copy" (i32.const 64)) (i64.const 6))
(assert_return (invoke "tablefill" (i32.const 3)) (i64.const 4))
(assert_return (invoke "tablefill" (i32.const 4)) (i64.const 5))
(assert_return (invoke "tablegrow" (i32.const 8)) (i64.const 5))
(assert_return (invoke "host") (i64.const 2))
(assert_return (invoke "nested") (i64.const 6))
(assert_return (invoke "grow" (i32.const 0)) (i64.const 2))
(assert_return (invoke "grow" (i32.const 1)) (i64.const 2050))
(assert_return (invoke "grow" (i32.const 2)) (i64.const 4098))
(assert_return (invoke "size") (i32.const 4))

;; A memory.grow past the maximum fails its limit check before the
;; dynamic charge: it costs its instructions alone, and returns -1
(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (memory 1 2)
  (func $grow (param i32) (result i32)
    (memory.grow (local.get 0)))
  (func (export "grow") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $grow (local.get 0)))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "result") (param i32) (result i32)
    (memory.grow (local.get 0))))
(assert_return (invoke "result" (i32.const 2)) (i32.const -1))
(assert_return (invoke "grow" (i32.const 2)) (i64.const 2))
(assert_return (invoke "grow" (i32.const 1)) (i64.const 2050))
(assert_return (invoke "grow" (i32.const 1)) (i64.const 2))
