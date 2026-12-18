;; gc_tree_lin (M11, design §11.8's benchmarks): gc_tree.wat's
;; linear-memory twin: nodes of two offsets (left, right; 0 for none)
;; bumped from an arena at 1024, the long-lived tree first, the arena
;; reset to just past it after each round. Hand-written; gc_tree.c is
;; the native reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (memory 3)
  (global $top (mut i32) (i32.const 1024))

  (func $build (param $d i32) (result i32)
    (local $l i32) (local $r i32) (local $t i32)
    (if (local.get $d)
      (then
        (local.set $d (i32.sub (local.get $d) (i32.const 1)))
        (local.set $l (call $build (local.get $d)))
        (local.set $r (call $build (local.get $d)))))
    (local.set $t (global.get $top))
    (global.set $top (i32.add (local.get $t) (i32.const 8)))
    (i32.store (local.get $t) (local.get $l))
    (i32.store offset=4 (local.get $t) (local.get $r))
    (local.get $t))

  (func $count (param $t i32) (result i32)
    (local $l i32)
    (local.set $l (i32.load (local.get $t)))
    (if (result i32) (i32.eqz (local.get $l))
      (then (i32.const 1))
      (else
        (i32.add (i32.add (i32.const 1) (call $count (local.get $l)))
                 (call $count (i32.load offset=4 (local.get $t)))))))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $acc i32) (local $keep i32) (local $base i32)
    (local.set $keep (call $build (i32.const 12)))
    (local.set $base (global.get $top))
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
        (global.set $top (local.get $base))
        (br_if $round (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                       (i32.const 1)))
                                (local.get $n)))))
    (i32.add (i32.mul (local.get $acc) (i32.const 31))
             (call $count (local.get $keep)))))
