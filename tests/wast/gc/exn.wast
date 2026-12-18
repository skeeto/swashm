;; exn.wast: exceptions and GC objects holding each other
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; Exceptions whose payloads carry GC references (anyref, a concrete
;; struct, i31) thrown across frames and caught after collections in
;; both heaps (swashm.gc, swashm.collect in the test build); structs and
;; arrays with exnref fields; and cycles across the two heaps (§11.8's
;; cross-tracing): a struct holding an exception whose payload holds
;; the struct, alive through one global, then garbage by the thousand,
;; so each collector must trace through the other's objects to keep the
;; live cycle and both must free the dead ones. Rethrowing an exnref
;; read from a struct gives the same exception, payload intact.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "gc" (func $gc))
  (import "swashm" "collect" (func $collect))

  (type $pt (struct (field $x i32) (field $y i64)))
  (type $holder (struct (field $v i32) (field $e (mut exnref))))
  (type $exns (array (mut exnref)))
  (tag $eany (param anyref i32))
  (tag $ept (param (ref $pt)))
  (tag $eh (param (ref null $holder) i64))

  (global $cycle (mut (ref null $holder)) (ref.null $holder))
  (global $box (mut (ref null $exns)) (ref.null $exns))

  ;; Garbage in both heaps: n nodes and n exceptions
  (func $churn (param $n i32)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (drop (struct.new $pt (local.get $n) (i64.const 0)))
        (block $h (result exnref)
          (try_table (catch_all_ref $h)
            (throw $eany (struct.new $pt (local.get $n) (i64.const 1))
                         (local.get $n)))
          (unreachable))
        (drop)
        (local.set $n (i32.sub (local.get $n) (i32.const 1)))
        (br $next)))
    (call $gc)
    (call $collect))

  ;; A payload's references across collections run in the frames
  ;; between the throw and the catch
  (func $deep (param $d i32) (param $p (ref $pt))
    (if (i32.eqz (local.get $d))
      (then
        (call $churn (i32.const 500))
        (throw $ept (local.get $p))))
    (call $deep (i32.sub (local.get $d) (i32.const 1))
      (struct.new $pt (i32.add (struct.get $pt $x (local.get $p))
                               (i32.const 1))
                      (struct.get $pt $y (local.get $p)))))
  (func (export "payload") (param $d i32) (result i32 i64)
    (local $r (ref null $pt))
    (local.set $r
      (block $h (result (ref $pt))
        (try_table (catch $ept $h)
          (call $deep (local.get $d)
                      (struct.new $pt (i32.const 0) (i64.const 77))))
        (unreachable)))
    (call $churn (i32.const 500))
    (struct.get $pt $x (local.get $r))
    (struct.get $pt $y (local.get $r)))

  ;; anyref payloads of each kind
  (func (export "any") (param $k i32) (result i32)
    (local $v anyref)
    (block $h (result anyref i32)
      (try_table (catch $eany $h)
        (call $churn (i32.const 100))
        (throw $eany
          (if (result anyref) (i32.eqz (local.get $k))
            (then (ref.i31 (i32.const 9)))
            (else (if (result anyref) (i32.eq (local.get $k) (i32.const 1))
              (then (struct.new $pt (i32.const 8) (i64.const 0)))
              (else (ref.null any)))))
          (local.get $k)))
      (unreachable))
    (drop)
    (local.set $v)
    (call $churn (i32.const 200))
    (if (ref.is_null (local.get $v)) (then (return (i32.const -1))))
    (if (ref.test (ref i31) (local.get $v))
      (then (return (i31.get_u (ref.cast (ref i31) (local.get $v))))))
    (struct.get $pt $x (ref.cast (ref $pt) (local.get $v))))

  ;; The cycle: holder.e is an exception whose payload is the holder
  (func (export "make-cycle") (param $v i32)
    (local $h (ref $holder))
    (local.set $h (struct.new $holder (local.get $v) (ref.null exn)))
    (struct.set $holder $e (local.get $h)
      (block $c (result exnref)
        (try_table (catch_all_ref $c)
          (throw $eh (local.get $h) (i64.extend_i32_u (local.get $v))))
        (unreachable)))
    (global.set $cycle (local.get $h)))
  ;; k dead cycles of the same shape
  (func (export "dead-cycles") (param $k i32)
    (local $h (ref $holder))
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $k)))
        (local.set $h (struct.new $holder (local.get $k) (ref.null exn)))
        (struct.set $holder $e (local.get $h)
          (block $c (result exnref)
            (try_table (catch_all_ref $c)
              (throw $eh (local.get $h) (i64.const 0)))
            (unreachable)))
        (local.set $k (i32.sub (local.get $k) (i32.const 1)))
        (br $next)))
    (call $gc)
    (call $collect))
  ;; Around the cycle: rethrow holder.e, catch its payload, which must
  ;; be the holder; its value plus the payload's i64
  (func (export "walk-cycle") (result i32 i64 i32)
    (local $h (ref null $holder)) (local $n i64)
    (block $c (result (ref null $holder) i64)
      (try_table (catch $eh $c)
        (throw_ref (struct.get $holder $e (global.get $cycle))))
      (unreachable))
    (local.set $n)
    (local.set $h)
    (struct.get $holder $v (local.get $h))
    (local.get $n)
    (ref.eq (local.get $h) (global.get $cycle)))
  (func (export "drop-cycle")
    (global.set $cycle (ref.null $holder)))

  ;; An array of exnrefs: n exceptions kept, each with an object
  (func (export "fill-box") (param $n i32)
    (local $a (ref $exns)) (local $i i32)
    (local.set $a (array.new_default $exns (local.get $n)))
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (array.set $exns (local.get $a) (local.get $i)
          (block $c (result exnref)
            (try_table (catch_all_ref $c)
              (throw $ept (struct.new $pt (local.get $i)
                                          (i64.extend_i32_u (local.get $i)))))
            (unreachable)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next)))
    (global.set $box (local.get $a)))
  ;; The sum of the payloads' x, each rethrown and caught
  (func (export "sum-box") (result i64)
    (local $i i32) (local $s i64)
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i)
                               (array.len (global.get $box))))
        (local.set $s (i64.add (local.get $s)
          (struct.get $pt $y
            (block $c (result (ref $pt))
              (try_table (catch $ept $c)
                (throw_ref (array.get $exns (global.get $box)
                                            (local.get $i))))
              (unreachable)))))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next)))
    (local.get $s))
  (func (export "churn") (param $n i32)
    (call $churn (local.get $n)))
)

(assert_return (invoke "payload" (i32.const 0)) (i32.const 0) (i64.const 77))
(assert_return (invoke "payload" (i32.const 50)) (i32.const 50)
                                                 (i64.const 77))
(assert_return (invoke "any" (i32.const 0)) (i32.const 9))
(assert_return (invoke "any" (i32.const 1)) (i32.const 8))
(assert_return (invoke "any" (i32.const 2)) (i32.const -1))
(assert_return (invoke "make-cycle" (i32.const 41)))
(assert_return (invoke "dead-cycles" (i32.const 2000)))
(assert_return (invoke "walk-cycle") (i32.const 41) (i64.const 41)
                                     (i32.const 1))
(assert_return (invoke "fill-box" (i32.const 300)))
(assert_return (invoke "churn" (i32.const 3000)))
(assert_return (invoke "sum-box") (i64.const 44850))
(assert_return (invoke "dead-cycles" (i32.const 2000)))
(assert_return (invoke "walk-cycle") (i32.const 41) (i64.const 41)
                                     (i32.const 1))
;; the box alone keeps its 300 exceptions; the cycle, dropped, dies
(assert_return (invoke "drop-cycle"))
(assert_return (invoke "dead-cycles" (i32.const 1000)))
(assert_return (invoke "sum-box") (i64.const 44850))
(assert_trap (invoke "walk-cycle") "null structure reference")
