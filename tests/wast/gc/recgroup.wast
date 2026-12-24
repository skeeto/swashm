;; recgroup.wast: function types that refer to their own rec group
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; The store's registry keeps a reference into a type's own rec group as
;; a position, not an id (§4.3), and to a collector that asks what the
;; position names it is no GC reference: it once left such values alone,
;; so an exception's payload kept its old words when its objects moved,
;; and named whatever took their place. Compilers put function types in
;; a rec group with structs, so tags too. Here every such payload is
;; caught, outlives collections of both kinds and 1.25 MiB of garbage
;; (all 0x55555, so a stale word reads that), and is thrown again: a
;; struct and an array of the group beside values that are not traced,
;; one a function of the group; young when a minor collection comes;
;; held by a cycle through both heaps; the only way to another exception;
;; and with a group's types in a frame's parameters and results.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "gc" (func $gc))
  (import "swashm" "gcminor" (func $minor))
  (import "swashm" "collect" (func $collect))

  (rec
    (type $s (struct (field i32)))
    (type $a (array i32))
    (type $f (func (param (ref null $s)) (result (ref null $s))))
    (type $all (func (param i64 (ref null $s) v128 (ref null $f) (ref $a)
                            (ref null $s) i32)))
    (type $one (func (param (ref null $s))))
    (type $cell (struct (field $v i32) (field $e (mut exnref))))
    (type $loop (func (param (ref $cell)))))
  (type $junk (array i32))

  (tag $all (type $all))
  (tag $one (type $one))
  (tag $loop (type $loop))
  (global $kept (mut exnref) (ref.null exn))
  (elem declare func $id)

  ;; 1.25 MiB of garbage after a major or a minor collection
  (func $age (param $major i32)
    (local $i i32)
    (if (local.get $major) (then (call $gc)) (else (call $minor)))
    (loop $next
      (drop (array.new $junk (i32.const 0x55555) (i32.const 1000)))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $next (i32.lt_u (local.get $i) (i32.const 320)))))

  ;; Dead objects, so that the next ones move
  (func $dead
    (drop (array.new $junk (i32.const 0x55555) (i32.const 100))))

  (func $id (type $f) (local.get 0))

  (func (export "payload") (param $major i32) (result i64 i32 i32 i32 i32 i32)
    (local $e exnref)
    (local $n i64) (local $s (ref null $s)) (local $f (ref null $f))
    (local $a (ref null $a)) (local $s2 (ref null $s)) (local $k i32)
    (local $v v128)
    (call $dead)
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $all (i64.const 1) (struct.new $s (i32.const 42))
                    (v128.const i32x4 2 3 4 5) (ref.func $id)
                    (array.new $a (i32.const 6) (i32.const 7))
                    (struct.new $s (i32.const 43)) (i32.const 8)))
      (unreachable))
    (local.set $e)
    (call $age (local.get $major))
    (call $age (local.get $major))
    (block $c (result i64 (ref null $s) v128 (ref null $f) (ref $a)
                      (ref null $s) i32)
      (try_table (catch $all $c) (throw_ref (local.get $e)))
      (unreachable))
    (local.set $k) (local.set $s2) (local.set $a) (local.set $f)
    (local.set $v) (local.set $s) (local.set $n)
    (i64.add (local.get $n) (i64x2.extract_lane 1 (local.get $v)))
    (struct.get $s 0 (local.get $s))
    (struct.get $s 0 (call_ref $f (local.get $s2) (local.get $f)))
    (array.get $a (local.get $a) (i32.const 6))
    (array.len (local.get $a))
    (local.get $k))

  ;; An old exception never holds a young object, but one thrown now
  ;; does, and only the throw says so to the next minor collection
  (func (export "young") (result i32)
    (local $i i32) (local $sum i32) (local $e exnref)
    (loop $next
      (call $dead)
      (block $h (result exnref)
        (try_table (catch_all_ref $h)
          (throw $one (struct.new $s (local.get $i))))
        (unreachable))
      (local.set $e)
      (call $age (i32.const 0))
      (local.set $sum
        (i32.add (local.get $sum)
          (struct.get $s 0
            (block $c (result (ref null $s))
              (try_table (catch $one $c) (throw_ref (local.get $e)))
              (unreachable)))))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $next (i32.lt_u (local.get $i) (i32.const 10))))
    (local.get $sum))

  ;; An exception that holds a cell that holds the exception, reached
  ;; through the exception alone, while either heap is collected
  (func (export "cycle") (param $v i32)
    (local $c (ref null $cell))
    (call $dead)
    (local.set $c (struct.new $cell (local.get $v) (ref.null exn)))
    (block $h (result exnref)
      (try_table (catch_all_ref $h)
        (throw $loop (ref.as_non_null (local.get $c))))
      (unreachable))
    (global.set $kept)
    (struct.set $cell $e (local.get $c) (global.get $kept)))

  ;; An exception that holds a cell that holds another. Nothing else
  ;; leads there, so a collection of the exceptions has to go through the
  ;; one's payload to the other heap, and through that to the other
  (func $caught (param $c (ref $cell)) (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h) (throw $loop (local.get $c)))
      (unreachable)))
  (func (export "chain") (param $v i32)
    (call $dead)
    (global.set $kept
      (call $caught (struct.new $cell (i32.const 1)
        (call $caught (struct.new $cell (local.get $v) (ref.null exn)))))))
  (func (export "collect") (param $major i32)
    (call $age (local.get $major))
    (call $collect)
    (call $age (local.get $major)))
  (func $open (result (ref $cell))
    (block $c (result (ref $cell))
      (try_table (catch $loop $c) (throw_ref (global.get $kept)))
      (unreachable)))
  (func (export "around") (result i32)
    ;; Twice round the cycle: the cell, its exception, the cell; or down
    ;; the chain
    (global.set $kept (struct.get $cell $e (call $open)))
    (struct.get $cell $v (call $open)))

  ;; Frames whose parameters and results are the group's, with
  ;; collections below, between and above them
  (func $down (type $f)
    (if (i32.eqz (struct.get $s 0 (local.get 0)))
      (then (call $age (i32.const 1)) (return (local.get 0))))
    (call $dead)
    (struct.new $s
      (i32.add (struct.get $s 0 (local.get 0))
        (struct.get $s 0
          (call $down
            (struct.new $s (i32.sub (struct.get $s 0 (local.get 0))
                                    (i32.const 1))))))))
  (func (export "frames") (param $n i32) (result i32)
    (struct.get $s 0 (call $down (struct.new $s (local.get $n))))))

(assert_return (invoke "payload" (i32.const 1))
  (i64.const 0x500000005) (i32.const 42) (i32.const 43) (i32.const 6)
  (i32.const 7) (i32.const 8))
(assert_return (invoke "payload" (i32.const 0))
  (i64.const 0x500000005) (i32.const 42) (i32.const 43) (i32.const 6)
  (i32.const 7) (i32.const 8))
(assert_return (invoke "young") (i32.const 45))
(assert_return (invoke "cycle" (i32.const 77)))
(assert_return (invoke "collect" (i32.const 1)))
(assert_return (invoke "around") (i32.const 77))
(assert_return (invoke "collect" (i32.const 0)))
(assert_return (invoke "around") (i32.const 77))
(assert_return (invoke "chain" (i32.const 78)))
(assert_return (invoke "collect" (i32.const 1)))
(assert_return (invoke "around") (i32.const 78))
(assert_return (invoke "chain" (i32.const 79)))
(assert_return (invoke "collect" (i32.const 0)))
(assert_return (invoke "around") (i32.const 79))
(assert_return (invoke "frames" (i32.const 100)) (i32.const 5050))
