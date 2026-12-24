;; exnfields.wast: objects full of exnrefs, which a collection steps over
;;
;; runner: --level 3.0 --gcmax 98304 --gcyoung 4 --steps 9
;;
;; Exnrefs belong to the other heap, so a collection of this one only goes
;; past an object's exnref fields. It did so one by one, twice, and up to
;; 0.5.0 for nothing: 191 steps for a unit of fuel, when minor collections
;; went through 1,000 old structs of 8,000 such fields. Now any field that
;; is gone past costs an eighth of a unit, as one that is followed does,
;; so 8 steps a unit is what these come near.
;;
;; The cage has room for 32 KiB of objects. 40 structs of 100 exnrefs fill
;; it but for two small arrays, so that every array after them needs a
;; major collection. In GC stress mode 3 the store into $last, which is
;; old, has the minor ones go through all old objects too.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $e (struct (field anyref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)
    (field exnref) (field exnref) (field exnref) (field exnref)))
  (type $kept (array (mut (ref null $e))))
  (type $b (array (mut i8)))
  (type $last (array (mut (ref null $b))))
  (global $kept (mut (ref null $kept)) (ref.null $kept))
  (global $last (mut (ref null $last)) (ref.null $last))

  (func (export "keep") (param $n i32)
    (global.set $kept (array.new_default $kept (local.get $n)))
    (global.set $last (array.new_default $last (i32.const 1)))
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (array.set $kept (global.get $kept) (local.get $n)
                       (struct.new_default $e))
      (br_if $l (local.get $n))))
  (func (export "collect") (param $n i32)
    (loop $l
      (array.set $last (global.get $last) (i32.const 0)
                       (array.new_default $b (i32.const 96)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
)

(assert_return (invoke "keep" (i32.const 40)))
(assert_return (invoke "collect" (i32.const 100)))
