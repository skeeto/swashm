;; nested.wast: clauses that land at the end of the enclosing try_table
;;
;; runner: --level 3.0 --fuel 100000
;;
;; A clause's label may be the enclosing try_table's own, so its landing
;; is the first cell after that try_table's range, still inside the ones
;; around it. A search that takes such a cell for a covered one, or that
;; goes on from the clause's target, picks a clause too far in or out,
;; and only a second throw, from the landing on, shows it. Here three
;; try_tables nest, a around b around c, and the clause of c lands at the
;; end of b, b's at the end of a, and a's after them all. Positions 1 to
;; 8 are before, between and after them:
;;
;;     1 a( 2 b( 3 c( 4 ) 5 ) 6 ) 7 | 8
;;
;; "4" lands before 6, "3" and "5" before 7, "2" and "6" before 8 and
;; the rest in the caller. A mask picks the positions that throw, so that
;; one run throws from several, each time from where the last landed. Each
;; result is the digits of the positions passed, negated if the exception
;; left the function. The throws are THROW in the function itself, THROW
;; in a callee, whose call is the last thing in c, a host function's, and
;; throw_ref. The functions after that put throws and calls right at the
;; ends of ranges, where a search that is off by one goes round and round,
;; and so out of fuel.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "tag" (tag $ht (param i32)))
  (import "swashm" "throw" (func $hthrow (param i32)))
  (tag $e0)
  (tag $e1 (param i32))
  (tag $e2 (param i32))
  (tag $e3)
  (global $mask (mut i32) (i32.const 0))
  (global $path (mut i32) (i32.const 0))
  (global $vals (mut i32) (i32.const 0))
  (global $exn (mut exnref) (ref.null exn))

  ;; Pass position p: does it throw?
  (func $at (param $p i32) (result i32)
    (global.set $path
      (i32.add (i32.mul (global.get $path) (i32.const 10)) (local.get $p)))
    (i32.and (i32.shr_u (global.get $mask) (local.get $p)) (i32.const 1)))
  ;; Position p, throwing from this frame
  (func $pos (param $p i32)
    (if (call $at (local.get $p)) (then (throw $e1 (local.get $p)))))
  ;; Add a digit to the values seen
  (func $got (param $v i32)
    (global.set $vals
      (i32.add (i32.mul (global.get $vals) (i32.const 10)) (local.get $v))))
  (func $start (param $mask i32)
    (global.set $mask (local.get $mask))
    (global.set $path (i32.const 0))
    (global.set $vals (i32.const 1)))
  (func $neg (result i32)
    (i32.sub (i32.const 0) (global.get $path)))

  ;; The throws in the function itself
  (func $inline
    (if (call $at (i32.const 1)) (then (throw $e0)))
    (block $out
      (try_table $a (catch_all $out)
        (if (call $at (i32.const 2)) (then (throw $e0)))
        (try_table $b (catch_all $a)
          (if (call $at (i32.const 3)) (then (throw $e0)))
          (try_table $c (catch_all $b)
            (if (call $at (i32.const 4)) (then (throw $e0))))
          (if (call $at (i32.const 5)) (then (throw $e0))))
        (if (call $at (i32.const 6)) (then (throw $e0))))
      (if (call $at (i32.const 7)) (then (throw $e0))))
    (if (call $at (i32.const 8)) (then (throw $e0))))
  (func (export "inline") (param $mask i32) (result i32)
    (call $start (local.get $mask))
    (block $h
      (try_table (catch_all $h) (call $inline))
      (return (global.get $path)))
    (call $neg))

  ;; The throws in a callee
  (func $called
    (call $pos (i32.const 1))
    (block $out
      (try_table $a (catch_all $out)
        (call $pos (i32.const 2))
        (try_table $b (catch_all $a)
          (call $pos (i32.const 3))
          (try_table $c (catch_all $b)
            (call $pos (i32.const 4)))
          (call $pos (i32.const 5)))
        (call $pos (i32.const 6)))
      (call $pos (i32.const 7)))
    (call $pos (i32.const 8)))
  (func (export "called") (param $mask i32) (result i32)
    (call $start (local.get $mask))
    (block $h
      (try_table (catch_all $h) (call $called))
      (return (global.get $path)))
    (call $neg))

  ;; The throws a host function's, by the host's tag
  (func $host
    (if (call $at (i32.const 1)) (then (call $hthrow (i32.const 1))))
    (block $out (result i32)
      (try_table $a (result i32) (catch $ht $out)
        (if (call $at (i32.const 2)) (then (call $hthrow (i32.const 2))))
        (try_table $b (result i32) (catch $ht $a)
          (if (call $at (i32.const 3)) (then (call $hthrow (i32.const 3))))
          (try_table $c (result i32) (catch $ht $b)
            (if (call $at (i32.const 4)) (then (call $hthrow (i32.const 4))))
            (i32.const 0))
          (call $got)
          (if (call $at (i32.const 5)) (then (call $hthrow (i32.const 5))))
          (i32.const 0))
        (call $got)
        (if (call $at (i32.const 6)) (then (call $hthrow (i32.const 6))))
        (i32.const 0))
      (call $got)
      (if (call $at (i32.const 7)) (then (call $hthrow (i32.const 7))))
      (i32.const 0))
    (call $got)
    (if (call $at (i32.const 8)) (then (call $hthrow (i32.const 8)))))
  (func (export "host") (param $mask i32) (result i32 i32)
    (call $start (local.get $mask))
    (block $h
      (try_table (catch_all $h) (call $host))
      (return (global.get $path) (global.get $vals)))
    (call $neg)
    (global.get $vals))

  ;; Values: each try_table's result is 0 if its body fell through, else
  ;; the position that the inner one caught. $got adds them to the
  ;; second result, after a 1, in order of the ends passed: c, b, a, out
  (func $values
    (call $pos (i32.const 1))
    (block $out (result i32)
      (try_table $a (result i32) (catch $e1 $out)
        (call $pos (i32.const 2))
        (try_table $b (result i32) (catch $e1 $a)
          (call $pos (i32.const 3))
          (try_table $c (result i32) (catch $e1 $b)
            (call $pos (i32.const 4))
            (i32.const 0))
          (call $got)
          (call $pos (i32.const 5))
          (i32.const 0))
        (call $got)
        (call $pos (i32.const 6))
        (i32.const 0))
      (call $got)
      (call $pos (i32.const 7))
      (i32.const 0))
    (call $got)
    (call $pos (i32.const 8)))
  (func (export "values") (param $mask i32) (result i32 i32)
    (call $start (local.get $mask))
    (block $h
      (try_table (catch_all $h) (call $values))
      (return (global.get $path) (global.get $vals)))
    (call $neg)
    (global.get $vals))

  ;; throw_ref: a first exception, kept, thrown again wherever the mask
  ;; says, always the same one
  (func $again (param $p i32)
    (if (call $at (local.get $p)) (then (throw_ref (global.get $exn)))))
  (func $refs (result exnref)
    (block $out (result exnref)
      (try_table $a (result exnref) (catch_all_ref $out)
        (call $again (i32.const 2))
        (try_table $b (result exnref) (catch_all_ref $a)
          (call $again (i32.const 3))
          (try_table $c (result exnref) (catch_all_ref $b)
            (call $again (i32.const 4))
            (ref.null exn))
          (drop)
          (call $again (i32.const 5))
          (ref.null exn))
        (drop)
        (call $again (i32.const 6))
        (ref.null exn))
      (drop)
      (call $again (i32.const 7))
      (ref.null exn)))
  (func (export "refs") (param $mask i32) (result i32 i32)
    (local $x exnref)
    (call $start (local.get $mask))
    (block $m (result exnref)
      (try_table (catch_all_ref $m) (throw $e1 (i32.const 9)))
      (unreachable))
    (global.set $exn)
    (local.set $x (call $refs))
    (if (ref.is_null (local.get $x))
      (then (return (global.get $path) (i32.const 0))))
    (block $v (result i32)
      (try_table (catch $e1 $v) (throw_ref (local.get $x)))
      (unreachable))
    (local.set 0)
    (global.get $path)
    (local.get 0))

  ;; Tags: c's clause takes e2, b's e1 and a's anything, so a throw at 4
  ;; or 3 may pass one or two of them by
  (func $tagged (param $p i32) (param $tag i32)
    (if (call $at (local.get $p))
      (then
        (if (i32.eq (local.get $tag) (i32.const 1))
          (then (throw $e1 (local.get $p))))
        (if (i32.eq (local.get $tag) (i32.const 2))
          (then (throw $e2 (local.get $p))))
        (throw $e0))))
  (func (export "tags") (param $mask i32) (param $tag i32) (result i32)
    (call $start (local.get $mask))
    (block $out
      (try_table $a (result i32) (catch_all $out)
        (call $tagged (i32.const 2) (local.get $tag))
        (try_table $b (result i32) (catch $e1 $a)
          (call $tagged (i32.const 3) (local.get $tag))
          (try_table $c (result i32) (catch $e2 $b)
            (call $tagged (i32.const 4) (local.get $tag))
            (i32.const 0))
          (drop)
          (call $tagged (i32.const 5) (local.get $tag))
          (i32.const 0))
        (drop)
        (call $tagged (i32.const 6) (local.get $tag))
        (i32.const 0))
      (drop)
      (call $at (i32.const 7))
      (drop))
    (global.get $path))

  ;; Two siblings in a, positions 3 and 5 inside them: b lands between
  ;; them, c at the end of a
  (func $siblings
    (block $out
      (try_table $a (catch_all $out)
        (call $pos (i32.const 2))
        (block $m
          (try_table $b (catch_all $m) (call $pos (i32.const 3))))
        (call $pos (i32.const 4))
        (try_table $c (catch_all $a) (call $pos (i32.const 5)))
        (call $pos (i32.const 6)))
      (call $pos (i32.const 7)))
    (call $pos (i32.const 8)))
  (func (export "siblings") (param $mask i32) (result i32)
    (call $start (local.get $mask))
    (block $h
      (try_table (catch_all $h) (call $siblings))
      (return (global.get $path)))
    (call $neg))

  ;; Throws and calls at the very ends of a range: 1 is a's clause, 2
  ;; b's, 3 neither. After b, a throw in the first cell past it
  (func $throw0 (throw $e0))
  (func (export "end-throw") (result i32)
    (block $out
      (try_table $a (catch_all $out)
        (try_table $b (catch_all $a) (nop))
        (throw $e0))
      (return (i32.const 2)))
    (i32.const 1))
  ;; c lands on that cell
  (func (export "end-land") (result i32)
    (block $out
      (try_table $a (catch_all $out)
        (try_table $b (catch_all $a)
          (try_table $c (catch_all $b) (throw $e0))
          (return (i32.const 3)))
        (throw $e0))
      (return (i32.const 2)))
    (i32.const 1))
  ;; A call that ends b returns to that cell, but is in b
  (func (export "end-call") (result i32)
    (block $out
      (try_table $a (catch_all $out)
        (try_table $b (catch_all $a) (call $throw0))
        (return (i32.const 3)))
      (return (i32.const 2)))
    (i32.const 1))
  ;; A call before b returns to its first cell, but isn't in b
  (func (export "start-call") (result i32)
    (block $out
      (try_table $a (catch_all $out)
        (call $throw0)
        (try_table $b (catch_all $a) (nop)))
      (return (i32.const 2)))
    (i32.const 1))
  ;; All three end at one cell, that of the last throw, which is in none
  ;; of them. A call in c returns to it, but is in c
  (func $throwif (param $c i32) (if (local.get $c) (then (throw $e0))))
  (func $tight (param $p i32)
    (block $out
      (try_table $a (catch_all $out)
        (call $throwif (i32.eq (local.get $p) (i32.const 2)))
        (try_table $b (catch_all $a)
          (call $throwif (i32.eq (local.get $p) (i32.const 3)))
          (try_table $c (catch_all $b)
            (call $throwif (i32.eq (local.get $p) (i32.const 4)))))))
    (throw $e3))
  (func (export "tight") (param $p i32) (result i32)
    (block $h
      (block $early
        (try_table (catch $e3 $h) (catch_all $early)
          (call $tight (local.get $p)))
        (return (i32.const 3)))
      (return (i32.const 2)))
    (i32.const 1))
  ;; They start at one cell too: three equal ranges
  (func $equal
    (block $out
      (try_table $a (catch_all $out)
        (try_table $b (catch_all $a)
          (try_table $c (catch_all $b) (throw $e0)))))
    (throw $e3))
  (func (export "equal") (result i32)
    (block $h
      (block $early
        (try_table (catch $e3 $h) (catch_all $early) (call $equal))
        (return (i32.const 3)))
      (return (i32.const 2)))
    (i32.const 1))
  ;; An empty b covers nothing
  (func (export "empty") (result i32)
    (block $out
      (try_table $a (catch_all $out)
        (try_table $b (catch_all $a))
        (throw $e0))
      (return (i32.const 2)))
    (i32.const 1))
)

;; One throw from each position, or none
(assert_return (invoke "inline" (i32.const 0)) (i32.const 12345678))
(assert_return (invoke "inline" (i32.const 2)) (i32.const -1))
(assert_return (invoke "inline" (i32.const 4)) (i32.const 128))
(assert_return (invoke "inline" (i32.const 8)) (i32.const 12378))
(assert_return (invoke "inline" (i32.const 16)) (i32.const 1234678))
(assert_return (invoke "inline" (i32.const 32)) (i32.const 1234578))
(assert_return (invoke "inline" (i32.const 64)) (i32.const 1234568))
(assert_return (invoke "inline" (i32.const 128)) (i32.const -1234567))
(assert_return (invoke "inline" (i32.const 256)) (i32.const -12345678))
;; Several: from 4, landing before 6; from 3, before 7; and so on
(assert_return (invoke "inline" (i32.const 0x50)) (i32.const 123468))
(assert_return (invoke "inline" (i32.const 0x90)) (i32.const -123467))
(assert_return (invoke "inline" (i32.const 0x88)) (i32.const -1237))
(assert_return (invoke "inline" (i32.const 0x28)) (i32.const 12378))
(assert_return (invoke "inline" (i32.const 0xa0)) (i32.const -123457))
(assert_return (invoke "inline" (i32.const 0x104)) (i32.const -128))
(assert_return (invoke "inline" (i32.const 0x150)) (i32.const -123468))

(assert_return (invoke "called" (i32.const 0)) (i32.const 12345678))
(assert_return (invoke "called" (i32.const 2)) (i32.const -1))
(assert_return (invoke "called" (i32.const 4)) (i32.const 128))
(assert_return (invoke "called" (i32.const 8)) (i32.const 12378))
(assert_return (invoke "called" (i32.const 16)) (i32.const 1234678))
(assert_return (invoke "called" (i32.const 32)) (i32.const 1234578))
(assert_return (invoke "called" (i32.const 64)) (i32.const 1234568))
(assert_return (invoke "called" (i32.const 128)) (i32.const -1234567))
(assert_return (invoke "called" (i32.const 256)) (i32.const -12345678))
(assert_return (invoke "called" (i32.const 0x50)) (i32.const 123468))
(assert_return (invoke "called" (i32.const 0x90)) (i32.const -123467))
(assert_return (invoke "called" (i32.const 0x88)) (i32.const -1237))
(assert_return (invoke "called" (i32.const 0x28)) (i32.const 12378))
(assert_return (invoke "called" (i32.const 0xa0)) (i32.const -123457))
(assert_return (invoke "called" (i32.const 0x104)) (i32.const -128))
(assert_return (invoke "called" (i32.const 0x150)) (i32.const -123468))

(assert_return (invoke "host" (i32.const 0))
  (i32.const 12345678) (i32.const 10000))
(assert_return (invoke "host" (i32.const 2)) (i32.const -1) (i32.const 1))
(assert_return (invoke "host" (i32.const 4)) (i32.const 128) (i32.const 12))
(assert_return (invoke "host" (i32.const 8))
  (i32.const 12378) (i32.const 130))
(assert_return (invoke "host" (i32.const 16))
  (i32.const 1234678) (i32.const 1400))
(assert_return (invoke "host" (i32.const 32))
  (i32.const 1234578) (i32.const 1050))
(assert_return (invoke "host" (i32.const 64))
  (i32.const 1234568) (i32.const 1006))
(assert_return (invoke "host" (i32.const 128))
  (i32.const -1234567) (i32.const 1000))
(assert_return (invoke "host" (i32.const 256))
  (i32.const -12345678) (i32.const 10000))
(assert_return (invoke "host" (i32.const 0x50))
  (i32.const 123468) (i32.const 146))
(assert_return (invoke "host" (i32.const 0x88))
  (i32.const -1237) (i32.const 13))
(assert_return (invoke "host" (i32.const 0x150))
  (i32.const -123468) (i32.const 146))

(assert_return (invoke "values" (i32.const 0))
  (i32.const 12345678) (i32.const 10000))
(assert_return (invoke "values" (i32.const 2)) (i32.const -1) (i32.const 1))
(assert_return (invoke "values" (i32.const 4))
  (i32.const 128) (i32.const 12))
(assert_return (invoke "values" (i32.const 8))
  (i32.const 12378) (i32.const 130))
(assert_return (invoke "values" (i32.const 16))
  (i32.const 1234678) (i32.const 1400))
(assert_return (invoke "values" (i32.const 32))
  (i32.const 1234578) (i32.const 1050))
(assert_return (invoke "values" (i32.const 64))
  (i32.const 1234568) (i32.const 1006))
(assert_return (invoke "values" (i32.const 128))
  (i32.const -1234567) (i32.const 1000))
(assert_return (invoke "values" (i32.const 256))
  (i32.const -12345678) (i32.const 10000))
(assert_return (invoke "values" (i32.const 0x50))
  (i32.const 123468) (i32.const 146))
(assert_return (invoke "values" (i32.const 0x88))
  (i32.const -1237) (i32.const 13))
(assert_return (invoke "values" (i32.const 0x150))
  (i32.const -123468) (i32.const 146))

(assert_return (invoke "refs" (i32.const 0))
  (i32.const 234567) (i32.const 0))
(assert_return (invoke "refs" (i32.const 4)) (i32.const 2) (i32.const 9))
(assert_return (invoke "refs" (i32.const 8)) (i32.const 237) (i32.const 0))
(assert_return (invoke "refs" (i32.const 16))
  (i32.const 23467) (i32.const 0))
(assert_return (invoke "refs" (i32.const 32))
  (i32.const 23457) (i32.const 0))
(assert_return (invoke "refs" (i32.const 64))
  (i32.const 23456) (i32.const 9))
(assert_exception (invoke "refs" (i32.const 128)))
(assert_return (invoke "refs" (i32.const 0x50))
  (i32.const 2346) (i32.const 9))
(assert_exception (invoke "refs" (i32.const 0x90)))

(assert_return (invoke "tags" (i32.const 16) (i32.const 1)) (i32.const 2347))
(assert_return (invoke "tags" (i32.const 8) (i32.const 1)) (i32.const 237))
(assert_return (invoke "tags" (i32.const 32) (i32.const 1)) (i32.const 23457))
(assert_return (invoke "tags" (i32.const 64) (i32.const 1)) (i32.const 23456))
(assert_return (invoke "tags" (i32.const 4) (i32.const 1)) (i32.const 2))
(assert_return (invoke "tags" (i32.const 16) (i32.const 2)) (i32.const 23467))
(assert_return (invoke "tags" (i32.const 8) (i32.const 2)) (i32.const 23))
(assert_return (invoke "tags" (i32.const 32) (i32.const 2)) (i32.const 2345))
(assert_return (invoke "tags" (i32.const 16) (i32.const 0)) (i32.const 234))

(assert_return (invoke "siblings" (i32.const 0)) (i32.const 2345678))
(assert_return (invoke "siblings" (i32.const 4)) (i32.const 28))
(assert_return (invoke "siblings" (i32.const 8)) (i32.const 2345678))
(assert_return (invoke "siblings" (i32.const 16)) (i32.const 2348))
(assert_return (invoke "siblings" (i32.const 32)) (i32.const 234578))
(assert_return (invoke "siblings" (i32.const 64)) (i32.const 234568))
(assert_return (invoke "siblings" (i32.const 128)) (i32.const -234567))
(assert_return (invoke "siblings" (i32.const 0x18)) (i32.const 2348))
(assert_return (invoke "siblings" (i32.const 0x28)) (i32.const 234578))
(assert_return (invoke "siblings" (i32.const 0xa8)) (i32.const -23457))

(assert_return (invoke "end-throw") (i32.const 1))
(assert_return (invoke "end-land") (i32.const 1))
(assert_return (invoke "end-call") (i32.const 2))
(assert_return (invoke "start-call") (i32.const 1))
(assert_return (invoke "tight" (i32.const 0)) (i32.const 1))
(assert_return (invoke "tight" (i32.const 2)) (i32.const 1))
(assert_return (invoke "tight" (i32.const 3)) (i32.const 1))
(assert_return (invoke "tight" (i32.const 4)) (i32.const 1))
(assert_return (invoke "equal") (i32.const 1))
(assert_return (invoke "empty") (i32.const 1))
