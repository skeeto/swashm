;; rootsteps.wast: exception collections with much to visit
;;
;; runner: --level 3.0 --steps 5
;;
;; As in ../gc/rootsteps.wast, for the exception heap's own collections,
;; but with a bound of 5 steps a unit. One comes when the new exceptions
;; take 64 KiB, or as many bytes as are alive, or 8 for each root,
;; whichever is most.
;;   - locals: with 60,000 roots in 240 frames, which allow for 2
;;     collections. If they were no part of the work there would be 15,
;;     each through all of them, for nothing;
;;   - drop: with 20,000 exceptions alive, in a table;
;;   - dropbig: with a table of 3 million exnrefs too, as with locals.
;;
;; This is free and unencumbered software released into the public domain.

(module $drop
  (tag $e)
  (tag $big (param
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128))
  (func $new (export "new") (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h) (throw $e))
      (unreachable)))
  (func (export "drop") (param $n i32)
    (loop $l
      (drop (call $new))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func $dropbig (export "dropbig") (param $n i32) (local $v v128)
    (loop $l
      (block $h (result exnref)
        (try_table (catch_all_ref $h)
          (throw $big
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
            (local.get $v) (local.get $v)))
        (unreachable))
      (drop)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func $locals (param $n i32) (param $d i32) (local
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref
    exnref exnref exnref exnref exnref exnref exnref exnref exnref exnref)
    (if (local.get $d)
      (then (call $locals (local.get $n)
                          (i32.sub (local.get $d) (i32.const 1))))
      (else (call $dropbig (local.get $n)))))
  (func (export "locals") (param $n i32)
    (call $locals (local.get $n) (i32.const 239))))
(assert_return (invoke "locals" (i32.const 1000)))
(register "drop" $drop)

(module
  (import "drop" "new" (func $new (result exnref)))
  (table $kept 20000 exnref)
  (func (export "keep") (param $n i32)
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (table.set $kept (local.get $n) (call $new))
      (br_if $l (local.get $n)))))
(assert_return (invoke "keep" (i32.const 20000)))
(assert_return (invoke $drop "drop" (i32.const 200000)))

(module $table
  (table 3000000 exnref))
(assert_return (invoke $drop "dropbig" (i32.const 5000)))
