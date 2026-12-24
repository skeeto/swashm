;; spill.wast: a mark whose stack overflows again and again
;;
;; runner: --level 3.0 --gcmax 71000000 --steps 4
;; runner skips: stress
;;
;; A mark goes through the objects from the oldest to the newest. When it
;; finds a reference to one that it has passed, that goes on a stack of
;; 4,096. Up to 0.5.0 it started again for those that didn't fit, and so
;; went through the bitmap of all the heap that came after: once for each
;; array of a chain in which each fills the stack before it names the next,
;; so that the work grew with the square of the heap's size.
;;   - older: a chain of 64 such arrays, every reference to an older object,
;;     the last of each to one older than 64 MiB of bytes too, so that there
;;     was a lot to go through again: 2,655,243 units;
;;   - newer: the same objects in the opposite order, for which nothing is
;;     pushed: 449,887 units;
;;   - more: what older takes more than newer. The sizes keep each object at
;;     the same place in its 256 bytes, a word of the bitmap, so that both
;;     have as much to go through, to the unit.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "fuel" (func $fuel (result i64)))
  (type $leaf (struct (field (ref null $leaf))))
  (type $arr (array (mut eqref)))
  (type $bytes (array (mut i8)))
  (global $chain (mut (ref null $arr)) (ref.null $arr))
  (global $big (mut (ref null $bytes)) (ref.null $bytes))
  (global $old (mut (ref null $bytes)) (ref.null $bytes))

  ;; 16,640 bytes: 4,096 leaves, the next array, a leaf from the other end
  ;; of the heap, and 60 nulls
  (func $array (result (ref $arr))
    (array.new_default $arr (i32.const 4158)))
  (func $leaves (param $a (ref $arr)) (local $i i32)
    (loop $l
      (array.set $arr (local.get $a) (local.get $i)
                 (struct.new_default $leaf))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $l (i32.lt_u (local.get $i) (i32.const 4096)))))
  (func $bytes
    (global.set $big (array.new_default $bytes (i32.const 67108856))))

  (func $older (param $n i32)
    (local $ends (ref $arr)) (local $made (ref $arr)) (local $a (ref $arr))
    (local.set $ends (call $array))
    (call $leaves (local.get $ends))
    (call $bytes)
    (local.set $made (call $array))
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (call $leaves (local.get $made))
      (local.set $a (call $array))
      (array.copy $arr $arr (local.get $a) (i32.const 0)
                  (local.get $made) (i32.const 0) (i32.const 4096))
      (array.set $arr (local.get $a) (i32.const 4096) (global.get $chain))
      (array.set $arr (local.get $a) (i32.const 4097)
                 (array.get $arr (local.get $ends) (local.get $n)))
      (global.set $chain (local.get $a))
      (br_if $l (local.get $n))))

  (func $newer (param $n i32)
    (local $a (ref $arr)) (local $next (ref null $arr))
    (global.set $chain (local.tee $a (call $array)))
    (call $leaves (local.get $a))
    (block $made
      (loop $l
        (br_if $made (i32.eqz
          (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
        (local.set $next (call $array))
        (array.set $arr (local.get $a) (i32.const 4096) (local.get $next))
        (local.set $a (ref.as_non_null (local.get $next)))
        (call $leaves (local.get $a))
        (br $l)))
    (call $bytes)
    (local.set $next (global.get $chain))
    (loop $l
      (array.set $arr (local.get $next) (i32.const 4097)
                 (struct.new_default $leaf))
      (local.set $next (ref.cast (ref null $arr)
        (array.get $arr (local.get $next) (i32.const 4096))))
      (br_if $l (i32.eqz (ref.is_null (local.get $next))))))

  ;; What an allocation takes that needs a major collection: the heap has
  ;; room for 600,000 bytes besides the 64 arrays, not for 700,000, of which
  ;; 300,000 are garbage, but old by the time
  (func $collect (result i64) (local $before i64)
    (global.set $old (array.new_default $bytes (i32.const 300000)))
    (drop (array.new_default $bytes (i32.const 300000)))
    (global.set $old (ref.null $bytes))
    (local.set $before (call $fuel))
    (drop (array.new_default $bytes (i32.const 400000)))
    (i64.sub (local.get $before) (call $fuel)))
  (func $cost (param $older i32) (param $n i32) (result i64)
    (if (i32.eqz (local.get $n))            ;; fuzz_oom passes zeros, and
      (then (return (i64.const 0))))        ;;   has no room for the bytes
    (global.set $chain (ref.null $arr))
    (global.set $big (ref.null $bytes))
    (if (local.get $older)
      (then (call $older (local.get $n)))
      (else (call $newer (local.get $n))))
    (drop (call $collect))                  ;; with what making them left
    (call $collect))
  (func (export "more") (param $n i32) (result i64)
    (i64.sub (call $cost (i32.const 1) (local.get $n))
             (call $cost (i32.const 0) (local.get $n))))
  (func (export "older-under") (param $n i32) (param $most i64) (result i32)
    (i64.lt_u (call $cost (i32.const 1) (local.get $n)) (local.get $most)))
)

(assert_return (invoke "more" (i32.const 64)) (i64.const 0))
(assert_return (invoke "older-under" (i32.const 64) (i64.const 500000))
               (i32.const 1))
