;; fullroots.wast: collections at every allocation, with many roots
;;
;; runner: --level 3.0 --steps 20 --gcmax 69632
;;
;; The heap has room for 4 KiB of objects, and an array takes all but 8
;; bytes of it. So every object made here needs a minor collection, and a
;; major one, since the one it replaces was alive until then, and little
;; else costs anything. No command may do more than 20 steps a unit: a
;; root word pays for an eighth of one, and takes two or three steps in
;; each collection.
;;   - locals, operands: 1,000 references in frames, in locals and on the
;;     stack;
;; and then, with those before it still there:
;;   - 500 globals;
;;   - 1,000 words of element segments;
;;   - 1,000 roots of the host's;
;;   - 2,000 exceptions in a table, which an exception collection goes
;;     through before each major one.
;; Were one of these no part of the work, its command would do more.
;;
;; This is free and unencumbered software released into the public domain.

(module $full
  (import "swashm" "hold" (func $hold (param anyref) (result i32)))
  (type $s (struct))
  (type $bytes (array (mut i8)))
  (global $last (mut (ref null $s)) (ref.null $s))
  (global $fill (mut (ref null $bytes)) (ref.null $bytes))

  (func (export "fill")
    (global.set $fill (array.new_default $bytes (i32.const 4080))))
  ;; n objects, each alive until the next is made
  (func $news (export "news") (param $n i32)
    (loop $l
      (global.set $last (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func $locals (param $n i32) (param $d i32) (local
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref)
    (if (local.get $d)
      (then (call $locals (local.get $n)
                          (i32.sub (local.get $d) (i32.const 1))))
      (else (call $news (local.get $n)))))
  (func (export "locals") (param $n i32)
    (call $locals (local.get $n) (i32.const 3)))

  (func $ten (result
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref)
    (local $r anyref)
    (local.get $r) (local.get $r) (local.get $r) (local.get $r) (local.get $r)
    (local.get $r) (local.get $r) (local.get $r) (local.get $r) (local.get $r))
  (func $hundred (result
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref
    anyref anyref anyref anyref anyref anyref anyref anyref anyref anyref)
    (call $ten) (call $ten) (call $ten) (call $ten) (call $ten)
    (call $ten) (call $ten) (call $ten) (call $ten) (call $ten))
  (func (export "operands") (param $n i32)
    (call $hundred) (call $hundred) (call $hundred) (call $hundred)
    (call $hundred) (call $hundred) (call $hundred) (call $hundred)
    (call $hundred) (call $hundred)
    (call $news (local.get $n))
    (return))

  (func (export "hold") (param $n i32)
    (loop $l
      (drop (call $hold (ref.i31 (local.get $n))))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (tag $e)
  (table $kept 2000 exnref)
  (func (export "throw") (param $n i32)
    (loop $l
      (local.set $n (i32.sub (local.get $n) (i32.const 1)))
      (table.set $kept (local.get $n)
        (block $h (result exnref)
          (try_table (catch_all_ref $h) (throw $e))
          (unreachable)))
      (br_if $l (local.get $n))))
)

(assert_return (invoke "fill"))
(assert_return (invoke "locals" (i32.const 50)))
(assert_return (invoke "operands" (i32.const 50)))

(module definition $globals
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any))
  (global (mut anyref) (ref.null any)) (global (mut anyref) (ref.null any)))
(module instance $g0 $globals)
(module instance $g1 $globals)
(module instance $g2 $globals)
(module instance $g3 $globals)
(module instance $g4 $globals)
(assert_return (invoke $full "news" (i32.const 50)))

(module definition $words
  (elem anyref
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)
  (ref.null any) (ref.null any) (ref.null any) (ref.null any) (ref.null any)))
(module instance $w0 $words)
(module instance $w1 $words)
(module instance $w2 $words)
(module instance $w3 $words)
(module instance $w4 $words)
(module instance $w5 $words)
(module instance $w6 $words)
(module instance $w7 $words)
(module instance $w8 $words)
(module instance $w9 $words)
(assert_return (invoke $full "news" (i32.const 50)))

(assert_return (invoke $full "hold" (i32.const 1000)))
(assert_return (invoke $full "news" (i32.const 50)))

(assert_return (invoke $full "throw" (i32.const 2000)))
(assert_return (invoke $full "news" (i32.const 50)))
