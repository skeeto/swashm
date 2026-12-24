;; emptyroots.wast: collections with much to go through and no root in it
;;
;; runner: --level 3.0 --gcmax 66560 --gcyoung 4 --steps 16
;;
;; A major collection goes through each table and element segment of the
;; store, to mark and again to rewrite, but up to 0.5.0 it paid for the
;; words in them alone: with a 3 MB module of 1,000,000 empty segments, a
;; loop that dropped arrays got 195 steps for a unit of fuel. Now each
;; costs an eighth of a unit, so 16 steps a unit is what a store with
;; nothing else comes near. The cage has room for 1 KiB of objects here,
;; so that the collections cost next to nothing themselves:
;;   - alone, first;
;;   - with 1,000 segments of no items;
;;   - and 1,000 whose items their instantiation has dropped;
;;   - and 1,000 tables of no elements.
;;
;; This is free and unencumbered software released into the public domain.

;; Nine arrays fill the cage and eight are kept, so each needs a major
;; collection once there have been nine
(module $main
  (type $b (array (mut i8)))
  (table $ring 8 (ref null $b))
  (func (export "collect") (param $n i32)
    (loop $l
      (table.set $ring (i32.and (local.get $n) (i32.const 7))
                       (array.new_default $b (i32.const 104)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))))

(assert_return (invoke $main "collect" (i32.const 200)))

(module definition $empty
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref)
  (elem anyref) (elem anyref) (elem anyref) (elem anyref) (elem anyref))
(module instance $empty) (module instance $empty) (module instance $empty)
(module instance $empty) (module instance $empty) (module instance $empty)
(module instance $empty) (module instance $empty) (module instance $empty)
(module instance $empty) (module instance $empty) (module instance $empty)
(module instance $empty) (module instance $empty) (module instance $empty)
(module instance $empty) (module instance $empty) (module instance $empty)
(module instance $empty) (module instance $empty)
(assert_return (invoke $main "collect" (i32.const 200)))

(module definition $dropped
  (table 1 i31ref)
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1)))
  (elem (i32.const 0) i31ref (ref.i31 (i32.const 1))))
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(module instance $dropped) (module instance $dropped)
(assert_return (invoke $main "collect" (i32.const 200)))

(module definition $tables
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref) (table 0 anyref) (table 0 anyref)
  (table 0 anyref) (table 0 anyref))
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(module instance $tables) (module instance $tables)
(assert_return (invoke $main "collect" (i32.const 200)))
