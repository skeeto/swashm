;; gcmax.wast: a GC heap capped by swashm_Config.gcmax
;;
;; runner: --level 3.0 --gcmax 1048576
;; runner skips: stress
;;
;; Under a 1 MiB cap, garbage many times the cap's size passes through
;; the heap, since collections free it; a live set that outgrows the
;; cap, and a single array larger than the cap, are SWASHM_OOM ("out of
;; region" here, which the spec never uses), each ending its call only:
;; the store stays usable, its live objects intact, and once the live
;; set shrinks, allocation succeeds again. An array length whose bytes
;; overflow any cage is OOM too, never a wrapped size. Stress mode is
;; left out: its 1.3 million allocations, each collecting a live set of
;; up to 256 KiB, would take hours (the M11 gate ran a scaled copy).
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $node (struct (field $v i32) (field $next (ref null $node))))
  (type $bytes (array (mut i8)))
  (type $longs (array (mut i64)))
  (global $live (mut (ref null $node)) (ref.null $node))
  (global $keep (ref $node) (struct.new $node (i32.const 5) (ref.null $node)))

  ;; n nodes of garbage, 16 bytes each
  (func (export "churn") (param $n i32) (result i32)
    (local $l (ref null $node)) (local $i i32)
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (local.set $l (struct.new $node (local.get $i) (ref.null $node)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next)))
    (local.get $n))
  ;; n nodes added to the live list
  (func (export "grow") (param $n i32)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (global.set $live (struct.new $node (local.get $n) (global.get $live)))
        (local.set $n (i32.sub (local.get $n) (i32.const 1)))
        (br $next))))
  (func (export "length") (result i32)
    (local $l (ref null $node)) (local $n i32)
    (local.set $l (global.get $live))
    (block $done
      (loop $next
        (br_if $done (ref.is_null (local.get $l)))
        (local.set $n (i32.add (local.get $n) (i32.const 1)))
        (local.set $l (struct.get $node $next (local.get $l)))
        (br $next)))
    (local.get $n))
  (func (export "release")
    (global.set $live (ref.null $node)))
  (func (export "keep") (result i32)
    (struct.get $node $v (global.get $keep)))
  (func (export "bytes") (param $n i32) (result i32)
    (array.len (array.new_default $bytes (local.get $n))))
  (func (export "longs") (param $n i32) (result i32)
    (array.len (array.new $longs (i64.const -1) (local.get $n))))
)

;; 640,000 nodes, 10 MiB of garbage
(assert_return (invoke "churn" (i32.const 640000)) (i32.const 640000))
(assert_return (invoke "bytes" (i32.const 262144)) (i32.const 262144))
(assert_return (invoke "bytes" (i32.const 262144)) (i32.const 262144))
(assert_trap (invoke "bytes" (i32.const 2097152)) "out of region")
(assert_trap (invoke "longs" (i32.const -1)) "out of region")
(assert_trap (invoke "longs" (i32.const 0x20000000)) "out of region")
(assert_return (invoke "keep") (i32.const 5))
;; 16,384 nodes, 256 KiB, are live, then 128 Ki nodes (2 MiB) can't be
(assert_return (invoke "grow" (i32.const 16384)))
(assert_return (invoke "length") (i32.const 16384))
(assert_trap (invoke "grow" (i32.const 131072)) "out of region")
;; what the failed call added before it failed stays live, filling
;; the heap: reads still work, and releasing it frees the room
(assert_return (invoke "keep") (i32.const 5))
(assert_return (invoke "release"))
(assert_return (invoke "length") (i32.const 0))
(assert_return (invoke "grow" (i32.const 16384)))
(assert_return (invoke "length") (i32.const 16384))
(assert_return (invoke "churn" (i32.const 640000)) (i32.const 640000))
(assert_return (invoke "release"))
(assert_return (invoke "bytes" (i32.const 262144)) (i32.const 262144))
(assert_return (invoke "keep") (i32.const 5))
