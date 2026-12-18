;; young.wast: old objects holding young ones (M12, §11.8's generations)
;;
;; runner: --level 3.0
;; runner digests: test
;;
;; Every store that can put a young reference where a minor collection
;; would not otherwise look, each followed by $age: a minor collection
;; (swashm.gcminor, the test build's) and then 1.25 MiB of garbage, whose
;; allocation runs minor collections in any build at any gcyoung up to
;; 1 MiB and overwrites the bytes they freed, so a slot the minor failed
;; to rewrite reads garbage (a failed cast, a wrong value). The forms:
;; struct.set and array.set of anyref, eqref, a concrete reference and
;; externref (the barrier's four handlers), array.fill, array.copy and
;; array.init_elem into old arrays (gcxop's logging, and its collect
;; first when the young words would not fit the store buffer),
;; global.set, table.set, table.fill, table.grow, table.copy and
;; table.init (remembered globals and tables), a throw whose payload is
;; young (exnyoung), and allocating segments' spans at instantiation
;; (young until the next collection). Then the buffer's edge cases: a
;; slot logged twice in one nursery (young, null or i31, young again,
;; with a dead young object below the live one: forwarding twice would
;; land on another object), an array.copy over a logged slot, and both
;; again after an overflow; the soft limit (6,144 stores, no allocation
;; between) and an overflow (10,000), each followed by an allocation
;; that collects; a list appended through its old tail across minors
;; and a major. The chunk modes stop and resume at every instruction,
;; so around each barrier and each bulk op's collect-first rerun.
;;
;; This is free and unencumbered software released into the public domain.

(module $young
  (import "swashm" "gc" (func $gc))
  (import "swashm" "gcminor" (func $minor))

  (type $node (struct (field $v i32) (field $next (mut (ref null $node)))))
  (type $box (struct (field $any (mut anyref)) (field $eq (mut eqref))
                     (field $n (mut (ref null $node)))
                     (field $ext (mut externref)) (field $k i32)))
  (type $nodes (array (mut (ref null $node))))
  (type $anys (array (mut anyref)))
  (type $exts (array (mut externref)))
  (type $bytes (array (mut i8)))
  (tag $e (param anyref i32))

  (global $box (mut (ref null $box)) (ref.null $box))
  (global $arr (export "arr") (mut (ref null $nodes)) (ref.null $nodes))
  (global $big (mut (ref null $nodes)) (ref.null $nodes))
  (global $anys (mut (ref null $anys)) (ref.null $anys))
  (global $exts (mut (ref null $exts)) (ref.null $exts))
  (global $tail (mut (ref null $node)) (ref.null $node))
  (global $head (mut (ref null $node)) (ref.null $node))
  (global $g (mut anyref) (ref.null any))
  (global $ge (mut externref) (ref.null extern))
  (global $gn (mut (ref null $node)) (ref.null $node))
  (global $x (mut exnref) (ref.null exn))
  (global $made anyref (struct.new $node (i32.const 5) (ref.null $node)))
  (table $t 4 anyref)
  (table $t2 4 anyref)
  (table $te 2 externref)
  (elem $seg (ref null $node)
    (item (struct.new $node (i32.const 70) (ref.null $node)))
    (item (struct.new $node (i32.const 71) (ref.null $node)))
    (item (ref.null $node))
    (item (struct.new $node (i32.const 73) (ref.null $node))))

  (func $new (param $v i32) (result (ref $node))
    (struct.new $node (local.get $v) (ref.null $node)))

  ;; A minor collection now in the test build, then 1.25 MiB of garbage
  (func $age
    (local $i i32)
    (call $minor)
    (loop $next
      (drop (array.new_default $bytes (i32.const 262144)))
      (br_if $next (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 5)))))

  ;; n nodes of garbage
  (func $churn (param $n i32)
    (local $i i32)
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (drop (call $new (local.get $i)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next))))

  ;; The value of an anyref that must be a node, or -1 for null
  (func $val (param $r anyref) (result i32)
    (if (result i32) (ref.is_null (local.get $r))
      (then (i32.const -1))
      (else (struct.get $node $v (ref.cast (ref $node) (local.get $r))))))

  (func $valx (param $r externref) (result i32)
    (call $val (any.convert_extern (local.get $r))))

  ;; The value of $arr's node i
  (func $at (param $i i32) (result i32)
    (struct.get $node $v (array.get $nodes (global.get $arr) (local.get $i))))

  ;; The old objects: made, then promoted
  (func (export "setup")
    (global.set $box (struct.new_default $box))
    (global.set $arr (array.new_default $nodes (i32.const 16)))
    (global.set $big (array.new_default $nodes (i32.const 10000)))
    (global.set $anys (array.new_default $anys (i32.const 4)))
    (global.set $exts (array.new_default $exts (i32.const 4)))
    (global.set $head (call $new (i32.const 0)))
    (global.set $tail (global.get $head))
    (call $age))

  ;; The barrier's four handlers: a young node into each kind of field
  ;; and element of old objects
  (func (export "fields") (result i32 i32 i32 i32 i32 i32 i32)
    (struct.set $box $any (global.get $box) (call $new (i32.const 1)))
    (struct.set $box $eq (global.get $box) (call $new (i32.const 2)))
    (struct.set $box $n (global.get $box) (call $new (i32.const 3)))
    (struct.set $box $ext (global.get $box)
                (extern.convert_any (call $new (i32.const 4))))
    (array.set $anys (global.get $anys) (i32.const 1) (call $new (i32.const 5)))
    (array.set $exts (global.get $exts) (i32.const 2)
               (extern.convert_any (call $new (i32.const 6))))
    (array.set $nodes (global.get $arr) (i32.const 3) (call $new (i32.const 7)))
    (call $age)
    (call $val (struct.get $box $any (global.get $box)))
    (call $val (struct.get $box $eq (global.get $box)))
    (struct.get $node $v (struct.get $box $n (global.get $box)))
    (call $valx (struct.get $box $ext (global.get $box)))
    (call $val (array.get $anys (global.get $anys) (i32.const 1)))
    (call $valx (array.get $exts (global.get $exts) (i32.const 2)))
    (struct.get $node $v (array.get $nodes (global.get $arr) (i32.const 3))))

  ;; Stores the barrier may skip (i31, null, old values, host words) mixed
  ;; with ones it may not, into the same slots
  (func (export "mixed") (result i32 i32 i32 i32)
    (struct.set $box $eq (global.get $box) (ref.i31 (i32.const 9)))
    (struct.set $box $any (global.get $box) (global.get $made))
    (struct.set $box $n (global.get $box) (ref.null $node))
    (array.set $anys (global.get $anys) (i32.const 0)
               (any.convert_extern (ref.null extern)))
    (call $age)
    (i31.get_s (ref.cast (ref i31) (struct.get $box $eq (global.get $box))))
    (call $val (struct.get $box $any (global.get $box)))
    (ref.is_null (struct.get $box $n (global.get $box)))
    (call $val (array.get $anys (global.get $anys) (i32.const 0))))

  ;; One slot logged twice in a nursery: young, then null or i31, then
  ;; young again, the first young object dead below the second
  (func (export "twice") (result i32 i32 i32)
    (struct.set $box $n (global.get $box) (call $new (i32.const 20)))
    (struct.set $box $n (global.get $box) (ref.null $node))
    (struct.set $box $n (global.get $box) (call $new (i32.const 21)))
    (struct.set $box $eq (global.get $box) (call $new (i32.const 22)))
    (struct.set $box $eq (global.get $box) (ref.i31 (i32.const 1)))
    (drop (call $new (i32.const 0)))
    (struct.set $box $eq (global.get $box) (call $new (i32.const 23)))
    (array.set $nodes (global.get $arr) (i32.const 0)
               (call $new (i32.const 24)))
    (array.set $nodes (global.get $arr) (i32.const 0)
               (call $new (i32.const 25)))
    (call $age)
    (struct.get $node $v (struct.get $box $n (global.get $box)))
    (call $val (struct.get $box $eq (global.get $box)))
    (call $at (i32.const 0)))

  ;; An array.copy over a logged slot: arr[4] young (logged), then a copy
  ;; of four young nodes over arr[2..6) (logged again, no previous-word
  ;; test), a dead young node below them
  (func (export "copy-over") (result i32)
    (local $src (ref $nodes)) (local $i i32) (local $s i32)
    (array.set $nodes (global.get $arr) (i32.const 4)
               (call $new (i32.const 30)))
    (drop (call $new (i32.const 0)))
    (local.set $src (array.new_fixed $nodes 4
      (call $new (i32.const 31)) (call $new (i32.const 32))
      (call $new (i32.const 33)) (call $new (i32.const 34))))
    (array.copy $nodes $nodes (global.get $arr) (i32.const 2)
                (local.get $src) (i32.const 0) (i32.const 4))
    (call $age)
    (loop $sum
      (local.set $s (i32.add (i32.mul (local.get $s) (i32.const 100))
                             (call $at (i32.add (local.get $i)
                                                (i32.const 2)))))
      (br_if $sum (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 4))))
    (local.get $s))

  ;; array.fill and array.copy of young words into old arrays, small
  ;; enough to log
  (func (export "bulk") (result i32 i32 i32)
    (array.fill $nodes (global.get $arr) (i32.const 8)
                (call $new (i32.const 40)) (i32.const 4))
    (array.copy $nodes $nodes (global.get $arr) (i32.const 12)
      (array.new_fixed $nodes 2 (call $new (i32.const 41))
                                (call $new (i32.const 42)))
      (i32.const 0) (i32.const 2))
    (call $age)
    (i32.add (call $at (i32.const 8)) (call $at (i32.const 11)))
    (ref.eq (array.get $nodes (global.get $arr) (i32.const 8))
            (array.get $nodes (global.get $arr) (i32.const 11)))
    (i32.add (call $at (i32.const 12)) (call $at (i32.const 13))))

  ;; Remembered globals and tables
  (func (export "containers") (result i32 i32 i32 i32 i32 i32 i32 i32)
    (global.set $g (call $new (i32.const 50)))
    (global.set $ge (extern.convert_any (call $new (i32.const 51))))
    (global.set $gn (call $new (i32.const 52)))
    (table.set $t (i32.const 0) (call $new (i32.const 53)))
    (table.set $te (i32.const 1)
               (extern.convert_any (call $new (i32.const 54))))
    (table.fill $t (i32.const 1) (call $new (i32.const 55)) (i32.const 2))
    (drop (table.grow $t (call $new (i32.const 56)) (i32.const 1)))
    (call $age)
    (table.copy $t2 $t (i32.const 0) (i32.const 0) (i32.const 4))
    (call $age)
    (call $val (global.get $g))
    (call $valx (global.get $ge))
    (struct.get $node $v (global.get $gn))
    (call $val (table.get $t (i32.const 0)))
    (call $valx (table.get $te (i32.const 1)))
    (i32.add (call $val (table.get $t (i32.const 1)))
             (call $val (table.get $t (i32.const 2))))
    (call $val (table.get $t (i32.const 4)))
    (i32.add (call $val (table.get $t2 (i32.const 0)))
             (call $val (table.get $t2 (i32.const 2)))))

  ;; table.copy from a table holding young words into an unremembered
  ;; one, and table.init from the segment
  (func (export "copy-young") (result i32 i32 i32)
    (table.set $t (i32.const 3) (call $new (i32.const 60)))
    (table.copy $t2 $t (i32.const 1) (i32.const 3) (i32.const 1))
    (table.init $t2 $seg (i32.const 2) (i32.const 0) (i32.const 2))
    (call $age)
    (call $val (table.get $t2 (i32.const 1)))
    (call $val (table.get $t2 (i32.const 2)))
    (call $val (table.get $t2 (i32.const 3))))

  ;; An exception made with a young payload, kept as an exnref in a global
  ;; across minors, then thrown again
  (func (export "exn") (result i32 i32)
    (local $r anyref) (local $k i32)
    (global.set $x
      (block $h (result exnref)
        (try_table (catch_all_ref $h)
          (throw $e (call $new (i32.const 80)) (i32.const 81)))
        (unreachable)))
    (call $age)
    (block $c (result anyref i32)
      (try_table (catch $e $c)
        (throw_ref (global.get $x)))
      (unreachable))
    (local.set $k)
    (local.set $r)
    (call $val (local.get $r))
    (local.get $k))

  ;; The soft limit and overflow: one young node stored into n distinct
  ;; slots of an old array, no allocation between, then an allocation,
  ;; whose minor must find every slot (through the buffer, or with sbover
  ;; through every old object); then the slots twice logged as above
  (func (export "spray") (param $n i32) (param $v i32) (result i32)
    (local $y (ref $node)) (local $i i32) (local $c i32)
    (local.set $y (call $new (local.get $v)))
    (loop $store
      (array.set $nodes (global.get $big) (local.get $i) (local.get $y))
      (br_if $store (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (local.get $n))))
    ;; after the overflow: a slot set young, null, young again
    (struct.set $box $n (global.get $box) (call $new (i32.const 90)))
    (struct.set $box $n (global.get $box) (ref.null $node))
    (struct.set $box $n (global.get $box) (call $new (i32.add (local.get $v)
                                                              (i32.const 1))))
    (call $age)
    (local.set $i (i32.const 0))
    (loop $count
      (local.set $c (i32.add (local.get $c)
        (i32.and (ref.eq (array.get $nodes (global.get $big) (local.get $i))
                         (array.get $nodes (global.get $big) (i32.const 0)))
                 (i32.eq (struct.get $node $v (array.get $nodes
                           (global.get $big) (local.get $i)))
                         (local.get $v)))))
      (br_if $count (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (local.get $n))))
    (i32.add (local.get $c)
             (i32.mul (i32.const 100000)
                      (i32.sub (struct.get $node $v
                                 (struct.get $box $n (global.get $box)))
                               (local.get $v)))))

  ;; Bulk ops whose young words would not fit the store buffer: each
  ;; collects first (a minor that promotes the value) and reruns. The
  ;; sum of the values filled, and of those copied.
  (func (export "fill-big") (param $v i32) (result i32)
    (local $i i32) (local $s i32)
    (array.fill $nodes (global.get $big) (i32.const 0)
                (call $new (local.get $v)) (i32.const 10000))
    (call $age)
    (loop $sum
      (local.set $s (i32.add (local.get $s)
        (struct.get $node $v (array.get $nodes (global.get $big)
                                       (local.get $i)))))
      (br_if $sum (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 10000))))
    (local.get $s))
  (func (export "copy-big") (result i32)
    (local $src (ref $nodes)) (local $i i32) (local $s i32)
    (local.set $src (array.new_default $nodes (i32.const 9000)))
    (loop $make
      (array.set $nodes (local.get $src) (local.get $i)
                 (call $new (local.get $i)))
      (br_if $make (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 9000))))
    (array.copy $nodes $nodes (global.get $big) (i32.const 1000)
                (local.get $src) (i32.const 0) (i32.const 9000))
    (call $age)
    (local.set $i (i32.const 1000))
    (loop $sum
      (local.set $s (i32.add (local.get $s)
        (struct.get $node $v (array.get $nodes (global.get $big)
                                       (local.get $i)))))
      (br_if $sum (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 10000))))
    (local.get $s))

  ;; A list appended through its old tail (every append an old-to-young
  ;; store once the tail is promoted), minors every 100 nodes; the sum
  (func $sum (result i32)
    (local $p (ref null $node)) (local $s i32)
    (local.set $p (global.get $head))
    (block $done
      (loop $next
        (br_if $done (ref.is_null (local.get $p)))
        (local.set $s (i32.add (local.get $s)
                               (struct.get $node $v (local.get $p))))
        (local.set $p (struct.get $node $next (local.get $p)))
        (br $next)))
    (local.get $s))
  (func (export "append") (param $n i32) (result i32)
    (local $i i32) (local $o (ref $node))
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (local.set $o (call $new (local.get $i)))
        (struct.set $node $next (global.get $tail) (local.get $o))
        (global.set $tail (local.get $o))
        (call $churn (i32.const 3))
        (if (i32.eqz (i32.rem_u (local.get $i) (i32.const 100)))
          (then (call $minor)))
        (br $next)))
    (call $age)
    (call $sum))
  (func (export "major") (result i32)
    (call $gc)
    (call $churn (i32.const 2000))
    (call $sum))
)

(assert_return (invoke "setup"))
(assert_return (invoke "fields")
  (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4) (i32.const 5)
  (i32.const 6) (i32.const 7))
(assert_return (invoke "mixed") (i32.const 9) (i32.const 5) (i32.const 1)
                                (i32.const -1))
(assert_return (invoke "twice") (i32.const 21) (i32.const 23) (i32.const 25))
(assert_return (invoke "copy-over") (i32.const 31323334))
(assert_return (invoke "bulk") (i32.const 80) (i32.const 1) (i32.const 83))
(assert_return (invoke "containers")
  (i32.const 50) (i32.const 51) (i32.const 52) (i32.const 53) (i32.const 54)
  (i32.const 110) (i32.const 56) (i32.const 108))
(assert_return (invoke "copy-young") (i32.const 60) (i32.const 70)
                                     (i32.const 71))
(assert_return (invoke "exn") (i32.const 80) (i32.const 81))
(assert_return (invoke "spray" (i32.const 100) (i32.const 1000))
               (i32.const 100100))
(assert_return (invoke "spray" (i32.const 6144) (i32.const 2000))
               (i32.const 106144))
(assert_return (invoke "spray" (i32.const 8192) (i32.const 3000))
               (i32.const 108192))
(assert_return (invoke "spray" (i32.const 10000) (i32.const 4000))
               (i32.const 110000))
(assert_return (invoke "fill-big" (i32.const 7)) (i32.const 70000))
(assert_return (invoke "copy-big") (i32.const 40495500))
(assert_return (invoke "append" (i32.const 1000)) (i32.const 500500))
(assert_return (invoke "major") (i32.const 500500))
(assert_return (invoke "append" (i32.const 500)) (i32.const 625750))
(assert_return (invoke "fields")
  (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4) (i32.const 5)
  (i32.const 6) (i32.const 7))
(register "young" $young)

;; A second module: its segment's allocating items make a span young until
;; the next collection, copied by array.init_elem into the first module's
;; old array and by table.init into its own table
(module $spans
  (type $node (struct (field $v i32) (field $next (mut (ref null $node)))))
  (type $nodes (array (mut (ref null $node))))
  (type $bytes (array (mut i8)))
  (import "young" "arr" (global $arr (mut (ref null $nodes))))
  (import "swashm" "gcminor" (func $minor))
  (table $t 3 (ref null $node))
  (elem $seg (ref null $node)
    (item (struct.new $node (i32.const 100) (ref.null $node)))
    (item (struct.new $node (i32.const 101) (ref.null $node)))
    (item (struct.new $node (i32.const 102) (ref.null $node))))
  (func $age
    (local $i i32)
    (call $minor)
    (loop $next
      (drop (array.new_default $bytes (i32.const 262144)))
      (br_if $next (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 5)))))
  (func (export "spans") (result i32 i32 i32)
    (array.init_elem $nodes $seg (global.get $arr) (i32.const 5) (i32.const 0)
                     (i32.const 3))
    (table.init $t $seg (i32.const 0) (i32.const 1) (i32.const 2))
    (call $age)
    (i32.add (struct.get $node $v (array.get $nodes (global.get $arr)
                                             (i32.const 5)))
             (struct.get $node $v (array.get $nodes (global.get $arr)
                                             (i32.const 7))))
    (struct.get $node $v (table.get $t (i32.const 0)))
    (struct.get $node $v (table.get $t (i32.const 1))))
)

(assert_return (invoke "spans") (i32.const 202) (i32.const 101)
                                (i32.const 102))
(assert_return (invoke $young "fields")
  (i32.const 1) (i32.const 2) (i32.const 3) (i32.const 4) (i32.const 5)
  (i32.const 6) (i32.const 7))
