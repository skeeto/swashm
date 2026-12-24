;; rootsteps.wast: collections with as much to visit as code can arrange
;;
;; runner: --level 3.0 --steps 20
;;
;; As in steps.wast, but what a collection looks at is most of what these
;; have to pay for, an eighth of a unit for each, and it goes through its
;; roots twice. So a unit may buy up to 20 steps here. fullroots.wast and
;; fullheap.wast have major collections, one for each allocation, and
;; eh/rootsteps.wast has the exception heap's own.
;;   - store: after a store into an old object, which in GC stress mode 3
;;     overflows the store buffer, so that the next collection goes
;;     through every old object, here 1,000 without a field;
;;   - visit: minor collections that each follow a throw of a young
;;     object, and so go through all exceptions, alive and dead: a few,
;;     60,000 with no values, then 2,000 of them with 100 each and no
;;     reference. All that was free up to 0.5.0;
;;   - table: with a large table that took a young object;
;;   - old: after more stores into old objects than the buffer holds, so
;;     that they go through every old object;
;;   - copy: references copied into an old array, looked at twice more
;;     for young ones;
;;   - buffer: with 6,200 entries in the store buffer, for the 775 units
;;     of the fill that makes them.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $a (array (mut anyref)))
  (type $s (struct))
  (global $old (mut (ref null $a)) (ref.null $a))

  ;; Fills of an old array with a young object, more of them than the
  ;; store buffer holds, each make a minor collection first: 2,048 units
  (func (export "setup")
    (global.set $old (array.new_default $a (i32.const 8193)))
    (drop (array.new_default $a (i32.const 100000))))
  (func $fill
    (array.fill $a (global.get $old) (i32.const 0) (struct.new $s)
                   (i32.const 8193)))

  (tag $e)
  (tag $young (param anyref))
  (tag $values (param
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
    i32 i32 i32 i32 i32))
  (table $kept 60000 exnref)
  (table $refs 100000 anyref)

  (func $throwvalues
    (throw $values
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)
      (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1) (i32.const 1)))
  (func (export "keepvalues") (param $n i32)
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (table.set $kept (local.get $n)
        (block $h (result exnref)
          (try_table (catch_all_ref $h) (call $throwvalues))
          (unreachable)))
      (br_if $l (local.get $n))))
  (func (export "keep") (param $n i32)
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (table.set $kept (local.get $n)
        (block $h (result exnref)
          (try_table (catch_all_ref $h) (throw $e))
          (unreachable)))
      (br_if $l (local.get $n))))
  (func (export "visit") (param $n i32)
    (loop $l
      (block $h (result exnref)
        (try_table (catch_all_ref $h) (throw $young (struct.new $s)))
        (unreachable))
      (drop)
      (call $fill)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  ;; 1,000 objects, and one to store young ones into
  (type $cell (struct (field (mut anyref))))
  (global $cell (mut (ref null $cell)) (ref.null $cell))
  (table $small 1000 anyref)
  (func (export "small") (local $i i32)
    (local.set $i (i32.const 1000))
    (loop $l
      (local.set $i (i32.sub (local.get $i) (i32.const 1)))
      (table.set $small (local.get $i) (struct.new $s))
      (br_if $l (local.get $i)))
    (global.set $cell (struct.new_default $cell)))
  (func (export "store") (param $n i32)
    (loop $l
      (struct.set $cell 0 (global.get $cell) (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func (export "table") (param $n i32)
    (loop $l
      (table.set $refs (i32.const 7) (struct.new $s))
      (call $fill)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  ;; 9,000 stores between two allocations
  (func (export "old") (param $n i32)
    (local $a (ref null $a)) (local $i i32) (local $y (ref null $s))
    (local.set $a (array.new_default $a (i32.const 200000)))
    (loop $l
      (local.set $y (struct.new $s))
      (local.set $i (i32.const 9000))
      (loop $m
        (local.set $i (i32.sub (local.get $i) (i32.const 1)))
        (array.set $a (local.get $a) (local.get $i) (local.get $y))
        (br_if $m (local.get $i)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func (export "copy") (param $n i32)
    (local $old (ref null $a)) (local $new (ref null $a))
    (local.set $old (array.new_default $a (i32.const 20000)))
    (drop (array.new_default $a (i32.const 100000)))
    (loop $l
      (local.set $new (array.new_default $a (i32.const 20000)))
      (array.set $a (local.get $new) (i32.const 9) (struct.new $s))
      (array.copy $a $a (local.get $old) (i32.const 0)
                        (local.get $new) (i32.const 0) (i32.const 20000))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func (export "buffer") (param $n i32)
    (loop $l
      (array.fill $a (global.get $old) (i32.const 0) (struct.new $s)
                     (i32.const 6200))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
)

(assert_return (invoke "small"))
(assert_return (invoke "store" (i32.const 100)))
(assert_return (invoke "setup"))
(assert_return (invoke "visit" (i32.const 50)))
(assert_return (invoke "keep" (i32.const 60000)))
(assert_return (invoke "visit" (i32.const 50)))
(assert_return (invoke "keepvalues" (i32.const 2000)))
(assert_return (invoke "visit" (i32.const 50)))
(assert_return (invoke "table" (i32.const 50)))
(assert_return (invoke "old" (i32.const 10)))
(assert_return (invoke "copy" (i32.const 50)))
(assert_return (invoke "buffer" (i32.const 50)))
