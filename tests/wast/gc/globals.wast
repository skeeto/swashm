;; globals.wast: globals and tables of GC types, constant expressions
;;
;; runner: --level 3.0
;;
;; Globals of anyref, eqref, i31ref, structref and concrete types,
;; mutable and not, initialized by constant expressions that allocate
;; (struct.new, struct.new_default, array.new, array.new_default,
;; array.new_fixed, nested, and reading earlier globals, so two globals
;; share one object); ref.i31 and the conversions any.convert_extern
;; and extern.convert_any in constant expressions, and at run time on
;; the runner's host references, below 2^30 and above it (the box,
;; §11.8); tables of GC types, one with an initializer that allocates
;; once for every element, grown, filled, copied and set, read after
;; collections; elem segments whose items allocate, made once at
;; instantiation (eagerly), so table.init and array.new_elem from one
;; segment give the same objects; and a second module importing these
;; globals and tables, seeing the same objects.
;;
;; This is free and unencumbered software released into the public domain.

(module $g
  (type $pt (struct (field $x i32) (field $y i32)))
  (type $node (struct (field $v i32) (field $next (ref null $node))))
  (type $arr (array (mut i32)))
  (type $parr (array (ref null $pt)))

  (global $e1 (import "spectest" "global_i32") i32)
  (global $pt (export "pt") (ref $pt)
    (struct.new $pt (i32.const 3) (global.get $e1)))
  (global $same (export "alias") anyref (global.get $pt))
  (global $def (ref $pt) (struct.new_default $pt))
  (global $list (export "list") (mut (ref null $node))
    (struct.new $node (i32.const 1)
      (struct.new $node (i32.const 2)
        (struct.new $node (i32.const 3) (ref.null $node)))))
  (global $arr (mut (ref null $arr))
    (array.new $arr (i32.const 7) (i32.const 5)))
  (global $arr0 (ref $arr) (array.new_default $arr (i32.const 0)))
  (global $fixed (ref $parr)
    (array.new_fixed $parr 3 (global.get $pt) (ref.null $pt)
                             (struct.new $pt (i32.const 4) (i32.const 5))))
  (global $i31 (export "i31") i31ref (ref.i31 (i32.const -1)))
  (global $eq (mut eqref) (ref.i31 (i32.add (i32.const 0x3fffffff)
                                            (i32.const 2))))
  (global $sref (mut structref) (ref.null struct))
  (global $anyref (mut anyref) (ref.null none))

  (table $t (export "t") 8 12 (ref null $pt))
  (table $tn 3 (ref $pt) (struct.new $pt (i32.const 8) (i32.const 9)))
  (table $ta 2 anyref)
  (elem $seg (ref null $pt)
    (item (struct.new $pt (i32.const 10) (i32.const 11)))
    (item (global.get $pt))
    (item (ref.null $pt))
    (item (struct.new $pt (i32.const 12) (i32.const 13))))
  (elem (table $t) (i32.const 0) (ref null $pt)
    (item (struct.new $pt (i32.const 20) (i32.const 21)))
    (item (global.get $pt)))
  (elem (table $ta) (i32.const 0) anyref
    (item (ref.i31 (i32.const 5)))
    (item (array.new_fixed $arr 2 (i32.const 1) (i32.const 2))))

  (func $churn (param $n i32)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (drop (struct.new $node (local.get $n) (ref.null $node)))
        (local.set $n (i32.sub (local.get $n) (i32.const 1)))
        (br $next))))
  (func (export "churn") (param $n i32) (call $churn (local.get $n)))

  (func (export "globals") (result i32 i32 i32 i32 i32 i32 i32)
    (struct.get $pt $y (global.get $pt))
    (ref.eq (ref.cast eqref (global.get $same)) (global.get $pt))
    (struct.get $pt $x (global.get $def))
    (struct.get $node $v (struct.get $node $next
      (struct.get $node $next (global.get $list))))
    (i32.add (array.get $arr (global.get $arr) (i32.const 4))
             (array.len (global.get $arr0)))
    (ref.eq (array.get $parr (global.get $fixed) (i32.const 0))
            (global.get $pt))
    (i31.get_s (global.get $i31)))
  ;; 0x3fffffff + 2 wraps in 31 bits
  (func (export "eq") (result i32 i32)
    (i31.get_s (ref.cast (ref i31) (global.get $eq)))
    (i31.get_u (ref.cast (ref i31) (global.get $eq))))
  (func (export "set-globals")
    (global.set $list (struct.new $node (i32.const 9) (global.get $list)))
    (global.set $arr (array.new_fixed $arr 1 (i32.const 6)))
    (global.set $eq (global.get $pt))
    (global.set $sref (struct.new $pt (i32.const 30) (i32.const 31)))
    (global.set $anyref (array.new_default $arr (i32.const 3))))
  (func (export "read-globals") (result i32 i32 i32 i32 i32)
    (struct.get $node $v (struct.get $node $next (global.get $list)))
    (array.get $arr (global.get $arr) (i32.const 0))
    (ref.eq (global.get $eq) (global.get $pt))
    (struct.get $pt $y (ref.cast (ref $pt) (global.get $sref)))
    (array.len (ref.cast (ref array) (global.get $anyref))))

  ;; Tables
  (func (export "tables") (result i32 i32 i32 i32 i32 i32)
    (struct.get $pt $x (table.get $t (i32.const 0)))
    (ref.eq (table.get $t (i32.const 1)) (global.get $pt))
    (ref.is_null (table.get $t (i32.const 2)))
    (i32.and (ref.eq (table.get $tn (i32.const 0)) (table.get $tn (i32.const 2)))
             (i32.eq (struct.get $pt $y (table.get $tn (i32.const 1)))
                     (i32.const 9)))
    (i31.get_u (ref.cast (ref i31) (table.get $ta (i32.const 0))))
    (array.get $arr (ref.cast (ref $arr) (table.get $ta (i32.const 1)))
                    (i32.const 1)))
  (func (export "grow") (param $n i32) (result i32 i32)
    (table.grow $t (struct.new $pt (i32.const 40) (i32.const 41))
                   (local.get $n))
    (table.size $t))
  (func (export "get") (param $i i32) (result i32)
    (struct.get $pt $y (table.get $t (local.get $i))))
  (func (export "fill") (param $i i32) (param $n i32)
    (table.fill $t (local.get $i)
      (struct.new $pt (i32.const 50) (i32.const 51)) (local.get $n)))
  (func (export "copy") (param $d i32) (param $s i32) (param $n i32)
    (table.copy $t $t (local.get $d) (local.get $s) (local.get $n)))
  (func (export "same") (param $i i32) (param $j i32) (result i32)
    (ref.eq (table.get $t (local.get $i)) (table.get $t (local.get $j))))
  (func (export "set") (param $i i32) (param $v i32)
    (table.set $t (local.get $i)
      (struct.new $pt (local.get $v) (local.get $v))))
  (func (export "set-null") (param $i i32)
    (table.set $t (local.get $i) (ref.null $pt)))

  ;; The segment's objects are made once: table.init into $t at 4 and
  ;; array.new_elem give the same ones, and again after a collection
  (func (export "init") (result i32 i32 i32 i32)
    (local $a (ref $parr))
    (table.init $t $seg (i32.const 4) (i32.const 0) (i32.const 4))
    (call $churn (i32.const 5000))
    (local.set $a (array.new_elem $parr $seg (i32.const 0) (i32.const 4)))
    (ref.eq (table.get $t (i32.const 4))
            (array.get $parr (local.get $a) (i32.const 0)))
    (ref.eq (table.get $t (i32.const 5)) (global.get $pt))
    (ref.eq (table.get $t (i32.const 7))
            (array.get $parr (local.get $a) (i32.const 3)))
    (struct.get $pt $y (array.get $parr (local.get $a) (i32.const 3))))
  (func (export "init-again") (result i32)
    (ref.eq
      (array.get $parr (array.new_elem $parr $seg (i32.const 0) (i32.const 1))
                       (i32.const 0))
      (array.get $parr (array.new_elem $parr $seg (i32.const 0) (i32.const 1))
                       (i32.const 0))))
  (func (export "drop-seg") (elem.drop $seg))
  (func (export "init-dropped") (result i32)
    (array.len (array.new_elem $parr $seg (i32.const 0) (i32.const 1))))
)
(register "g" $g)

(assert_return (invoke "globals") (i32.const 666) (i32.const 1) (i32.const 0)
               (i32.const 3) (i32.const 7) (i32.const 1) (i32.const -1))
(assert_return (invoke "eq") (i32.const -0x3fffffff) (i32.const 0x40000001))
(assert_return (invoke "churn" (i32.const 10000)))
(assert_return (invoke "set-globals"))
(assert_return (invoke "churn" (i32.const 10000)))
(assert_return (invoke "read-globals") (i32.const 1) (i32.const 6)
               (i32.const 1) (i32.const 31) (i32.const 3))
(assert_return (invoke "tables") (i32.const 20) (i32.const 1) (i32.const 1)
               (i32.const 1) (i32.const 5) (i32.const 2))
(assert_return (invoke "init") (i32.const 1) (i32.const 1) (i32.const 1)
                               (i32.const 13))
(assert_return (invoke "init-again") (i32.const 1))
;; $t: 0 (20, 21), 1 pt, 2 and 3 null, then the segment at 4: (10,
;; 11), pt, null, (12, 13), and grown by 2: (40, 41) at 8 and 9
(assert_return (invoke "grow" (i32.const 2)) (i32.const 8) (i32.const 10))
(assert_return (invoke "grow" (i32.const 5)) (i32.const -1) (i32.const 10))
(assert_return (invoke "churn" (i32.const 10000)))
(assert_return (invoke "same" (i32.const 4) (i32.const 5)) (i32.const 0))
(assert_return (invoke "same" (i32.const 8) (i32.const 9)) (i32.const 1))
(assert_return (invoke "get" (i32.const 0)) (i32.const 21))
(assert_return (invoke "get" (i32.const 1)) (i32.const 666))
(assert_return (invoke "get" (i32.const 9)) (i32.const 41))
(assert_trap (invoke "get" (i32.const 10)) "out of bounds table access")
(assert_trap (invoke "get" (i32.const 6)) "null structure reference")
(assert_return (invoke "fill" (i32.const 1) (i32.const 2)))
(assert_return (invoke "same" (i32.const 1) (i32.const 2)) (i32.const 1))
;; 3..5 from 1..3, overlapping: (50, 51) twice, then 3's null
(assert_return (invoke "copy" (i32.const 3) (i32.const 1) (i32.const 3)))
(assert_return (invoke "churn" (i32.const 10000)))
(assert_return (invoke "same" (i32.const 4) (i32.const 1)) (i32.const 1))
(assert_trap (invoke "get" (i32.const 5)) "null structure reference")
(assert_return (invoke "get" (i32.const 7)) (i32.const 13))
(assert_return (invoke "set" (i32.const 0) (i32.const 60)))
(assert_return (invoke "get" (i32.const 0)) (i32.const 60))
(assert_return (invoke "set-null" (i32.const 0)))
(assert_trap (invoke "get" (i32.const 0)) "null structure reference")
(assert_trap (invoke "fill" (i32.const 9) (i32.const 2))
             "out of bounds table access")
(assert_trap (invoke "copy" (i32.const 0) (i32.const 8) (i32.const 3))
             "out of bounds table access")
(assert_return (invoke "drop-seg"))
(assert_trap (invoke "init-dropped") "out of bounds table access")

;; Another module sees the same objects through imports
(module
  (type $pt (struct (field $x i32) (field $y i32)))
  (type $node (struct (field $v i32) (field $next (ref null $node))))
  (global $pt (import "g" "pt") (ref $pt))
  (global $same (import "g" "alias") anyref)
  (global $list (import "g" "list") (mut (ref null $node)))
  (global $i31 (import "g" "i31") i31ref)
  (table $t (import "g" "t") 4 (ref null $pt))
  (func (export "imports") (result i32 i32 i32 i32 i32)
    (ref.eq (ref.cast eqref (global.get $same)) (global.get $pt))
    (struct.get $node $v (global.get $list))
    (i31.get_s (global.get $i31))
    (ref.eq (table.get $t (i32.const 2)) (table.get $t (i32.const 1)))
    (struct.get $pt $y (table.get $t (i32.const 2))))
  (func (export "push") (param $v i32)
    (global.set $list (struct.new $node (local.get $v) (global.get $list))))
)
(assert_return (invoke "imports") (i32.const 1) (i32.const 9) (i32.const -1)
               (i32.const 1) (i32.const 51))
(assert_return (invoke "push" (i32.const 99)))
(assert_return (invoke $g "read-globals") (i32.const 9) (i32.const 6)
               (i32.const 1) (i32.const 31) (i32.const 3))

;; The conversions, at run time on the runner's host references,
;; internalized below 2^30 and boxed above, and in constant expressions
;; on an i31 and a struct
(module
  (type $pt (struct (field $x i32)))
  (global $i31ext externref (extern.convert_any (ref.i31 (i32.const 3))))
  (global $i31back anyref (any.convert_extern (global.get $i31ext)))
  (global $ptext externref
    (extern.convert_any (struct.new $pt (i32.const 4))))
  (global $ptback anyref (any.convert_extern (global.get $ptext)))
  (func (export "conv") (param $e externref) (result externref i32 i32)
    (extern.convert_any (any.convert_extern (local.get $e)))
    (ref.test (ref i31) (any.convert_extern (local.get $e)))
    (ref.test (ref struct) (any.convert_extern (local.get $e))))
  (func (export "const") (result i32 i32 i32)
    (i31.get_u (ref.cast (ref i31) (global.get $i31back)))
    (struct.get $pt $x (ref.cast (ref $pt) (global.get $ptback)))
    (ref.is_null (global.get $ptext)))
)
(assert_return (invoke "conv" (ref.extern 1)) (ref.extern 1) (i32.const 0)
               (i32.const 0))
(assert_return (invoke "conv" (ref.extern 0x40000000))
               (ref.extern 0x40000000) (i32.const 0) (i32.const 0))
(assert_return (invoke "conv" (ref.null extern)) (ref.null extern)
               (i32.const 0) (i32.const 0))
(assert_return (invoke "const") (i32.const 3) (i32.const 4) (i32.const 0))
