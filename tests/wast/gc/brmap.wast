;; brmap.wast: a br after a copy, and the map at its pause point
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; A br that moves nothing fuses with the COPY before it (BRCOPY), which
;; charges, so may stop, before it copies. In a GC module the br's map
;; may name the slot the COPY writes, still holding whatever was there
;; before, so such a pair must not fuse (§11.8). In each function here
;; the COPY sits at the return cell of the call before it, so the call's
;; own collections use that map: no fuel stop is needed. The slot holds
;; 65588, the word of the middle of $a when the heap starts empty, whose
;; elements look like the header of a $F there, with a reference that
;; the collector would then mark and update: $v's $A becomes another
;; object, a $B. Three forms: a traced local's alias going home with the
;; one above it, the same after an i32.wrap_i64, and a block's result
;; that is a nullref local's alias.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "gc" (func $gc))
  (rec
    (type $A (sub final (struct (field (mut i64)))))                 ;; 12 bytes
    (type $B (sub final (struct (field (mut externref)))))           ;; 12 bytes
    (type $V (sub final (struct (field (mut (ref null $A))))))       ;;  8 bytes
    (type $F (sub final (struct (field i64) (field (ref null $A))))) ;; 16 bytes
    (type $arr (sub final (array (mut i32)))))
  (global $q (mut (ref null $B)) (ref.null $B))
  (global $v (mut (ref null $V)) (ref.null $V))
  (global $a (mut (ref null $arr)) (ref.null $arr))

  (func $sink (param i32))

  ;; Garbage, so a collection
  (func $churn
    (local $i i32)
    (loop $next
      (drop (array.new_default $arr (i32.const 1000)))
      (local.tee $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $next (i32.lt_u (i32.const 200)))))
  (func $churn32 (result i32) (call $churn) (i32.const 0))
  (func $churn64 (result i64) (call $churn) (i64.const 0))

  ;; In an empty heap, a dead $A, then a $B, an $A, the $V that holds it,
  ;; and the array
  (func $setup
    (global.set $q (ref.null $B))
    (global.set $v (ref.null $V))
    (global.set $a (ref.null $arr))
    (call $gc)
    (drop (struct.new $A (i64.const 0)))
    (global.set $q (struct.new $B (ref.null extern)))
    (global.set $v (struct.new $V (struct.new $A (i64.const 0))))
    (global.set $a (array.new_fixed $arr 4 (i32.const 0) (i32.const 0)
                                           (i32.const 36) (i32.const 0))))

  ;; p through $v's $A must not come out of $q's $B as an externref
  (func $forged (param $p i64) (result externref)
    (struct.set $A 0 (struct.get $V 0 (global.get $v)) (local.get $p))
    (struct.get $B 0 (global.get $q)))

  (func (export "alias") (param $p i64) (result externref)
    (local $v (ref null $V))
    (call $setup)
    (local.set $v (global.get $v))
    (call $sink (i32.const 65588))      ;; left in the first operand slot
    (local.get $v)                      ;; an alias: the slot isn't written
    (call $churn32)
    (drop) (drop)
    (local.get $v)
    (block (br 0))
    (drop)
    (call $forged (local.get $p)))

  (func (export "wrap") (param $p i64) (result externref)
    (local $v (ref null $V))
    (call $setup)
    (local.set $v (global.get $v))
    (call $sink (i32.const 65588))
    (local.get $v)
    (i32.wrap_i64 (call $churn64))
    (drop) (drop)
    (local.get $v)
    (block (br 0))
    (drop)
    (call $forged (local.get $p)))

  (func (export "result") (param $p i64) (result externref)
    (local $v (ref null $V)) (local $n nullref)
    (call $setup)
    (local.set $v (global.get $v))
    (call $sink (i32.const 65588))
    (local.get $v)
    (call $churn32)
    (drop) (drop)
    (block (result (ref null $V)) (local.get $n))
    (block (br 0))
    (drop)
    (call $forged (local.get $p))))

(assert_return (invoke "alias" (i64.const 0x1122334456)) (ref.null extern))
(assert_return (invoke "wrap" (i64.const 0x1122334456)) (ref.null extern))
(assert_return (invoke "result" (i64.const 0x1122334456)) (ref.null extern))
