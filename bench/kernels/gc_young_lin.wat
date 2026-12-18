;; gc_young_lin (M12, design §11.8's benchmarks): gc_young.wat's
;; linear-memory twin. The 16,384 slots are offsets at 0 (0 for none),
;; the four temporaries a fixed block at 65536, and the stored nodes,
;; 8 bytes each (the value, then the next offset), come from a pool at
;; 65568 with a free list threaded through their next fields: a replaced
;; occupant is pushed, and the next stored node pops it. Hand-written;
;; gc_young.c is the native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 4)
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
    (local $i i32) (local $acc i32) (local $c i32) (local $q i32)
    (local $o i32) (local $s i32) (local $old i32)
    (local $free i32) (local $top i32)
    (local.set $top (i32.const 65568))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        ;; a chain of four in the fixed block, the last first in the walk
        (i32.store (i32.const 65536) (local.get $i))
        (i32.store (i32.const 65540) (i32.const 0))
        (i32.store (i32.const 65544) (i32.add (local.get $i) (i32.const 1)))
        (i32.store (i32.const 65548) (i32.const 65536))
        (i32.store (i32.const 65552) (i32.add (local.get $i) (i32.const 2)))
        (i32.store (i32.const 65556) (i32.const 65544))
        (i32.store (i32.const 65560) (i32.add (local.get $i) (i32.const 3)))
        (i32.store (i32.const 65564) (i32.const 65552))
        (local.set $c (i32.const 65560))
        (loop $fold
          (local.set $acc
            (i32.add (i32.mul (local.get $acc) (i32.const 31))
                     (i32.load (local.get $c))))
          (br_if $fold (local.tee $c (i32.load offset=4 (local.get $c)))))
        ;; one survivor from the free list or the pool, stored over a
        ;; random slot's occupant, which goes on the free list
        (if (local.get $free)
          (then
            (local.set $o (local.get $free))
            (local.set $free (i32.load offset=4 (local.get $o))))
          (else
            (local.set $o (local.get $top))
            (local.set $top (i32.add (local.get $top) (i32.const 8)))))
        (i32.store (local.get $o) (local.get $acc))
        (i32.store offset=4 (local.get $o) (i32.const 0))
        (local.set $s (i32.shl (i32.and (call $rng) (i32.const 16383))
                               (i32.const 2)))
        (local.set $old (i32.load (local.get $s)))
        (i32.store (local.get $s) (local.get $o))
        (if (local.get $old)
          (then
            (i32.store offset=4 (local.get $old) (local.get $free))
            (local.set $free (local.get $old))))
        (local.set $q (i32.load
                        (i32.shl (i32.and (call $rng) (i32.const 16383))
                                 (i32.const 2))))
        (if (local.get $q)
          (then
            (local.set $acc (i32.add (local.get $acc)
                                     (i32.load (local.get $q))))))
        (br_if $round (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
