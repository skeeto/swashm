;; gc_refs_lin (M11, design §11.8's benchmarks): gc_refs.wat's
;; linear-memory twin, the same i32-offset stores: node i at
;; 32768 + 8i (value, next offset, 0 for none), the array of node
;; offsets at 1024 + 4i, the chunk copied by memory.copy. gc_refs'
;; 1 MiB of dropped garbage, which only ages its objects for M12's
;; collector, has no counterpart here. Hand-written; gc_refs.c is the
;; native reference.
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

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $j i32) (local $t i32) (local $k i32)
    (local $acc i32) (local $x i32) (local $p i32)
    (loop $build
      (local.set $p (i32.add (i32.const 32768)
                             (i32.shl (local.get $i) (i32.const 3))))
      (i32.store (local.get $p)
                 (i32.mul (local.get $i) (i32.const 0x9e3779b1)))
      (i32.store offset=4 (local.get $p) (i32.const 0))
      (i32.store offset=1024 (i32.shl (local.get $i) (i32.const 2))
                 (local.get $p))
      (br_if $build (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (i32.const 4096))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        (local.set $t (i32.const 0))
        (loop $relink
          (local.set $j (i32.and (call $rng) (i32.const 4095)))
          (local.set $i (i32.and (call $rng) (i32.const 4095)))
          (i32.store offset=4
            (i32.load offset=1024 (i32.shl (local.get $j) (i32.const 2)))
            (i32.load offset=1024 (i32.shl (local.get $i) (i32.const 2))))
          (br_if $relink (i32.lt_s (local.tee $t (i32.add (local.get $t)
                                                          (i32.const 1)))
                                   (i32.const 64))))
        (local.set $t (i32.const 0))
        (loop $swap
          (local.set $j (i32.shl (i32.and (call $rng) (i32.const 4095))
                                 (i32.const 2)))
          (local.set $i (i32.shl (i32.and (call $rng) (i32.const 4095))
                                 (i32.const 2)))
          (local.set $x (i32.load offset=1024 (local.get $j)))
          (i32.store offset=1024 (local.get $j)
                     (i32.load offset=1024 (local.get $i)))
          (i32.store offset=1024 (local.get $i) (local.get $x))
          (br_if $swap (i32.lt_s (local.tee $t (i32.add (local.get $t)
                                                        (i32.const 1)))
                                 (i32.const 64))))
        (local.set $i (i32.rem_u (call $rng) (i32.const 3840)))
        (local.set $j (i32.rem_u (call $rng) (i32.const 3840)))
        (memory.copy
          (i32.add (i32.const 1024) (i32.shl (local.get $j) (i32.const 2)))
          (i32.add (i32.const 1024) (i32.shl (local.get $i) (i32.const 2)))
          (i32.const 1024))
        (local.set $x (i32.load offset=1024
                        (i32.shl (i32.and (local.get $k) (i32.const 4095))
                                 (i32.const 2))))
        (local.set $t (i32.const 0))
        (block $end
          (loop $follow
            (br_if $end (i32.eqz (local.get $x)))
            (local.set $acc (i32.add (i32.mul (local.get $acc)
                                              (i32.const 31))
                                     (i32.load (local.get $x))))
            (local.set $x (i32.load offset=4 (local.get $x)))
            (br_if $follow (i32.lt_s (local.tee $t (i32.add (local.get $t)
                                                            (i32.const 1)))
                                     (i32.const 16)))))
        (br_if $round (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
