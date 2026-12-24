;; widespans.wast: frames with much between their exnrefs
;;
;; runner: --level 3.0 --steps 2
;;
;; As ../gc/widespans.wast, for the exception heap's own collections, which
;; go through the frames by the same maps. Up to 0.5.0 one tested each slot
;; between a frame's first exnref and its last, for the one unit of fuel
;; that the frame costs: 6.5 steps a unit here, and 350 in frames of 996
;; parameters. Each 16th exception here makes a collection, 9 in params and
;; 10 in held, that goes through frames, each
;;   - params: with a reference before and one after 50 v128 parameters;
;;   - held: with two results of a call, before and after 50 v128s, twice.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (tag $e (param
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128))
  (func $payload (result
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128)
    (local $v v128)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v))
  (func $collect (param $n i32)
    (loop $l
      (block $c (result exnref)
        (try_table (catch_all_ref $c) (call $payload) (throw $e))
        (unreachable))
      (drop)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (type $wide (func (param i32 exnref
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    exnref)))
  (func $params (type $wide)
    (if (i32.eqz (local.get 0))
      (then (call $collect (i32.const 160)) (return)))
    (call $params (i32.sub (local.get 0) (i32.const 1))
      (local.get 1) (local.get 2) (local.get 3) (local.get 4)
      (local.get 5) (local.get 6) (local.get 7) (local.get 8)
      (local.get 9) (local.get 10) (local.get 11) (local.get 12)
      (local.get 13) (local.get 14) (local.get 15) (local.get 16)
      (local.get 17) (local.get 18) (local.get 19) (local.get 20)
      (local.get 21) (local.get 22) (local.get 23) (local.get 24)
      (local.get 25) (local.get 26) (local.get 27) (local.get 28)
      (local.get 29) (local.get 30) (local.get 31) (local.get 32)
      (local.get 33) (local.get 34) (local.get 35) (local.get 36)
      (local.get 37) (local.get 38) (local.get 39) (local.get 40)
      (local.get 41) (local.get 42) (local.get 43) (local.get 44)
      (local.get 45) (local.get 46) (local.get 47) (local.get 48)
      (local.get 49) (local.get 50) (local.get 51) (local.get 52)))
  (func (export "params") (param $d i32) (local $v v128)
    (call $params (local.get $d) (ref.null exn)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v)
      (ref.null exn)))

  (func $two (result exnref
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    exnref) (local $v v128)
    (ref.null exn)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v)
    (ref.null exn))
  (func $held (param $d i32)
    (call $two) (call $two)
    (if (local.get $d)
      (then (call $held (i32.sub (local.get $d) (i32.const 1))))
      (else (call $collect (i32.const 160))))
    (return))
  (func (export "held") (param $d i32)
    (call $held (local.get $d)))
)

(assert_return (invoke "params" (i32.const 1000)))
(assert_return (invoke "held" (i32.const 500)))
