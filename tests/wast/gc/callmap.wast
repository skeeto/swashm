;; callmap.wast: a waiting call's map, and a branch fused at its return
;;
;; runner: --level 3.0 --gcyoung 4096
;;
;; While a call runs, a collection counts its caller's values by the map
;; at the call's return cell, the call's results among them, and pays for
;; them (§11.8). A drop emits nothing, so what comes after the call may
;; start at that same cell with fewer values: a compare that the br_if
;; after it fuses with, an add behind a local.tee, a copy that a br fuses
;; with. The branch may stop, so has a map too. Were it at the call's
;; cell, it would take the place of the call's, and a collection during
;; the call would cost less, in optimized code alone: plain code fuses
;; nothing. So such pairs stay apart (xlat_exn.cpp's xrefclash, asked at
;; four places in xlat.cpp).
;;
;; Results are the same either way, so what fails here is a digest, whose
;; fuel then differs between plain and optimized code
;; (wast-gc-callmap-digest-plain). One value less is an eighth of a unit,
;; rounded down for each collection: so each function here calls itself,
;; and 20 of them wait, two values off each, while the last allocates
;; garbage (k 0), for a few dozen minor collections, or throws (k 1), for
;; a few of the exception heap. The two locals are there since the count
;; of the call's results, which the callee has not made yet, is taken off
;; a frame's sum, and no sum goes below 0.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $words (array i64))
  (tag $t (param i64 i64 i64 i64 i64 i64))

  (func $garbage
    (local $n i32)
    (local.set $n (i32.const 50))
    (loop $l
      (drop (array.new_default $words (i32.const 300)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func $throws
    (local $n i32)
    (local.set $n (i32.const 3000))
    (loop $l
      (block $caught
        (try_table (catch_all $caught)
          (throw $t (i64.const 1) (i64.const 2) (i64.const 3)
                    (i64.const 4) (i64.const 5) (i64.const 6))))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  ;; the innermost call: 1 and two nulls
  (func $leaf (param $k i32) (result i32 anyref anyref)
    (if (local.get $k) (then (call $throws)) (else (call $garbage)))
    (i32.const 1) (ref.null any) (ref.null any))

  ;; a compare and br_if, one instruction
  (func $cmp (param $d i32) (param $k i32) (result i32 anyref anyref)
    (local anyref anyref)
    (if (i32.eqz (local.get $d)) (then (return (call $leaf (local.get $k)))))
    (block $b
      (call $cmp (i32.sub (local.get $d) (i32.const 1)) (local.get $k))
      drop drop
      (br_if $b (i32.eq (i32.const 1)))
      (unreachable))
    (i32.const 1) (ref.null any) (ref.null any))

  ;; a compare, i32.eqz and br_if, one instruction as well
  (func $eqz (param $d i32) (param $k i32) (result i32 anyref anyref)
    (local anyref anyref)
    (if (i32.eqz (local.get $d)) (then (return (call $leaf (local.get $k)))))
    (block $b
      (call $eqz (i32.sub (local.get $d) (i32.const 1)) (local.get $k))
      drop drop
      (br_if $b (i32.eqz (i32.ne (i32.const 1))))
      (unreachable))
    (i32.const 1) (ref.null any) (ref.null any))

  ;; a counter's step, tee'd, and br_if
  (func $step (param $d i32) (param $k i32) (result i32 anyref anyref)
    (local anyref anyref) (local $n i32)
    (if (i32.eqz (local.get $d)) (then (return (call $leaf (local.get $k)))))
    (block $b
      (call $step (i32.sub (local.get $d) (i32.const 1)) (local.get $k))
      drop drop
      (br_if $b (local.tee $n (i32.add (i32.const 1))))
      (unreachable))
    (i32.const 1) (ref.null any) (ref.null any))

  ;; a copy and br
  (func $copy (param $d i32) (param $k i32) (result i32 anyref anyref)
    (local anyref anyref) (local $n i32)
    (if (i32.eqz (local.get $d)) (then (return (call $leaf (local.get $k)))))
    (block $b
      (call $copy (i32.sub (local.get $d) (i32.const 1)) (local.get $k))
      drop drop
      (local.set $n)
      (br $b))
    (local.get $n) (ref.null any) (ref.null any))

  ;; the same, but the references lie below the i32
  (func $leaf2 (param $k i32) (result anyref anyref i32)
    (if (local.get $k) (then (call $throws)) (else (call $garbage)))
    (ref.null any) (ref.null any) (i32.const 1))
  (func $copy2 (param $d i32) (param $k i32) (result anyref anyref i32)
    (local anyref anyref) (local $n i32)
    (if (i32.eqz (local.get $d))
      (then (return (call $leaf2 (local.get $k)))))
    (block $b
      (call $copy2 (i32.sub (local.get $d) (i32.const 1)) (local.get $k))
      (local.set $n)
      drop drop
      (br $b))
    (ref.null any) (ref.null any) (local.get $n))

  (func (export "cmp") (param $k i32) (result i32)
    (call $cmp (i32.const 20) (local.get $k)) drop drop)
  (func (export "eqz") (param $k i32) (result i32)
    (call $eqz (i32.const 20) (local.get $k)) drop drop)
  (func (export "step") (param $k i32) (result i32)
    (call $step (i32.const 20) (local.get $k)) drop drop)
  (func (export "copy") (param $k i32) (result i32)
    (call $copy (i32.const 20) (local.get $k)) drop drop)
  (func (export "copy2") (param $k i32) (result i32)
    (local $r i32)
    (call $copy2 (i32.const 20) (local.get $k))
    (local.set $r) drop drop (local.get $r)))

(assert_return (invoke "cmp" (i32.const 0)) (i32.const 1))
(assert_return (invoke "eqz" (i32.const 0)) (i32.const 1))
(assert_return (invoke "step" (i32.const 0)) (i32.const 1))
(assert_return (invoke "copy" (i32.const 0)) (i32.const 1))
(assert_return (invoke "copy2" (i32.const 0)) (i32.const 1))
(assert_return (invoke "cmp" (i32.const 1)) (i32.const 1))
(assert_return (invoke "eqz" (i32.const 1)) (i32.const 1))
(assert_return (invoke "step" (i32.const 1)) (i32.const 1))
(assert_return (invoke "copy" (i32.const 1)) (i32.const 1))
(assert_return (invoke "copy2" (i32.const 1)) (i32.const 1))
