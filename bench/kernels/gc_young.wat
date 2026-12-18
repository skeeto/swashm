;; gc_young (M12, design §11.8's benchmarks): the young generation's
;; throughput, with an old-to-young store each round. An array of 16,384
;; references, made first (M12's first minor collection promotes it);
;; each of n rounds makes a chain of four short-lived two-field structs
;; (an i32 and a reference to the next) and folds their values, then
;; makes one more struct and stores it at a random slot of the array
;; (xorshift32, as common.h's rng), replacing the occupant, and folds
;; the value of another random slot's occupant (null as 0). Most
;; allocation dies young; one store per round puts a young reference
;; into the old array, which M12's write barrier logs. The live set is
;; up to 16,384 nodes and the array, which M11's collector re-marks at
;; every collection. Hand-written; gc_young_lin.wat is its
;; linear-memory twin, gc_young.c its native reference. It uses only
;; M11's instructions, so master runs it too (run.py --gc --against).
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $node (struct (field $v i32) (field $next (ref null $node))))
  (type $slots (array (mut (ref null $node))))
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
    (local $i i32) (local $acc i32) (local $arr (ref $slots))
    (local $c (ref null $node)) (local $q (ref null $node))
    (local.set $arr (array.new_default $slots (i32.const 16384)))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        ;; a chain of four, the last made first in the walk
        (local.set $c (struct.new $node (local.get $i) (ref.null $node)))
        (local.set $c (struct.new $node
                        (i32.add (local.get $i) (i32.const 1)) (local.get $c)))
        (local.set $c (struct.new $node
                        (i32.add (local.get $i) (i32.const 2)) (local.get $c)))
        (local.set $c (struct.new $node
                        (i32.add (local.get $i) (i32.const 3)) (local.get $c)))
        (loop $fold
          (local.set $acc
            (i32.add (i32.mul (local.get $acc) (i32.const 31))
                     (struct.get $node $v (local.get $c))))
          (br_if $fold
            (i32.eqz (ref.is_null
              (local.tee $c (struct.get $node $next (local.get $c)))))))
        ;; one survivor, stored over a random slot's occupant
        (array.set $slots (local.get $arr)
                   (i32.and (call $rng) (i32.const 16383))
                   (struct.new $node (local.get $acc) (ref.null $node)))
        (local.set $q (array.get $slots (local.get $arr)
                        (i32.and (call $rng) (i32.const 16383))))
        (if (i32.eqz (ref.is_null (local.get $q)))
          (then
            (local.set $acc (i32.add (local.get $acc)
                                     (struct.get $node $v (local.get $q))))))
        (br_if $round (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
