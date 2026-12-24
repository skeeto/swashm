;; youngsteps.wast: collections at every allocation, in the least nursery
;;
;; runner: --level 3.0 --gcyoung 4
;;
;; A small young generation makes minor collections as frequent as can be,
;; and with 4 bytes, the least, each allocation here has one: a struct
;; without a field, for two units and what the collection pays. So what
;; that does for nothing shows at once, however little it is. But each
;; collection pays for all of its own work, an eighth of a unit for at
;; most 4 steps, so none of these passes the 32 that a unit may buy
;; (design 9.5), nor do collections at any other size.
;;   - locals: 1,000 references in a frame, none beside another, which is
;;     what a unit buys the most of, 30 steps;
;;   - frames: under 1,000 more frames;
;;   - throws: after each throw of a young object, through all exceptions,
;;     dead ones and then 3,000 more alive;
;;   - table: with a table of 10,000 that took a young object;
;;   - store: with a store of one into an old array;
;;   - list: each object made is kept;
;;   - bytes: arrays larger than the nursery, each kept until the next is
;;     made, so that nearly every one needs a major collection, through
;;     10,000 words of an old array.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $s (struct))
  (type $n (struct (field (ref null $n))))
  (type $a (array (mut anyref)))
  (type $bytes (array (mut i8)))
  (global $old (mut (ref null $a)) (ref.null $a))
  (tag $e)
  (tag $young (param anyref))
  (table $kept 3000 exnref)
  (table $refs 10000 anyref)

  (func (export "locals") (param $n i32) (local
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref i32 anyref
    i32 anyref i32 anyref i32 anyref i32 anyref)
    (loop $l
      (local.set 2 (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func $news (param $n i32)
    (loop $l
      (drop (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func $deep (export "frames") (param $d i32) (param $n i32)
    (if (local.get $d)
      (then (call $deep (i32.sub (local.get $d) (i32.const 1))
                        (local.get $n)))
      (else (call $news (local.get $n)))))

  (func $throw (param $s anyref) (result exnref)
    (block $h (result exnref)
      (try_table (catch_all_ref $h) (throw $young (local.get $s)))
      (unreachable)))
  (func (export "throws") (param $n i32)
    (loop $l
      (drop (call $throw (struct.new $s)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "keep") (param $n i32)
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (table.set $kept (local.get $n)
        (block $h (result exnref)
          (try_table (catch_all_ref $h) (throw $e))
          (unreachable)))
      (br_if $l (local.get $n))))

  (func (export "table") (param $n i32)
    (loop $l
      (table.set $refs (i32.const 7) (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "store") (param $n i32)
    (global.set $old (array.new_default $a (i32.const 10000)))
    (loop $l
      (array.set $a (global.get $old) (i32.const 7) (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "list") (param $n i32) (local $k (ref null $n))
    (loop $l
      (local.set $k (struct.new $n (local.get $k)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func (export "bytes") (param $n i32) (local $b (ref null $bytes))
    (loop $l
      (local.set $b (array.new_default $bytes (i32.const 50000)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
)

(assert_return (invoke "locals" (i32.const 1000)))
(assert_return (invoke "frames" (i32.const 1000) (i32.const 1000)))
(assert_return (invoke "throws" (i32.const 3000)))
(assert_return (invoke "keep" (i32.const 3000)))
(assert_return (invoke "throws" (i32.const 1000)))
(assert_return (invoke "table" (i32.const 200)))
(assert_return (invoke "store" (i32.const 1000)))
(assert_return (invoke "list" (i32.const 2000)))
(assert_return (invoke "bytes" (i32.const 100)))
