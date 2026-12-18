;; gc_refs (M11, design §11.8's benchmarks; review P10): reference
;; stores into old objects, a baseline for M12's write barrier. M nodes
;; and an array of references to them, then 1 MiB of garbage (four i8
;; arrays of 256 KiB, dropped), whose allocation runs M12's minor
;; collections and so promotes the nodes and the array: the timed
;; stores hit old objects, the barrier's steady state (M12 contract
;; revision, review P1; on master the garbage is only garbage, so
;; run.py --against compares like with like). Each of n rounds relinks 64
;; random nodes to random others (struct.set), swaps 64 random pairs of
;; the array (array.set) and copies a random chunk of 256 entries over
;; another (array.copy, overlapping as memmove), then follows 16 links
;; from one entry, mixing values into the checksum. Hand-written;
;; gc_refs_lin.wat is its linear-memory twin, gc_refs.c its native
;; reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $node (struct (field $val i32) (field $next (mut (ref null $node)))))
  (type $nodes (array (mut (ref null $node))))
  (type $bytes (array (mut i8)))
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
    (local $acc i32) (local $arr (ref $nodes)) (local $x (ref null $node))
    (local.set $arr (array.new_default $nodes (i32.const 4096)))
    (loop $build
      (array.set $nodes (local.get $arr) (local.get $i)
        (struct.new $node (i32.mul (local.get $i) (i32.const 0x9e3779b1))
                          (ref.null $node)))
      (br_if $build (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (i32.const 4096))))
    (local.set $i (i32.const 0))
    (loop $promote
      (drop (array.new_default $bytes (i32.const 262144)))
      (br_if $promote (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                       (i32.const 1)))
                                (i32.const 4))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        (local.set $t (i32.const 0))
        (loop $relink
          (local.set $j (i32.and (call $rng) (i32.const 4095)))
          (local.set $i (i32.and (call $rng) (i32.const 4095)))
          (struct.set $node $next
                      (array.get $nodes (local.get $arr) (local.get $j))
                      (array.get $nodes (local.get $arr) (local.get $i)))
          (br_if $relink (i32.lt_s (local.tee $t (i32.add (local.get $t)
                                                          (i32.const 1)))
                                   (i32.const 64))))
        (local.set $t (i32.const 0))
        (loop $swap
          (local.set $j (i32.and (call $rng) (i32.const 4095)))
          (local.set $i (i32.and (call $rng) (i32.const 4095)))
          (local.set $x (array.get $nodes (local.get $arr) (local.get $j)))
          (array.set $nodes (local.get $arr) (local.get $j)
                     (array.get $nodes (local.get $arr) (local.get $i)))
          (array.set $nodes (local.get $arr) (local.get $i) (local.get $x))
          (br_if $swap (i32.lt_s (local.tee $t (i32.add (local.get $t)
                                                        (i32.const 1)))
                                 (i32.const 64))))
        (local.set $i (i32.rem_u (call $rng) (i32.const 3840)))
        (local.set $j (i32.rem_u (call $rng) (i32.const 3840)))
        (array.copy $nodes $nodes (local.get $arr) (local.get $j)
                    (local.get $arr) (local.get $i) (i32.const 256))
        (local.set $x (array.get $nodes (local.get $arr)
                        (i32.and (local.get $k) (i32.const 4095))))
        (local.set $t (i32.const 0))
        (block $end
          (loop $follow
            (br_if $end (ref.is_null (local.get $x)))
            (local.set $acc (i32.add (i32.mul (local.get $acc)
                                              (i32.const 31))
                                     (struct.get $node $val (local.get $x))))
            (local.set $x (struct.get $node $next (local.get $x)))
            (br_if $follow (i32.lt_s (local.tee $t (i32.add (local.get $t)
                                                            (i32.const 1)))
                                     (i32.const 16)))))
        (br_if $round (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (local.get $acc)))
