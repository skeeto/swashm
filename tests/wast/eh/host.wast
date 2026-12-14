;; host.wast: exceptions and the host, and tags across instances
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; The runner's swashm module (spectest.cpp): a host tag, host functions
;; that throw (swashm_newexn, swashm_throw), return a host-made exnref,
;; rethrow an exnref Wasm made, and read an exception's tag and
;; argument; a nested call's uncaught exception passed through a host
;; frame (swashm.reenter) and caught beyond it; imported and exported
;; tags, which are their maker's identity in every instance, re-exports
;; included, while a tag of the same type defined elsewhere is another.
;;
;; This is free and unencumbered software released into the public domain.

(module $A
  (import "swashm" "tag" (tag $ht (param i32)))
  (import "swashm" "throw" (func $hthrow (param i32)))
  (import "swashm" "newexn" (func $newexn (param i32) (result exnref)))
  (import "swashm" "rethrow" (func $rethrow (param exnref)))
  (import "swashm" "exnarg" (func $exnarg (param exnref) (result i32)))
  (import "swashm" "reenter" (func $reenter (param funcref i32) (result i32)))
  (import "swashm" "collect" (func $collect))
  (tag $e1 (export "e1") (param i32))
  (export "ht" (tag $ht))

  (func $make (param i32) (result exnref)
    (block $h (result i32 exnref)
      (try_table (catch_ref $e1 $h) (throw $e1 (local.get 0)))
      (unreachable))
    (return))

  ;; The host's throw, caught by the imported tag
  (func (export "catch-host") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $ht $h) (call $hthrow (local.get 0)))
      (i32.const -1)))
  (func (export "catch-host-all") (param i32) (result i32)
    (block $h (result exnref)
      (try_table (catch_all_ref $h) (call $hthrow (local.get 0)))
      (return (i32.const -1)))
    (call $exnarg))
  (func (export "throw-host") (param i32) (call $hthrow (local.get 0)))
  (func (export "miss-host") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e1 $h) (call $hthrow (local.get 0)))
      (i32.const -1)))

  ;; A host-made exception, thrown by Wasm
  (func (export "newexn") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $ht $h) (throw_ref (call $newexn (local.get 0))))
      (i32.const -1)))
  (func (export "newexn-kept") (param i32) (result i32)
    (local $x exnref)
    (local.set $x (call $newexn (local.get 0)))
    (call $collect)
    (drop (call $make (i32.const 0)))
    (call $collect)
    (call $exnarg (local.get $x)))

  ;; What the host reads of exceptions
  (func (export "exnarg-wasm") (param i32) (result i32)
    (call $exnarg (call $make (local.get 0))))
  (func (export "exnarg-null") (result i32)
    (call $exnarg (ref.null exn)))
  (func (export "exnarg-caught") (param i32) (result i32)
    (block $h (result i32 exnref)
      (try_table (catch_ref $ht $h) (call $hthrow (local.get 0)))
      (unreachable))
    (call $exnarg)
    (i32.add))

  ;; The host throws an exception Wasm made: it keeps its tag
  (func (export "rethrow") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e1 $h) (call $rethrow (call $make (local.get 0))))
      (i32.const -1)))
  (func (export "rethrow-host") (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $ht $h)
        (call $rethrow (call $newexn (local.get 0))))
      (i32.const -1)))
  (func (export "rethrow-null") (call $rethrow (ref.null exn)))

  ;; A nested call's exception passes out through the host frame
  (func $inner (param i32) (result i32)
    (if (local.get 0) (then (throw $e1 (local.get 0))))
    (i32.const 100))
  (func $innerhost (param i32) (result i32)
    (call $hthrow (local.get 0))
    (i32.const 100))
  (func $innercatch (param i32) (result i32)
    (block $h (result i32)
      (try_table (catch $e1 $h) (drop (call $inner (local.get 0))))
      (i32.const 200)))
  (elem declare func $inner $innerhost $innercatch)
  (func (export "reenter") (param i32) (result i32)
    (block $h (result i32)
      (try_table (result i32) (catch $e1 $h)
        (call $reenter (ref.func $inner) (local.get 0)))
      (return (i32.add (i32.const 1000)))))
  (func (export "reenter-host") (param i32) (result i32)
    (block $h (result i32)
      (try_table (result i32) (catch $ht $h)
        (call $reenter (ref.func $innerhost) (local.get 0)))
      (return (i32.add (i32.const 1000)))))
  (func (export "reenter-caught") (param i32) (result i32)
    (block $h (result i32)
      (try_table (result i32) (catch $e1 $h)
        (call $reenter (ref.func $innercatch) (local.get 0)))
      (return (i32.add (i32.const 1000))))
    (i32.add (i32.const 2000)))
  (func (export "reenter-uncaught") (param i32) (result i32)
    (call $reenter (ref.func $inner) (local.get 0)))

  (func (export "throw") (param i32) (throw $e1 (local.get 0)))
)
(register "A" $A)

(assert_return (invoke "catch-host" (i32.const 5)) (i32.const 5))
(assert_return (invoke "catch-host-all" (i32.const 6)) (i32.const 6))
(assert_exception (invoke "throw-host" (i32.const 7)))
(assert_exception (invoke "miss-host" (i32.const 7)))
(assert_return (invoke "newexn" (i32.const 8)) (i32.const 8))
(assert_return (invoke "newexn-kept" (i32.const 9)) (i32.const 9))
(assert_return (invoke "exnarg-wasm" (i32.const 1)) (i32.const -2))
(assert_return (invoke "exnarg-null") (i32.const -1))
(assert_return (invoke "exnarg-caught" (i32.const 10)) (i32.const 20))
(assert_return (invoke "rethrow" (i32.const 11)) (i32.const 11))
(assert_return (invoke "rethrow-host" (i32.const 12)) (i32.const 12))
(assert_trap (invoke "rethrow-null") "swashm.rethrow: bad word")
(assert_return (invoke "reenter" (i32.const 0)) (i32.const 1100))
(assert_return (invoke "reenter" (i32.const 13)) (i32.const 13))
(assert_return (invoke "reenter-host" (i32.const 14)) (i32.const 14))
(assert_return (invoke "reenter-caught" (i32.const 15)) (i32.const 1015))
(assert_return (invoke "reenter-caught" (i32.const 0)) (i32.const 1200))
(assert_exception (invoke "reenter-uncaught" (i32.const 16)))
(assert_return (invoke "reenter-uncaught" (i32.const 0)) (i32.const 100))

;; Tags across instances: an import is the exporter's tag, through any
;; number of re-exports; a tag of the same type defined elsewhere, or
;; the host's, is another
(module $B
  (import "A" "e1" (tag $ae (param i32)))
  (import "A" "throw" (func $athrow (param i32)))
  (import "swashm" "tag" (tag $ht (param i32)))
  (tag $own (param i32))
  (export "ae" (tag $ae))
  (export "own" (tag $own))
  (func (export "which") (param i32) (result i32)
    (block $c (result i32)
      (block $b (result i32)
        (block $a (result i32)
          (try_table (catch $own $b) (catch $ht $c) (catch $ae $a)
            (call $athrow (local.get 0)))
          (return (i32.const -1)))
        (return (i32.add (i32.const 1000))))
      (return (i32.add (i32.const 2000))))
    (i32.add (i32.const 3000)))
  (func (export "throw-own") (param i32) (throw $own (local.get 0)))
  (func (export "throw-ae") (param i32) (throw $ae (local.get 0)))
)
(register "B" $B)
(assert_return (invoke $B "which" (i32.const 1)) (i32.const 1001))

(module $C
  (import "B" "ae" (tag $ae (param i32)))
  (import "B" "own" (tag $own (param i32)))
  (import "A" "ht" (tag $ht (param i32)))
  (import "B" "throw-own" (func $throwown (param i32)))
  (import "B" "throw-ae" (func $throwae (param i32)))
  (import "A" "throw" (func $athrow (param i32)))
  (import "A" "throw-host" (func $hthrow (param i32)))
  ;; 1: thrown by A, 2: by B with A's tag, 3: B's own, 4: the host's
  (func (export "which") (param i32) (result i32)
    (block $o (result i32)
      (block $h (result i32)
        (block $a (result i32)
          (try_table (catch $ae $a) (catch $ht $h) (catch $own $o)
            (if (i32.eq (local.get 0) (i32.const 1))
              (then (call $athrow (i32.const 10))))
            (if (i32.eq (local.get 0) (i32.const 2))
              (then (call $throwae (i32.const 20))))
            (if (i32.eq (local.get 0) (i32.const 3))
              (then (call $throwown (i32.const 30))))
            (if (i32.eq (local.get 0) (i32.const 4))
              (then (call $hthrow (i32.const 40)))))
          (return (i32.const -1)))
        (return (i32.add (i32.const 1000))))
      (return (i32.add (i32.const 2000))))
    (i32.add (i32.const 3000)))
)
(assert_return (invoke "which" (i32.const 0)) (i32.const -1))
(assert_return (invoke "which" (i32.const 1)) (i32.const 1010))
(assert_return (invoke "which" (i32.const 2)) (i32.const 1020))
(assert_return (invoke "which" (i32.const 3)) (i32.const 3030))
(assert_return (invoke "which" (i32.const 4)) (i32.const 2040))

;; A tag import must match the exporter's type exactly
(assert_unlinkable
  (module (import "A" "e1" (tag (param i64))))
  "incompatible import")
(assert_unlinkable
  (module (import "swashm" "tag" (tag (param i32 i32))))
  "incompatible import")
(assert_unlinkable
  (module (import "A" "throw" (tag (param i32))))
  "incompatible import")
