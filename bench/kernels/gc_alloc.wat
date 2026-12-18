;; gc_alloc (M11, design §11.8's benchmarks): the collector's
;; throughput on short-lived objects. Each of n rounds allocates a
;; two-field struct, keeps it in a ring of 16 references (array.set),
;; and reads a field of one still in the ring; every other object dies
;; within 16 rounds. Hand-written; gc_alloc_lin.wat is its
;; linear-memory twin, gc_alloc.c its native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $o (struct (field $a i32) (field $b i32)))
  (type $ring (array (mut (ref null $o))))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $acc i32) (local $ring (ref $ring))
    (local $o (ref $o)) (local $q (ref null $o))
    (local.set $ring (array.new_default $ring (i32.const 16)))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        (local.set $o (struct.new $o (local.get $i) (local.get $acc)))
        (array.set $ring (local.get $ring)
                   (i32.and (local.get $i) (i32.const 15)) (local.get $o))
        (local.set $q (array.get $ring (local.get $ring)
                        (i32.and (i32.mul (local.get $i) (i32.const 7))
                                 (i32.const 15))))
        (local.set $acc
          (i32.add (i32.add (i32.mul (local.get $acc) (i32.const 31))
                            (struct.get $o $a (local.get $o)))
                   (if (result i32) (ref.is_null (local.get $q))
                     (then (i32.const 0))
                     (else (struct.get $o $b (local.get $q))))))
        (br_if $round (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
