;; i31word.wast: an i31ref that becomes an anyref counts as a reference
;;
;; runner: --level 3.0
;;
;; An i31ref isn't traced, but as an anyref or eqref the same word is,
;; and a collection of exceptions may take it for a handle, and keep that
;; exception and all it holds (§11.8): 999's word, 1999, is the 500th
;; exception's handle. For a cast that can't fail optimized code emits
;; nothing. Were the value to stay where it is, in an i31ref local, no
;; collection would look at it. In plain and debug code it is on the
;; stack, in the map, so what a collection finds alive, and its cost,
;; would depend on the translation. So it goes to its slot there too
;; (xlat_exn.cpp's xrefpush).
;;
;; Here two such values wait below a call, one of each type, and each is
;; the handle of the last of 500 exceptions, which holds the others. The
;; result is the same either way, so what fails is a digest, whose fuel
;; then differs between plain and optimized code
;; (wast-gc-i31word-digest-plain), even if only one of the two is missed.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $e (func (param i64 i64 i64 exnref)))
  (tag $t (type $e))
  (global $a (mut exnref) (ref.null exn))
  (global $b (mut exnref) (ref.null exn))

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

  (func $garbage
    (local $n i32)
    (local.set $n (i32.const 20000))
    (loop $l
      (drop (call $new (ref.null exn)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func (export "run") (param $k i32) (result i32)
    (local $i i31ref) (local $j i31ref)
    (local.set $i (ref.i31 (local.get $k)))
    (local.set $j (ref.i31 (i32.add (local.get $k) (i32.const 1000))))
    (global.set $a (call $list))
    (global.set $b (call $list))
    (global.set $a (ref.null exn))
    (global.set $b (ref.null exn))
    (ref.cast anyref (local.get $i))
    (ref.cast eqref (local.get $j))
    (call $garbage)
    (i31.get_u (ref.cast (ref i31)))
    (local.set $k)
    (i31.get_u (ref.cast (ref i31)))
    (i32.add (local.get $k))))

(assert_return (invoke "run" (i32.const 999)) (i32.const 2998))
