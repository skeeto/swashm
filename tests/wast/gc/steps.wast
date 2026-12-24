;; steps.wast: what a unit of fuel buys in the GC heap's collections
;;
;; runner: --level 3.0 --steps 3
;;
;; As in ../steps.wast, for minor collections made as fast as code can:
;; no command here may do more than 3 steps a unit, and 8,192 more.
;;   - frames: under d more frames, which were free up to 0.5.0;
;;   - results: under d frames of a function of 1,000 results, whose types
;;     each collection looked through at every one of them (the review of
;;     2026-12-23: 22 s for 4.2 million units);
;;   - bytes, longs: what makes, fills and copies arrays of numbers.
;; twice has what steps can't show: a fill with more young references
;; than the store buffer holds collects first and then starts again, and
;; pays for its elements both times.
;; rootsteps.wast has the collections with much to visit.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (type $a (array (mut anyref)))
  (type $s (struct))
  (global $old (mut (ref null $a)) (ref.null $a))

  ;; Fills of an old array with a young object, more of them than the
  ;; store buffer holds, each make a minor collection first: 2,048 units
  (func (export "setup")
    (global.set $old (array.new_default $a (i32.const 10000)))
    (drop (array.new_default $a (i32.const 100000))))
  (func $fill
    (array.fill $a (global.get $old) (i32.const 0) (struct.new $s)
                   (i32.const 8193)))

  (func $cost (param $n i32) (result i64) (local $before i64)
    (local.set $before (call $fuel))
    (array.fill $a (global.get $old) (i32.const 0) (struct.new $s)
                   (local.get $n))
    (i64.sub (local.get $before) (call $fuel)))
  ;; what n more elements cost, once nothing else is young
  (func (export "twice") (param $n i32) (result i64)
    (drop (call $cost (i32.const 8193)))
    (i64.sub (call $cost (i32.add (i32.const 8193) (local.get $n)))
             (call $cost (i32.const 8193))))

  (func $fills (param $n i32)
    (loop $l
      (call $fill)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func $deep (param $d i32) (param $n i32)
    (if (local.get $d)
      (then (call $deep (i32.sub (local.get $d) (i32.const 1))
                        (local.get $n)))
      (else (call $fills (local.get $n)))))
  (func (export "frames") (param $d i32) (param $n i32)
    (call $deep (local.get $d) (local.get $n)))

  (type $many (func (param i32 i32) (result
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32)))
  (func $results (type $many)
    (if (i32.eqz (local.get 0))
      (then (call $fills (local.get 1)) (unreachable)))
    (call $results (i32.sub (local.get 0) (i32.const 1)) (local.get 1)))
  (func (export "results") (param $d i32) (param $n i32)
    (call $results (local.get $d) (local.get $n))
    (unreachable))

  (type $bytes (array (mut i8)))
  (type $longs (array (mut i64)))
  (func (export "bytes") (param $n i32)
    (local $b (ref null $bytes))
    (loop $l
      (local.set $b (array.new $bytes (i32.const 1) (i32.const 50000)))
      (array.fill $bytes (local.get $b) (i32.const 1) (i32.const 2)
                         (i32.const 40000))
      (array.copy $bytes $bytes (local.get $b) (i32.const 1)
                                (local.get $b) (i32.const 9)
                                (i32.const 40000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "longs") (param $n i32)
    (local $b (ref null $longs))
    (local.set $b (array.new_default $longs (i32.const 50000)))
    (loop $l
      (array.fill $longs (local.get $b) (i32.const 1) (i64.const 2)
                         (i32.const 40000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
)

(assert_return (invoke "setup"))
(assert_return (invoke "frames" (i32.const 0) (i32.const 200)))
(assert_return (invoke "frames" (i32.const 8000) (i32.const 200)))
(assert_trap (invoke "results" (i32.const 1000) (i32.const 200)) "unreachable")
(assert_return (invoke "bytes" (i32.const 100)))
(assert_return (invoke "longs" (i32.const 100)))
(assert_return (invoke "twice" (i32.const 1024)) (i64.const 256))
