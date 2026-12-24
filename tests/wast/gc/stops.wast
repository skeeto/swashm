;; stops.wast: the reference maps of the cells where a call may stop
;;
;; runner: --level 3.0
;;
;; A call stops for fuel at a charge, before it, and the host may then
;; collect the heap, by the map of that cell. Elsewhere in a function a
;; collection comes only at an allocation or below a call, so a wrong
;; map at a charge shows nowhere but here, under --gcstops: the runner's
;; collection at every stop, after which the heap must verify.
;;
;; In each function two references wait on the operand stack for one kind
;; of instruction that may stop, or are its operands. Nothing else names
;; their objects, and a dead one is older, so that both move: a map that
;; leaves them out loses them. The slots above them hold 0x44440, which
;; is no object's word here: a map that names one more fails the verifier.
;; Two kinds are missing: the split of a chain of 65,536 units (FUEL), and
;; any.convert_extern, whose box is too small to cost anything.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (rec
    (type $s (struct (field $v i32) (field $next (ref null $s))))
    (type $pair (func (param (ref null $s) (ref null $s)) (result i32))))
  (type $refs (array (mut (ref null $s))))
  (type $four (struct (field v128 v128 (ref null $s) (ref null $s))))

  (tag $t (param (ref null $s) (ref null $s)))
  (memory 1)
  (table $fns funcref (elem $sum))
  (table $tab 20 (ref null $s))
  (elem $nulls (ref null $s)
    (ref.null $s) (ref.null $s) (ref.null $s) (ref.null $s)
    (ref.null $s) (ref.null $s) (ref.null $s) (ref.null $s))

  ;; The two, 40 and 2, in the first half of the parameters' four slots
  (func $two (param v128 v128) (result (ref $s) (ref $s))
    (drop (struct.new $s (i32.const 0) (ref.null $s)))
    (struct.new $s (i32.const 40) (ref.null $s))
    (struct.new $s (i32.const 2) (ref.null $s)))

  (func $sum (type $pair)
    (i32.add (struct.get $s $v (local.get 0))
             (struct.get $s $v (local.get 1))))

  (func $spin
    (local $k i32)
    (loop $l
      (br_if $l (i32.gt_u (i32.const 3)
        (local.tee $k (i32.add (local.get $k) (i32.const 1)))))))

  ;; Branches
  (func (export "br") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (block (br 0))
    (call $sum))
  (func (export "br_if") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (block (br_if 0 (local.get $k)))
    (call $sum))
  (func (export "if") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (if (local.get $k) (then (nop)))
    (call $sum))
  (func (export "compare") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (block (br_if 0 (i32.lt_u (local.get $k) (i32.const 9))))
    (call $sum))
  (func (export "step") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (loop $l
      (br_if $l (i32.ne (i32.const 5)
        (local.tee $k (i32.add (local.get $k) (i32.const 1))))))
    (call $sum))
  (func (export "copy") (param $n v128) (param $k i32) (result i32)
    (local $j i32)
    (call $two (local.get $n) (local.get $n))
    (block (local.set $j (local.get $k)) (br 0))
    (call $sum))
  (func (export "br_table") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (block (block (br_table 0 1 (local.get $k))))
    (call $sum))
  (func (export "br_on_cast") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (block (result eqref)
      (br_on_cast 0 eqref (ref $s) (ref.i31 (local.get $k))))
    (drop)
    (call $sum))

  ;; Branches that move the two
  (func (export "br, moved") (param $n v128) (param $k i32) (result i32)
    (block (result (ref null $s) (ref null $s))
      (i32.const 7)
      (call $two (local.get $n) (local.get $n))
      (br 0))
    (call $sum))
  (func (export "br_if, moved") (param $n v128) (param $k i32)
    (result i32)
    (block (result (ref null $s) (ref null $s))
      (i32.const 7)
      (call $two (local.get $n) (local.get $n))
      (br_if 0 (local.get $k))
      (unreachable))
    (call $sum))
  (func (export "br_on_null, moved") (param $n v128) (param $k i32)
    (result i32)
    (block (result (ref null $s) (ref null $s))
      (i32.const 7)
      (call $two (local.get $n) (local.get $n))
      (br_on_null 0 (ref.null func))
      (unreachable))
    (call $sum))

  ;; Calls and throws; the first waits for its callee's stops as well
  (func (export "call") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (call $spin)
    (local.set $k (i32.mul (local.get $k) (local.get $k)))
    (call $sum))
  (func (export "call_indirect") (param $n v128) (param $k i32)
    (result i32)
    (call $two (local.get $n) (local.get $n))
    (call_indirect $fns (type $pair) (i32.const 0)))
  (func (export "call_ref") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (call_ref $pair (ref.func $sum)))
  (func (export "return_call") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (return_call $sum))
  (func (export "return_call_indirect") (param $n v128) (param $k i32)
    (result i32)
    (call $two (local.get $n) (local.get $n))
    (return_call_indirect $fns (type $pair) (i32.const 0)))
  (func (export "return_call_ref") (param $n v128) (param $k i32)
    (result i32)
    (call $two (local.get $n) (local.get $n))
    (return_call_ref $pair (ref.func $sum)))
  (func (export "throw") (param $n v128) (param $k i32) (result i32)
    (block $h (result (ref null $s) (ref null $s))
      (try_table (catch $t $h)
        (call $two (local.get $n) (local.get $n))
        (throw $t))
      (unreachable))
    (call $sum))
  (func (export "throw_ref") (param $n v128) (param $k i32) (result i32)
    (block $h (result (ref null $s) (ref null $s))
      (try_table (catch $t $h)
        (block $e (result exnref)
          (try_table (catch_all_ref $e)
            (call $two (local.get $n) (local.get $n))
            (throw $t))
          (unreachable))
        (throw_ref))
      (unreachable))
    (call $sum))

  ;; Instructions that charge for what they allocate or write
  (func (export "struct.new") (param $n v128) (param $k i32) (result i32)
    (local $o (ref null $four))
    (local.get $n) (local.get $n)
    (call $two (local.get $n) (local.get $n))
    (local.set $o (struct.new $four))
    (call $sum (struct.get $four 2 (local.get $o))
               (struct.get $four 3 (local.get $o))))
  (func (export "array.new") (param $n v128) (param $k i32) (result i32)
    (local $a (ref null $refs))
    (call $two (local.get $n) (local.get $n))
    (local.set $a (array.new $refs (i32.const 99)))
    (call $sum (array.get $refs (local.get $a) (i32.const 98))))
  (func (export "array.new_fixed") (param $n v128) (param $k i32)
    (result i32)
    (local $a (ref null $refs))
    (ref.null $s) (ref.null $s) (ref.null $s) (ref.null $s)
    (call $two (local.get $n) (local.get $n))
    (local.set $a (array.new_fixed $refs 6))
    (call $sum (array.get $refs (local.get $a) (i32.const 4))
               (array.get $refs (local.get $a) (i32.const 5))))
  (func (export "array.new_elem") (param $n v128) (param $k i32)
    (result i32)
    (call $two (local.get $n) (local.get $n))
    (drop (array.new_elem $refs $nulls (i32.const 0) (i32.const 8)))
    (call $sum))
  (func (export "array.copy") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (array.copy $refs $refs
      (array.new_default $refs (i32.const 9)) (i32.const 0)
      (array.new_default $refs (i32.const 9)) (i32.const 0)
      (i32.const 9))
    (call $sum))
  (func (export "memory.fill") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (memory.fill (i32.const 0) (local.get $k) (i32.const 99))
    (call $sum))
  (func (export "memory.grow") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (drop (memory.grow (local.get $k)))
    (call $sum))
  (func (export "table.copy") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (table.copy $tab $tab (i32.const 0) (i32.const 9) (i32.const 9))
    (call $sum))
  (func (export "table.grow") (param $n v128) (param $k i32) (result i32)
    (call $two (local.get $n) (local.get $n))
    (drop (table.grow $tab (i32.const 9)))
    (call $sum (table.get $tab (i32.const 28))))

  ;; A br that moves nothing, right after a copy. Out of a local, the
  ;; copy goes to a slot that the br's map names, and the copy's must not:
  ;; above another reference, alone, and under a constant
  (func (export "alias") (param $n v128) (param $k i32) (result i32)
    (local $x (ref null $s))
    (call $two (local.get $n) (local.get $n))
    (local.set $x)
    (drop (i64x2.add (local.get $n) (local.get $n)))
    (local.get $x)
    (block (br 0))
    (local.set $x (ref.null $s))
    (call $sum))
  (func (export "alias, alone") (param $n v128) (param $k i32)
    (result i32)
    (local $x (ref null $s)) (local $y (ref null $s))
    (call $two (local.get $n) (local.get $n))
    (local.set $x)
    (local.set $y)
    (drop (i64x2.add (local.get $n) (local.get $n)))
    (local.get $x)
    (block (br 0))
    (call $sum (local.get $y)))
  (func (export "alias, below") (param $n v128) (param $k i32)
    (result i32)
    (local $x (ref null $s))
    (call $two (local.get $n) (local.get $n))
    (local.set $x)
    (drop (i64x2.add (local.get $n) (local.get $n)))
    (local.get $x) (i32.const 7)
    (block (br 0))
    (drop)
    (call $sum))
  (func (export "null alias") (param $n v128) (param $k i32) (result i32)
    (local $x nullref)
    (call $two (local.get $n) (local.get $n))
    (drop (i64x2.add (local.get $n) (local.get $n)))
    (block (result (ref null $s)) (local.get $x))
    (block (block (br 1)))
    (drop)
    (call $sum))

  ;; Into one, it comes from a slot that the copy's map must name, and the
  ;; br's doesn't: a block's result, then a call's, where each of the maps
  ;; counts two references
  (func (export "set") (param $n v128) (param $k i32) (result i32)
    (local $x (ref null $s)) (local $y (ref null $s))
    (block $b
      (if (result (ref null $s) (ref null $s)) (i32.eqz (local.get $k))
        (then (unreachable))
        (else (call $two (local.get $n) (local.get $n))))
      (local.set $y)
      (local.set $x)
      (br $b))
    (call $sum (local.get $x) (local.get $y)))
  (func (export "set, called") (param $n v128) (param $k i32) (result i32)
    (local $x (ref null $s))
    (block $b
      (call $two (local.get $n) (local.get $n))
      (local.set $x)
      (local.get $x)
      (br $b))
    (i32.add (i32.const 40) (struct.get $s $v (local.get $x))))
)
(assert_return (invoke "br"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "br_if"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "if"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "compare"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "step"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "copy"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "br_table"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "br_on_cast"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "br, moved"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "br_if, moved"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "br_on_null, moved"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "call"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "call_indirect"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "call_ref"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "return_call"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "return_call_indirect"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "return_call_ref"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "throw"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "throw_ref"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "struct.new"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "array.new"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "array.new_fixed"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "array.new_elem"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "array.copy"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "memory.fill"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "memory.grow"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "table.copy"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "table.grow"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "alias"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "alias, alone"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "alias, below"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "null alias"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "set"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
(assert_return (invoke "set, called"
  (v128.const i64x2 0x44440 0x44440) (i32.const 1)) (i32.const 42))
