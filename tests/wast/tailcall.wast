;; tailcall.wast: tail calls, return_call and return_call_indirect (§11.1)
;;
;; runner: --level 3.0
;;
;; A tail call reuses its caller's frame, so 10^6-deep self and mutual
;; tail recursion runs in one frame: direct, indirect, and across
;; instances through an import and a shared table, where the callee's
;; memory must be the one its loads see and the original caller's must
;; come back on return. A host callee replaces no frame: it runs, then
;; its results return through the caller's frame, and memory it grew is
;; the new size there. Fuel is exact and the same in every runner mode,
;; the chunked ones stopping at every charge of a tail call and resuming
;; it; swashm.fuel measures it from inside, as in fuel.wast.
;; tailcallfuel.wast runs out of fuel at tail calls.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (import "swashm" "yield" (func $yield))
  (import "swashm" "trap" (func $htrap (param i32 i32)))
  (import "swashm" "reenter"
    (func $reenter (param funcref i32) (result i32)))
  (type $i64-i64 (func (param i64 i64) (result i64)))
  (type $i64-i32 (func (param i64) (result i32)))
  (type $v-i64 (func (result i64)))
  (type $v-v (func))
  (table $t 8 funcref)
  (elem (table $t) (i32.const 0)
    func $sum-i $even-i $odd-i $fuel $yield $reenter)
  (table $h 1 funcref)
  (elem (table $h) (i32.const 0) func $htrap)
  (elem declare func $inc $nest $growmem)
  (memory 1)
  (data (i32.const 0) "tail trap")
  (global $g (mut i32) (i32.const 0))

  ;; Self recursion: sum(n, acc) = acc + n + (n-1) + ... + 1
  (func $sum (export "sum") (param i64 i64) (result i64)
    (if (result i64) (i64.eqz (local.get 0))
      (then (local.get 1))
      (else
        (return_call $sum
          (i64.sub (local.get 0) (i64.const 1))
          (i64.add (local.get 1) (local.get 0))))))
  (func $sum-i (export "sum-i") (param i64 i64) (result i64)
    (if (result i64) (i64.eqz (local.get 0))
      (then (local.get 1))
      (else
        (return_call_indirect $t (type $i64-i64)
          (i64.sub (local.get 0) (i64.const 1))
          (i64.add (local.get 1) (local.get 0))
          (i32.const 0)))))

  ;; Mutual recursion
  (func $even (export "even") (param i64) (result i32)
    (if (result i32) (i64.eqz (local.get 0))
      (then (i32.const 1))
      (else (return_call $odd (i64.sub (local.get 0) (i64.const 1))))))
  (func $odd (export "odd") (param i64) (result i32)
    (if (result i32) (i64.eqz (local.get 0))
      (then (i32.const 0))
      (else (return_call $even (i64.sub (local.get 0) (i64.const 1))))))
  (func $even-i (export "even-i") (param i64) (result i32)
    (if (result i32) (i64.eqz (local.get 0))
      (then (i32.const 1))
      (else
        (return_call_indirect $t (type $i64-i32)
          (i64.sub (local.get 0) (i64.const 1)) (i32.const 2)))))
  (func $odd-i (export "odd-i") (param i64) (result i32)
    (if (result i32) (i64.eqz (local.get 0))
      (then (i32.const 0))
      (else
        (return_call_indirect $t (type $i64-i32)
          (i64.sub (local.get 0) (i64.const 1)) (i32.const 1)))))

  ;; Arguments that overlap the frame base: fib(a, b, n) passes b first
  (func $fib (export "fib") (param i64 i64 i32) (result i64)
    (if (result i64) (i32.eqz (local.get 2))
      (then (local.get 0))
      (else
        (return_call $fib
          (local.get 1)
          (i64.add (local.get 0) (local.get 1))
          (i32.sub (local.get 2) (i32.const 1))))))

  ;; The callee's locals start at zero, whatever the caller left there
  (func $dirty (export "dirty") (param i32) (result i64)
    (local i64 i64 i64 i64 i64 i64 i64)
    (local.set 1 (i64.const -1))
    (local.set 2 (i64.const -1))
    (local.set 3 (i64.const -1))
    (local.set 4 (i64.const -1))
    (local.set 5 (i64.const -1))
    (local.set 6 (i64.const -1))
    (local.set 7 (i64.const -1))
    (return_call $clean (local.get 0)))
  (func $clean (param i32) (result i64)
    (local i64 i64 i64 i64 i64 i64 i64)
    (i64.add (i64.extend_i32_u (local.get 0))
      (i64.add (i64.add (i64.add (local.get 1) (local.get 2))
                        (i64.add (local.get 3) (local.get 4)))
               (i64.add (i64.add (local.get 5) (local.get 6))
                        (local.get 7)))))

  ;; Several results, and v128
  (func $divmod (export "divmod") (param i32 i32) (result i32 i32)
    (if (result i32 i32) (i32.lt_u (local.get 0) (local.get 1))
      (then (i32.const 0) (local.get 0))
      (else (return_call $divmod2 (local.get 0) (local.get 1) (i32.const 0)))))
  (func $divmod2 (param i32 i32 i32) (result i32 i32)
    (if (result i32 i32) (i32.lt_u (local.get 0) (local.get 1))
      (then (local.get 2) (local.get 0))
      (else
        (return_call $divmod2
          (i32.sub (local.get 0) (local.get 1))
          (local.get 1)
          (i32.add (local.get 2) (i32.const 1))))))
  (func $vsum (export "vsum") (param v128 i32) (result v128)
    (if (result v128) (i32.eqz (local.get 1))
      (then (local.get 0))
      (else
        (return_call $vsum
          (i32x4.add (local.get 0) (v128.const i32x4 1 2 3 4))
          (i32.sub (local.get 1) (i32.const 1))))))

  ;; Traps in tail callees, and return_call_indirect's own
  (func $div (param i32 i32) (result i32)
    (i32.div_u (local.get 0) (local.get 1)))
  (func (export "div") (param i32 i32) (result i32)
    (return_call $div (local.get 0) (local.get 1)))
  (func $unreach (param i64) (result i32)
    (unreachable))
  (func $deep-trap (export "deep-trap") (param i64) (result i32)
    (if (result i32) (i64.eqz (local.get 0))
      (then (return_call $unreach (local.get 0)))
      (else (return_call $deep-trap (i64.sub (local.get 0) (i64.const 1))))))
  (func (export "dispatch") (param i32 i64) (result i32)
    (return_call_indirect $t (type $i64-i32) (local.get 1) (local.get 0)))
  (func (export "dispatch-oob") (param i64) (result i32)
    (return_call_indirect $t (type $i64-i32) (local.get 0) (i32.const 8)))
  (func (export "dispatch-big") (param i64) (result i32)
    (return_call_indirect $t (type $i64-i32)
      (local.get 0) (i32.const 0xffffffff)))

  ;; Host callees, tail called: the call instruction is their only cost
  (func $tfuel (result i64)
    (return_call $fuel))
  (func $tfuel-i (result i64)
    (return_call_indirect $t (type $v-i64) (i32.const 3)))
  (func (export "host-fuel") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (i64.sub (local.get 0) (call $tfuel)))
  (func (export "host-fuel-i") (result i64)
    (local i64)
    (local.set 0 (call $fuel))
    (i64.sub (local.get 0) (call $tfuel-i)))

  ;; A yield at a tail call resumes there and continues at the return
  (func $bump
    (global.set $g (i32.add (global.get $g) (i32.const 1))))
  (func $ty
    (call $bump)
    (return_call $yield))
  (func $ty-i
    (call $bump)
    (return_call_indirect $t (type $v-v) (i32.const 4)))
  (func (export "yield") (result i32)
    (call $ty)
    (call $ty-i)
    (call $bump)
    (global.get $g))
  (func $down (param i32)
    (if (i32.eqz (local.get 0))
      (then (return_call $yield)))
    (return_call $down (i32.sub (local.get 0) (i32.const 1))))
  (func (export "down") (param i32) (result i32)
    (call $down (local.get 0))
    (call $bump)
    (global.get $g))

  ;; A host trap and reentry through tail-called host functions
  (func (export "host-trap")
    (return_call $htrap (i32.const 0) (i32.const 9)))
  (func $inc (param i32) (result i32)
    (i32.add (local.get 0) (i32.const 1)))
  (func (export "reenter") (param i32) (result i32)
    (return_call $reenter (ref.func $inc) (local.get 0)))
  (func $nest (export "nest") (param i32) (result i32)
    (if (result i32) (i32.eqz (local.get 0))
      (then (i32.const 100))
      (else
        (return_call $reenter (ref.func $nest)
          (i32.sub (local.get 0) (i32.const 1))))))
  (func (export "reenter-i") (param i32) (result i32)
    (return_call_indirect $t (param funcref i32) (result i32)
      (ref.func $inc) (local.get 0) (i32.const 5)))

  (func (export "host-trap-i")
    (return_call_indirect $h (param i32 i32)
      (i32.const 0) (i32.const 9) (i32.const 0)))

  ;; A host callee that grows memory, tail called: the caller's accesses
  ;; after it see the new size (and base)
  (func $growmem (param i32) (result i32)
    (drop (memory.grow (local.get 0)))
    (memory.size))
  (func $tgrow (param i32) (result i32)
    (return_call $reenter (ref.func $growmem) (local.get 0)))
  (func $tgrow-i (param i32) (result i32)
    (return_call_indirect $t (param funcref i32) (result i32)
      (ref.func $growmem) (local.get 0) (i32.const 5)))
  (func (export "host-grow") (param i32) (result i32)
    (local i32)
    (local.set 1
      (i32.sub (i32.shl (call $tgrow (local.get 0)) (i32.const 16))
               (i32.const 4)))
    (i32.store (local.get 1) (i32.const 0x7a11ca11))
    (i32.load (local.get 1)))
  (func (export "host-grow-i") (param i32) (result i32)
    (local i32)
    (local.set 1
      (i32.sub (i32.shl (call $tgrow-i (local.get 0)) (i32.const 16))
               (i32.const 4)))
    (i32.store (local.get 1) (i32.const 0x7a11ca12))
    (i32.load (local.get 1)))

  ;; Exact fuel: $ct costs 3 at entry, then 4 to tail call itself again,
  ;; or 1 to return: 7n + 4. $ct-i's tail call costs one more, to $ct:
  ;; 7n + 5 for n > 0
  (func $ct (param i32) (result i32)
    (if (result i32) (i32.eqz (local.get 0))
      (then (i32.const 0))
      (else (return_call $ct (i32.sub (local.get 0) (i32.const 1))))))
  (func $ct-i (param i32) (result i32)
    (if (result i32) (i32.eqz (local.get 0))
      (then (i32.const 0))
      (else
        (return_call_indirect $t (param i32) (result i32)
          (i32.sub (local.get 0) (i32.const 1)) (i32.const 6)))))
  (func (export "fuel") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $ct (local.get 0)))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "fuel-i") (param i32) (result i64)
    (local i64)
    (local.set 1 (call $fuel))
    (drop (call $ct-i (local.get 0)))
    (i64.sub (local.get 1) (call $fuel)))
  (func (export "set-ct")
    (table.set $t (i32.const 6) (ref.func $ct)))
  (elem declare func $ct)

  ;; Tail calls between calls that do not end: still exhaustion
  (func $grow (result i32)
    (i32.add (i32.const 1) (call $grow2)))
  (func $grow2 (result i32)
    (return_call $grow))
  (func (export "exhaust") (result i32)
    (call $grow))
  (func (export "global") (result i32) (global.get $g)))

(assert_return (invoke "sum" (i64.const 0) (i64.const 7)) (i64.const 7))
(assert_return (invoke "sum" (i64.const 10) (i64.const 0)) (i64.const 55))
(assert_return (invoke "sum" (i64.const 1000000) (i64.const 0))
  (i64.const 500000500000))
(assert_return (invoke "sum-i" (i64.const 1000000) (i64.const 0))
  (i64.const 500000500000))
(assert_return (invoke "even" (i64.const 1000000)) (i32.const 1))
(assert_return (invoke "even" (i64.const 999999)) (i32.const 0))
(assert_return (invoke "odd" (i64.const 1000001)) (i32.const 1))
(assert_return (invoke "even-i" (i64.const 1000000)) (i32.const 1))
(assert_return (invoke "odd-i" (i64.const 1000000)) (i32.const 0))
(assert_return (invoke "fib" (i64.const 0) (i64.const 1) (i32.const 0))
  (i64.const 0))
(assert_return (invoke "fib" (i64.const 0) (i64.const 1) (i32.const 10))
  (i64.const 55))
(assert_return (invoke "fib" (i64.const 0) (i64.const 1) (i32.const 90))
  (i64.const 2880067194370816120))
(assert_return (invoke "dirty" (i32.const 5)) (i64.const 5))
(assert_return (invoke "divmod" (i32.const 3) (i32.const 7))
  (i32.const 0) (i32.const 3))
(assert_return (invoke "divmod" (i32.const 100) (i32.const 7))
  (i32.const 14) (i32.const 2))
(assert_return (invoke "vsum" (v128.const i32x4 0 0 0 0) (i32.const 1000))
  (v128.const i32x4 1000 2000 3000 4000))

(assert_trap (invoke "div" (i32.const 1) (i32.const 0))
  "integer divide by zero")
(assert_return (invoke "div" (i32.const 7) (i32.const 2)) (i32.const 3))
(assert_trap (invoke "deep-trap" (i64.const 0)) "unreachable")
(assert_trap (invoke "deep-trap" (i64.const 1000)) "unreachable")
(assert_return (invoke "dispatch" (i32.const 1) (i64.const 4)) (i32.const 1))
(assert_return (invoke "dispatch" (i32.const 2) (i64.const 4)) (i32.const 0))
(assert_trap (invoke "dispatch" (i32.const 0) (i64.const 4))
  "indirect call type mismatch")
(assert_trap (invoke "dispatch" (i32.const 3) (i64.const 4))
  "indirect call type mismatch")
(assert_trap (invoke "dispatch" (i32.const 7) (i64.const 4))
  "uninitialized element")
(assert_trap (invoke "dispatch-oob" (i64.const 4)) "undefined element")
(assert_trap (invoke "dispatch-big" (i64.const 4)) "undefined element")

(assert_return (invoke "host-fuel") (i64.const 1))
(assert_return (invoke "host-fuel-i") (i64.const 2))
(assert_return (invoke "yield") (i32.const 3))
(assert_return (invoke "down" (i32.const 1000000)) (i32.const 4))
(assert_trap (invoke "host-trap") "tail trap")
(assert_return (invoke "reenter" (i32.const 41)) (i32.const 42))
(assert_return (invoke "nest" (i32.const 5)) (i32.const 100))
(assert_return (invoke "reenter-i" (i32.const 9)) (i32.const 10))
(assert_trap (invoke "host-trap-i") "tail trap")
(assert_return (invoke "host-grow" (i32.const 1)) (i32.const 0x7a11ca11))
(assert_return (invoke "host-grow-i" (i32.const 3)) (i32.const 0x7a11ca12))
(assert_return (invoke "host-grow" (i32.const 0)) (i32.const 0x7a11ca11))

(assert_return (invoke "fuel" (i32.const 0)) (i64.const 4))
(assert_return (invoke "fuel" (i32.const 1)) (i64.const 11))
(assert_return (invoke "fuel" (i32.const 10)) (i64.const 74))
(assert_return (invoke "fuel" (i32.const 1000000)) (i64.const 7000004))
(assert_trap (invoke "fuel-i" (i32.const 1)) "uninitialized element")
(assert_return (invoke "set-ct"))
(assert_return (invoke "fuel-i" (i32.const 0)) (i64.const 4))
(assert_return (invoke "fuel-i" (i32.const 1)) (i64.const 12))
(assert_return (invoke "fuel-i" (i32.const 1000)) (i64.const 7005))

(assert_exhaustion (invoke "exhaust") "call stack exhausted")
(assert_return (invoke "global") (i32.const 4))

;; Across instances: B's $even tail calls A's $odd through an import, and
;; A's $odd tail calls B's $even through A's table, which B fills. Each
;; ends with a load from its own memory, 'a' (97) in A and 'b' (98) in B,
;; and B's caller then loads from B's memory again.
(module $A
  (type $t (func (param i64) (result i32)))
  (table (export "tab") 2 funcref)
  (memory 1)
  (data (i32.const 0) "a\05")
  (func $odd (export "odd") (param i64) (result i32)
    (if (result i32) (i64.eqz (local.get 0))
      (then (i32.load8_u (i32.const 0)))
      (else
        (return_call_indirect (type $t)
          (i64.sub (local.get 0) (i64.const 1)) (i32.const 0))))))
(register "A" $A)

(module $B
  (type $t (func (param i64) (result i32)))
  (import "A" "tab" (table 2 funcref))
  (import "A" "odd" (func $odd (type $t)))
  (memory 1)
  (data (i32.const 0) "b\07")
  (elem (table 0) (i32.const 0) func $even)
  (func $even (export "even") (param i64) (result i32)
    (if (result i32) (i64.eqz (local.get 0))
      (then (i32.load8_u (i32.const 0)))
      (else (return_call $odd (i64.sub (local.get 0) (i64.const 1))))))
  (func (export "even+") (param i64) (result i32)
    (i32.add (call $even (local.get 0)) (i32.load8_u (i32.const 1)))))

(assert_return (invoke $B "even" (i64.const 0)) (i32.const 98))
(assert_return (invoke $B "even" (i64.const 1)) (i32.const 97))
(assert_return (invoke $B "even" (i64.const 1000000)) (i32.const 98))
(assert_return (invoke $B "even" (i64.const 999999)) (i32.const 97))
(assert_return (invoke $B "even+" (i64.const 1000000)) (i32.const 105))
(assert_return (invoke $B "even+" (i64.const 999999)) (i32.const 104))
(assert_return (invoke $A "odd" (i64.const 1000000)) (i32.const 97))
(assert_return (invoke $A "odd" (i64.const 1000001)) (i32.const 98))

;; Validation: the callee's results must be the caller's, after which the
;; stack is polymorphic
(module
  (func $f (param i32) (result i32) (local.get 0))
  (func (result i32)
    (return_call $f (i32.const 1))
    (i64.const 0)
    (drop))
  (func (result i32)
    (block (result i32)
      (return_call $f (i32.const 1)))))
(assert_invalid
  (module
    (func $f (result i64) (i64.const 0))
    (func (result i32) (return_call $f)))
  "type mismatch")
(assert_invalid
  (module
    (func $f (result i32) (i32.const 0))
    (func (result i32 i32) (return_call $f)))
  "type mismatch")
(assert_invalid
  (module
    (func $f (result i32) (i32.const 0))
    (func (return_call $f)))
  "type mismatch")
(assert_invalid
  (module
    (type $t (func (result i32)))
    (table 1 funcref)
    (func (result i64) (return_call_indirect (type $t) (i32.const 0))))
  "type mismatch")
(assert_invalid
  (module
    (func $f (param i64) (result i32) (i32.const 0))
    (func (result i32) (return_call $f (i32.const 0))))
  "type mismatch")
