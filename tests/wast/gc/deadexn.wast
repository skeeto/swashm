;; deadexn.wast: exceptions nothing can reach keep no GC object alive
;;
;; runner: --level 3.0 --steps 3 --gcmax 1048576
;;
;; The payload of an exception is a root of every GC collection until an
;; exception collection frees it. Throws alone start one only after 64
;; KiB of exceptions, 2,048 with one reference each, so a major
;; collection starts with one of its own. Under a 1 MiB cap:
;;   - errors: 8 MB of messages, 4,000 bytes each, thrown, caught with
;;     their exnref and dropped at once;
;;   - kept: 150 such exceptions held by a table while a major collection
;;     runs, then dropped, with nothing thrown since, and as many bytes
;;     kept in a GC array instead: either fits the cap, both don't;
;;   - alive: messages still held come through all of that intact.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $bytes (array (mut i8)))
  (type $ring (array (mut (ref null $bytes))))
  (tag $msg (param (ref $bytes)))
  (table $kept 150 exnref)
  (table $held 4 exnref)

  (func $message (param $c i32) (result (ref $bytes))
    (array.new $bytes (local.get $c) (i32.const 4000)))
  (func $throw (param $c i32) (result exnref)
    (block $h (result (ref $bytes) exnref)
      (try_table (catch_ref $msg $h)
        (throw $msg (call $message (local.get $c))))
      (unreachable))
    (return))
  (func (export "errors") (param $n i32) (result i32)
    (local $i i32)
    (loop $next
      (drop (call $throw (local.get $i)))
      (br_if $next
        (i32.lt_u (local.tee $i (i32.add (local.get $i) (i32.const 1)))
                  (local.get $n))))
    (local.get $i))

  ;; n messages, the last in $ring kept: with 16, a minor collection
  ;; finds those alive, and major ones follow
  (func $churn (param $n i32) (param $ring (ref $ring))
    (loop $next
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (array.set $ring (local.get $ring)
        (i32.rem_u (local.get $n) (array.len (local.get $ring)))
        (call $message (local.get $n)))
      (br_if $next (local.get $n))))
  (func (export "kept") (param $rounds i32) (result i32)
    (local $i i32) (local $ring (ref $ring))
    (loop $round
      (local.set $i (i32.const 0))
      (loop $next
        (table.set $kept (local.get $i) (call $throw (local.get $i)))
        (br_if $next
          (i32.lt_u (local.tee $i (i32.add (local.get $i) (i32.const 1)))
                    (i32.const 150))))
      (call $churn (i32.const 1000)
                   (array.new_default $ring (i32.const 16)))
      (table.fill $kept (i32.const 0) (ref.null exn) (i32.const 150))
      (local.set $ring (array.new_default $ring (i32.const 150)))
      (call $churn (i32.const 150) (local.get $ring))
      (call $churn (i32.const 1000)
                   (array.new_default $ring (i32.const 16)))
      (local.set $ring (array.new_default $ring (i32.const 0)))
      (br_if $round
        (local.tee $rounds (i32.sub (local.get $rounds) (i32.const 1)))))
    (local.get $i))

  ;; Four messages held by a table, and each one's first and last byte
  (func (export "hold") (param $i i32)
    (table.set $held (local.get $i)
               (call $throw (i32.add (i32.const 40) (local.get $i)))))
  (func (export "alive") (param $i i32) (result i32 i32)
    (local $b (ref null $bytes))
    (local.set $b
      (block $h (result (ref $bytes))
        (try_table (catch $msg $h)
          (throw_ref (table.get $held (local.get $i))))
        (unreachable)))
    (array.get_u $bytes (local.get $b) (i32.const 0))
    (array.get_u $bytes (local.get $b) (i32.const 3999)))
)

(invoke "hold" (i32.const 0))
(invoke "hold" (i32.const 1))
(assert_return (invoke "errors" (i32.const 2000)) (i32.const 2000))
(invoke "hold" (i32.const 2))
(assert_return (invoke "kept" (i32.const 3)) (i32.const 150))
(invoke "hold" (i32.const 3))
(assert_return (invoke "errors" (i32.const 1000)) (i32.const 1000))
(assert_return (invoke "alive" (i32.const 0)) (i32.const 40) (i32.const 40))
(assert_return (invoke "alive" (i32.const 1)) (i32.const 41) (i32.const 41))
(assert_return (invoke "alive" (i32.const 2)) (i32.const 42) (i32.const 42))
(assert_return (invoke "alive" (i32.const 3)) (i32.const 43) (i32.const 43))
