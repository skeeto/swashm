;; wrap.wast: i32s in exceptions and try_tables, with junk they must lose
;;
;; runner: --level 3.0
;;
;; As ../wrap.wast, whose header tells why: i32s straight from an
;; i32.wrap_i64 of a value with a nonzero upper half, which must not be
;; seen once the i32's slot is read whole. An exception carries its
;; values in slots, from the throw to the catch, so here they are
;; thrown and caught in one frame and across frames, rethrown, and
;; passed through the host both ways; and a try_table's parameters and
;; results, a value it is above, and locals that a catch reads.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "tag" (tag $host (param i32)))
  (import "swashm" "throw" (func $hthrow (param i32)))
  (import "swashm" "exnarg" (func $exnarg (param exnref) (result i32)))
  (tag $e (param i32 i64 i32))
  (tag $f (param f32))
  (tag $one (param i32))
  (tag $none)

  (func $whole (param i32 i64 i32) (result i64 i64 i64)
    (i64.extend_i32_u (local.get 0))
    (local.get 1)
    (i64.extend_i32_u (local.get 2)))

  ;; From a local and from a slot, with an i64 between them
  (func (export "throw") (param $x i64) (result i64 i64 i64)
    (block $h (result i32 i64 i32)
      (try_table (catch $e $h)
        (throw $e (i32.wrap_i64 (local.get $x)) (local.get $x)
                  (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3)))))
      (unreachable))
    (call $whole))
  (func $raise (param $x i64)
    (throw $e (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3)))
              (local.get $x) (i32.wrap_i64 (local.get $x))))
  (func (export "from-callee") (param $x i64) (result i64 i64 i64)
    (block $h (result i32 i64 i32)
      (try_table (catch $e $h) (call $raise (local.get $x)))
      (unreachable))
    (call $whole))
  (func (export "rethrown") (param $x i64) (result i64 i64 i64)
    (local $e exnref)
    (block $h (result i32 i64 i32 exnref)
      (try_table (catch_ref $e $h) (call $raise (local.get $x)))
      (unreachable))
    (local.set $e)
    (drop) (drop) (drop)
    (block $h (result i32 i64 i32)
      (try_table (catch $e $h) (throw_ref (local.get $e)))
      (unreachable))
    (call $whole))
  (func (export "float") (param $x i64) (result i64)
    (block $h (result f32)
      (try_table (catch $f $h)
        (throw $f (f32.reinterpret_i32 (i32.wrap_i64 (local.get $x)))))
      (unreachable))
    (i64.extend_i32_u (i32.reinterpret_f32)))

  ;; Caught at a loop's label, so its parameter, as on entry
  (func (export "to-loop") (param $x i64) (result i64)
    (local $sum i64) (local $thrown i32)
    (i32.wrap_i64 (local.get $x))
    (loop $l (param i32)
      (local.set $sum (i64.add (i64.extend_i32_u) (local.get $sum)))
      (if (i32.eqz (local.get $thrown))
        (then
          (local.set $thrown (i32.const 1))
          (try_table (catch $one $l)
            (throw $one
              (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3))))))))
    (local.get $sum))

  ;; The host's exception, made of an i32 from here, and one from here
  ;; that the host reads
  (func (export "host-throw") (param $x i64) (result i64)
    (block $h (result i32)
      (try_table (catch $host $h)
        (call $hthrow (i32.wrap_i64 (local.get $x))))
      (unreachable))
    (i64.extend_i32_u))
  (func (export "host-read") (param $x i64) (result i32)
    (block $h (result i32 exnref)
      (try_table (catch_ref $host $h)
        (throw $host (i32.wrap_i64 (local.get $x))))
      (unreachable))
    (call $exnarg)
    (i32.add))

  ;; A try_table's results, falling out and by a br, and its parameters
  (func (export "result") (param $x i64) (result i64 i64 i64 i64)
    (local $b i32)
    (try_table (result i32 i32)
      (i32.wrap_i64 (local.get $x))
      (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3))))
    (local.set $b)
    (i64.extend_i32_u)
    (i64.extend_i32_u (local.get $b))
    (try_table (result i32 i32)
      (br 0 (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3)))
            (i32.wrap_i64 (local.get $x))))
    (local.set $b)
    (i64.extend_i32_u)
    (i64.extend_i32_u (local.get $b)))
  (func (export "param") (param $x i64) (result i64 i64)
    (i32.wrap_i64 (local.get $x))
    (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3)))
    (try_table (param i32 i32) (result i64 i64)
      (local.set $x (i64.extend_i32_u))
      (i64.extend_i32_u)
      (local.get $x)))

  ;; Under a try_table that catches, and in locals set within one; and
  ;; under one that sets the source on one path and leaves it on another
  (func (export "below") (param $x i64) (result i64 i64 i64 i64)
    (local $a i32) (local $b i32)
    (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3)))
    (i32.wrap_i64 (local.get $x))
    (block $h
      (try_table (catch_all $h)
        (local.set $a (i32.wrap_i64 (local.get $x)))
        (local.set $b (i32.wrap_i64 (i64.mul (local.get $x) (i64.const 3))))
        (local.set $x (i64.const -1))
        (throw $none))
      (unreachable))
    (local.set $x (i64.extend_i32_u))
    (i64.extend_i32_u)
    (local.get $x)
    (i64.extend_i32_u (local.get $a))
    (i64.extend_i32_u (local.get $b)))
  (func $clobber (local i64 i64)
    (local.set 0 (i64.const -1)) (local.set 1 (i64.const -1)))
  (func (export "around") (param $x i64) (param $c i32) (result i64)
    (call $clobber)                         ;; so an unwritten slot shows
    (i32.wrap_i64 (local.get $x))
    (try_table
      (br_if 0 (local.get $c))
      (local.set $x (i64.const -1)))
    (i64.extend_i32_u)))

(assert_return (invoke "throw" (i64.const 0x9e3779b600000005))
               (i64.const 5) (i64.const 0x9e3779b600000005) (i64.const 15))
(assert_return (invoke "from-callee" (i64.const 0x9e3779b600000005))
               (i64.const 15) (i64.const 0x9e3779b600000005) (i64.const 5))
(assert_return (invoke "rethrown" (i64.const 0x9e3779b600000005))
               (i64.const 15) (i64.const 0x9e3779b600000005) (i64.const 5))
(assert_return (invoke "float" (i64.const 0x9e3779b63f800000))
               (i64.const 0x3f800000))
(assert_return (invoke "to-loop" (i64.const 0x9e3779b600000005))
               (i64.const 20))
(assert_return (invoke "host-throw" (i64.const 0x9e3779b600000005))
               (i64.const 5))
(assert_return (invoke "host-read" (i64.const 0x9e3779b600000005))
               (i32.const 10))
(assert_return (invoke "result" (i64.const 0x9e3779b600000005))
               (i64.const 5) (i64.const 15) (i64.const 15) (i64.const 5))
(assert_return (invoke "param" (i64.const 0x9e3779b600000005))
               (i64.const 5) (i64.const 15))
(assert_return (invoke "below" (i64.const 0x9e3779b600000005))
               (i64.const 15) (i64.const 5) (i64.const 5) (i64.const 15))
(assert_return (invoke "around" (i64.const 0x9e3779b600000005)
                                (i32.const 0))
               (i64.const 5))
(assert_return (invoke "around" (i64.const 0x9e3779b600000005)
                                (i32.const 1))
               (i64.const 5))
