;; i31alias.wast: an anyref local's value, narrowed to an i31ref
;;
;; runner: --level 3.0
;;
;; i31word.wast's other direction. The word of an anyref or eqref counts
;; as a reference, even if it is an i31, and a collection of exceptions
;; may take it for a handle: 999's is that of the 500th exception, which
;; it then keeps, with all that it holds (§11.8). An i31ref doesn't count.
;; A value counts by its type when it was pushed. A br_on_cast_fail to
;; (ref i31) leaves it where it is, so it counts as before. A
;; ref.as_non_null, or a cast that can't fail, pushes it again as an
;; i31ref, and it doesn't any more. In optimized code it may all the while
;; be in its anyref local, and goes to its slot on the stack only when the
;; local changes. By then only that count tells whether it gets a node
;; there, as in plain and debug code (xlat_exn.cpp's xrefmatall): the
;; local is an anyref either way, and the value's type an i31ref.
;;
;; "make" makes a list of 500 exceptions for each value below, which is
;; the handle of its last, that holds the others. It makes them all first,
;; since a handle whose exception has died never comes back. The results
;; are the same either way, so what fails is a digest, whose fuel then
;; differs between plain and optimized code
;; (wast-gc-i31alias-digest-plain), if any one of them is wrong.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $e (func (param i64 i64 i64 exnref)))
  (tag $t (type $e))
  (table $lists 7 exnref)

  ;; an exception that holds x
  (func $new (param $x exnref) (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $t (i64.const 0) (i64.const 0) (i64.const 0) (local.get $x)))
      (unreachable)))

  ;; 500 exceptions, each holding the one before
  (func $list (result exnref)
    (local $n i32) (local $x exnref)
    (local.set $n (i32.const 500))
    (loop $l
      (local.set $x (call $new (local.get $x)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
    (local.get $x))

  (func (export "make")
    (local $i i32)
    (loop $l
      (table.set $lists (local.get $i) (call $list))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $l (i32.lt_u (local.get $i) (table.size $lists)))))

  (func $garbage
    (local $n i32)
    (local.set $n (i32.const 20000))
    (loop $l
      (drop (call $new (ref.null exn)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  ;; the handle of list i as an i31, which alone may now keep it
  (func $word (param $i i32) (result anyref)
    (table.set $lists (local.get $i) (ref.null exn))
    (ref.i31 (i32.add (i32.mul (local.get $i) (i32.const 1000))
                      (i32.const 999))))

  ;; pushed again by ref.as_non_null
  (func (export "nonnull") (param $i i32) (result i32)
    (local $r anyref)
    (local.set $r (call $word (local.get $i)))
    (block $not (result anyref)
      (br_on_cast_fail $not anyref (ref i31) (local.get $r))
      (ref.as_non_null)
      (local.set $r (ref.null any))
      (call $garbage)
      (return (i31.get_u)))
    (drop)
    (i32.const -1))

  ;; by a cast that can't fail
  (func (export "cast") (param $i i32) (result i32)
    (local $r eqref)
    (local.set $r (ref.cast eqref (call $word (local.get $i))))
    (block $not (result eqref)
      (br_on_cast_fail $not eqref (ref i31) (local.get $r))
      (ref.cast i31ref)
      (local.set $r (ref.null eq))
      (call $garbage)
      (return (i31.get_u)))
    (drop)
    (i32.const -1))

  ;; two of them: the first local.set takes both to their slots
  (func (export "two") (param $i i32) (result i32)
    (local $r anyref) (local $q anyref)
    (local.set $r (call $word (local.get $i)))
    (local.set $q (call $word (i32.add (local.get $i) (i32.const 1))))
    (block $not (result anyref)
      (br_on_cast_fail $not anyref (ref i31) (local.get $r))
      (ref.as_non_null)
      (br_on_cast_fail $not anyref (ref i31) (local.get $q))
      (ref.cast i31ref)
      (local.set $r (ref.null any))
      (local.set $q (ref.null any))
      (call $garbage)
      (local.set $i (i31.get_u))
      (return (i32.add (i31.get_u) (local.get $i))))
    (drop)
    (i32.const -1))

  ;; two again, of which only the upper is pushed again: the lower counts
  (func (export "lower") (param $i i32) (result i32)
    (local $r anyref) (local $q anyref)
    (local.set $r (call $word (local.get $i)))
    (local.set $q (call $word (i32.add (local.get $i) (i32.const 1))))
    (block $not (result anyref)
      (br_on_cast_fail $not anyref (ref i31) (local.get $r))
      (br_on_cast_fail $not anyref (ref i31) (local.get $q))
      (ref.as_non_null)
      (local.set $r (ref.null any))
      (local.set $q (ref.null any))
      (call $garbage)
      (local.set $i (i31.get_u))
      (return (i32.add (i31.get_u) (local.get $i))))
    (drop)
    (i32.const -1))

  ;; not pushed again: it counts
  (func (export "once") (param $i i32) (result i32)
    (local $r anyref)
    (local.set $r (call $word (local.get $i)))
    (block $not (result anyref)
      (br_on_cast_fail $not anyref (ref i31) (local.get $r))
      (local.set $r (ref.null any))
      (call $garbage)
      (return (i31.get_u)))
    (drop)
    (i32.const -1)))

(assert_return (invoke "make"))
(assert_return (invoke "nonnull" (i32.const 0)) (i32.const 999))
(assert_return (invoke "cast" (i32.const 1)) (i32.const 1999))
(assert_return (invoke "two" (i32.const 2)) (i32.const 6998))
(assert_return (invoke "lower" (i32.const 4)) (i32.const 10998))
(assert_return (invoke "once" (i32.const 6)) (i32.const 6999))
