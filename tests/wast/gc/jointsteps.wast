;; jointsteps.wast: exception collections that go through the GC heap too
;;
;; runner: --level 3.0 --steps 10
;;
;; Once a store has a type whose objects hold exnrefs, each collection of
;; the exception heap marks the GC heap as well, to follow them (§11.8),
;; and has to pay for that. Here it is an array of 200,000 exnrefs, all
;; null, and as in ../eh/rootsteps.wast each 64 KiB of new exceptions
;; bring a collection.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $exns (array (mut exnref)))
  (global $exns (mut (ref null $exns)) (ref.null $exns))
  (tag $big (param
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128))
  (func (export "make") (param $n i32)
    (global.set $exns (array.new_default $exns (local.get $n))))
  (func (export "drop") (param $n i32) (local $v v128)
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
)

(assert_return (invoke "drop" (i32.const 1000)))
(assert_return (invoke "make" (i32.const 200000)))
(assert_return (invoke "drop" (i32.const 1000)))
