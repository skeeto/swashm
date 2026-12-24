;; fullheap.wast: collections at every allocation, of a heap that is full
;;
;; runner: --level 3.0 --steps 10 --gcmax 131072
;;
;; As in fullroots.wast, but with few roots and 64 KiB for objects, all of
;; it taken: what the collections do there is nearly all that these pay
;; for, and a unit may buy 10 steps of it.
;;   - news after fill 0: with one large array, which has no reference.
;;     The bitmaps have a word for every 256 bytes, and each pass goes
;;     through them;
;;   - news after fill 8000: with as many references too, in an array,
;;     each looked at to mark and again to rewrite;
;;   - moves: each collection frees an object older than the large array,
;;     and so has to move that.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $s (struct))
  (type $bytes (array (mut i8)))
  (type $refs (array (mut anyref)))
  (global $last (mut (ref null $s)) (ref.null $s))
  (global $fill (mut (ref null $bytes)) (ref.null $bytes))
  (global $refs (mut (ref null $refs)) (ref.null $refs))

  ;; n new objects, each alive until the next is made: there is room for
  ;; two, so each makes a minor collection, and a major one
  (func $news (export "news") (param $n i32)
    (loop $l
      (global.set $last (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  ;; an array of n references instead of what there was, and then one that
  ;; takes all but free bytes of the rest
  (func $refs (param $n i32)
    (global.set $refs (ref.null $refs))
    (global.set $fill (ref.null $bytes))
    (global.set $refs (array.new_default $refs (local.get $n))))
  (func $fill (param $n i32) (param $free i32)
    (global.set $fill (array.new_default $bytes
      (i32.sub (i32.sub (i32.const 65520) (local.get $free))
               (i32.shl (local.get $n) (i32.const 2))))))
  (func (export "fill") (param $n i32)
    (call $refs (local.get $n))
    (call $fill (local.get $n) (i32.const 8)))

  ;; n objects in place of the references, first before the large array is
  ;; made, then after it, when each one frees an older one
  (func $each (param $n i32)
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (array.set $refs (global.get $refs) (local.get $n) (struct.new $s))
      (br_if $l (local.get $n))))
  (func (export "moves") (param $n i32)
    (call $refs (local.get $n))
    (call $each (local.get $n))
    (call $fill (local.get $n)
                (i32.add (i32.const 8) (i32.shl (local.get $n) (i32.const 2))))
    (call $each (local.get $n)))
)

(assert_return (invoke "fill" (i32.const 0)))
(assert_return (invoke "news" (i32.const 100)))
(assert_return (invoke "fill" (i32.const 8000)))
(assert_return (invoke "news" (i32.const 100)))
(assert_return (invoke "moves" (i32.const 100)))
