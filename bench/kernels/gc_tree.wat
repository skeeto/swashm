;; gc_tree (M11, design §11.8's benchmarks): binary trees built, walked
;; and dropped. A long-lived tree of depth 12, then n rounds each
;; building a tree of depth 4 + (i & 7) of immutable two-reference
;; structs, counting its nodes and dropping it to the collector; the
;; long-lived tree is counted at the end. Hand-written; gc_tree_lin.wat
;; is its linear-memory twin, gc_tree.c its native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (rec (type $t (struct (field $l (ref null $t)) (field $r (ref null $t)))))

  (func $build (param $d i32) (result (ref $t))
    (if (result (ref $t)) (local.get $d)
      (then
        (local.set $d (i32.sub (local.get $d) (i32.const 1)))
        (struct.new $t (call $build (local.get $d))
                       (call $build (local.get $d))))
      (else (struct.new $t (ref.null $t) (ref.null $t)))))

  (func $count (param $t (ref $t)) (result i32)
    (local $l (ref null $t))
    (local.set $l (struct.get $t $l (local.get $t)))
    (if (result i32) (ref.is_null (local.get $l))
      (then (i32.const 1))
      (else
        (i32.add (i32.add (i32.const 1)
                          (call $count (ref.as_non_null (local.get $l))))
                 (call $count (ref.as_non_null
                                (struct.get $t $r (local.get $t))))))))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $acc i32) (local $keep (ref null $t))
    (local.set $keep (call $build (i32.const 12)))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        (local.set $acc
          (i32.add (i32.add (i32.mul (local.get $acc) (i32.const 31))
                            (call $count (call $build
                              (i32.add (i32.const 4)
                                       (i32.and (local.get $i)
                                                (i32.const 7))))))
                   (local.get $i)))
        (br_if $round (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (i32.add (i32.mul (local.get $acc) (i32.const 31))
             (call $count (ref.as_non_null (local.get $keep))))))
