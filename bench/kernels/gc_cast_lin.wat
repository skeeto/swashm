;; gc_cast_lin (M11, design §11.8's benchmarks): gc_cast.wat's
;; linear-memory twin: value i's record at 8192 + 32i (kind, id, a, b,
;; c as i32s), its offset at 1024 + 4i, and the dispatch an if-chain on
;; the kind in the cast chain's order: circle, square, rectangle,
;; triangle, then the integer. Hand-written; gc_cast.c is the native
;; reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 1)
  (global $rng (mut i32) (i32.const 0x12345678))

  (func $rng (result i32)
    (local $x i32)
    (local.set $x (global.get $rng))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shl (local.get $x) (i32.const 13))))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shr_u (local.get $x) (i32.const 17))))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shl (local.get $x) (i32.const 5))))
    (global.set $rng (local.get $x))
    (local.get $x))

  (func $make (param $i i32) (result i32)
    (local $p i32) (local $k i32) (local $a i32)
    (local.set $p (i32.add (i32.const 8192)
                           (i32.shl (local.get $i) (i32.const 5))))
    (local.set $k (i32.rem_u (call $rng) (i32.const 5)))
    (local.set $a (i32.rem_u (call $rng) (i32.const 100)))
    (i32.store (local.get $p) (local.get $k))
    (i32.store offset=4 (local.get $p) (local.get $i))
    (i32.store offset=8 (local.get $p) (local.get $a))
    (i32.store offset=12 (local.get $p)
      (if (result i32) (i32.eq (local.get $k) (i32.const 2))
        (then (local.get $a))
        (else (i32.rem_u (call $rng) (i32.const 100)))))
    (i32.store offset=16 (local.get $p)
               (i32.rem_u (call $rng) (i32.const 100)))
    (local.get $p))

  (func $dispatch (param $p i32) (param $k i32) (result i32)
    (local $kind i32)
    (local.set $kind (i32.load (local.get $p)))
    (if (i32.eqz (local.get $kind))
      (then (return (i32.add (i32.mul (i32.mul (i32.load offset=8
                                                 (local.get $p))
                                               (i32.load offset=8
                                                 (local.get $p)))
                                      (i32.const 3))
                             (i32.load offset=4 (local.get $p))))))
    (if (i32.eq (local.get $kind) (i32.const 2))
      (then (return (i32.add (i32.mul (i32.load offset=8 (local.get $p))
                                      (i32.load offset=8 (local.get $p)))
                             (i32.load offset=4 (local.get $p))))))
    (if (i32.eq (local.get $kind) (i32.const 1))
      (then (return (i32.add (i32.mul (i32.load offset=8 (local.get $p))
                                      (i32.load offset=12 (local.get $p)))
                             (i32.load offset=4 (local.get $p))))))
    (if (i32.eq (local.get $kind) (i32.const 3))
      (then (return (i32.add (i32.add (i32.add (i32.load offset=8
                                                 (local.get $p))
                                               (i32.load offset=12
                                                 (local.get $p)))
                                      (i32.load offset=16 (local.get $p)))
                             (i32.load offset=4 (local.get $p))))))
    (i32.xor (i32.load offset=8 (local.get $p)) (local.get $k)))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $k i32) (local $acc i32)
    (loop $init
      (i32.store offset=1024 (i32.shl (local.get $i) (i32.const 2))
                 (call $make (local.get $i)))
      (br_if $init (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 1024))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $pass
        (local.set $i (i32.const 0))
        (loop $each
          (local.set $acc
            (i32.add (i32.mul (local.get $acc) (i32.const 31))
                     (call $dispatch
                       (i32.load offset=1024
                         (i32.shl (local.get $i) (i32.const 2)))
                       (local.get $k))))
          (br_if $each (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                        (i32.const 1)))
                                 (i32.const 1024))))
        (br_if $pass (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.get $acc)))
