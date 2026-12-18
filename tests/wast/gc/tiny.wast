;; tiny.wast: a 4 KiB young generation (M12, §11.8's generations)
;;
;; runner: --level 3.0 --gcyoung 4096
;;
;; With swashm_Config.gcyoung at 4 KiB a minor collection runs every few
;; dozen allocations, with nothing forced, so every store form meets
;; minors mid-call: a list appended through its old tail, young nodes
;; stored into an old array by array.set, array.fill and array.copy, a
;; global and a table set young, exceptions carrying young payloads
;; caught after minors, and 9,000 stores of one young node between two
;; allocations (an overflow of the store buffer). Each node keeps w =
;; 3v, so a slot a minor failed to rewrite reads a node that breaks it
;; (or traps); "check" counts the reachable nodes that do. Results do
;; not depend on where collections ran, so the digests are the usual
;; ones.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $node (struct (field $v i32) (field $w i32)
                      (field $next (mut (ref null $node)))))
  (type $nodes (array (mut (ref null $node))))
  (tag $e (param (ref $node)))

  (global $arr (mut (ref null $nodes)) (ref.null $nodes))
  (global $big (mut (ref null $nodes)) (ref.null $nodes))
  (global $head (mut (ref null $node)) (ref.null $node))
  (global $tail (mut (ref null $node)) (ref.null $node))
  (global $g (mut anyref) (ref.null any))
  (table $t 8 anyref)

  (func $new (param $v i32) (result (ref $node))
    (struct.new $node (local.get $v) (i32.mul (local.get $v) (i32.const 3))
                      (ref.null $node)))

  ;; 1 if r is null or a node with w = 3v, else 0
  (func $good (param $r anyref) (result i32)
    (local $n (ref $node))
    (if (result i32) (ref.is_null (local.get $r))
      (then (i32.const 1))
      (else
        (local.set $n (ref.cast (ref $node) (local.get $r)))
        (i32.eq (struct.get $node $w (local.get $n))
                (i32.mul (struct.get $node $v (local.get $n))
                         (i32.const 3))))))

  ;; v caught from an exception whose payload was young when thrown;
  ;; allocation between the throw and the read runs minors
  (func $catch (param $v i32) (result i32)
    (local $n (ref $node))
    (local.set $n
      (block $c (result (ref $node))
        (try_table (catch $e $c)
          (throw $e (call $new (local.get $v))))
        (unreachable)))
    (drop (call $run (i32.const 40)))
    (i32.add (struct.get $node $v (local.get $n))
             (i32.sub (struct.get $node $w (local.get $n))
                      (i32.mul (local.get $v) (i32.const 3)))))

  (func (export "setup")
    (global.set $arr (array.new_default $nodes (i32.const 64)))
    (global.set $big (array.new_default $nodes (i32.const 9000)))
    (global.set $head (call $new (i32.const 0)))
    (global.set $tail (global.get $head)))

  ;; n rounds of every store form; the sum of the caught values
  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $o (ref $node)) (local $s i32)
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (local.set $o (call $new (local.get $i)))
        (struct.set $node $next (global.get $tail) (local.get $o))
        (global.set $tail (local.get $o))
        (array.set $nodes (global.get $arr)
                   (i32.and (local.get $i) (i32.const 63))
                   (call $new (local.get $i)))
        (if (i32.eqz (i32.rem_u (local.get $i) (i32.const 7)))
          (then
            (array.fill $nodes (global.get $arr)
                        (i32.and (local.get $i) (i32.const 31))
                        (call $new (local.get $i)) (i32.const 8))))
        (if (i32.eqz (i32.rem_u (local.get $i) (i32.const 11)))
          (then
            (array.copy $nodes $nodes (global.get $arr)
                        (i32.and (local.get $i) (i32.const 15))
                        (array.new_fixed $nodes 3
                          (call $new (local.get $i))
                          (ref.null $node)
                          (call $new (i32.add (local.get $i) (i32.const 1))))
                        (i32.const 0) (i32.const 3))))
        (global.set $g (call $new (local.get $i)))
        (table.set $t (i32.and (local.get $i) (i32.const 7))
                   (call $new (local.get $i)))
        (if (i32.eqz (i32.rem_u (local.get $i) (i32.const 13)))
          (then
            (local.set $s (i32.add (local.get $s)
                                   (call $catch (local.get $i))))))
        (br $next)))
    (local.get $s))

  ;; One young node into n slots of the old array between allocations
  (func (export "spray") (param $n i32) (param $v i32)
    (local $y (ref $node)) (local $i i32)
    (local.set $y (call $new (local.get $v)))
    (loop $store
      (array.set $nodes (global.get $big) (local.get $i) (local.get $y))
      (br_if $store (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                     (i32.const 1)))
                              (local.get $n))))
    (drop (call $run (i32.const 50))))

  (func $run (param $n i32) (result i32)
    (local $i i32)
    (loop $next
      (drop (call $new (local.get $i)))
      (br_if $next (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (local.get $n))))
    (local.get $n))

  ;; The list's sum, and the count of reachable nodes that break w = 3v
  (func (export "check") (result i32 i32)
    (local $p (ref null $node)) (local $s i32) (local $bad i32) (local $i i32)
    (local.set $p (global.get $head))
    (block $done
      (loop $next
        (br_if $done (ref.is_null (local.get $p)))
        (local.set $s (i32.add (local.get $s)
                               (struct.get $node $v (local.get $p))))
        (local.set $bad (i32.add (local.get $bad)
                                 (i32.eqz (call $good (local.get $p)))))
        (local.set $p (struct.get $node $next (local.get $p)))
        (br $next)))
    (loop $arr
      (local.set $bad (i32.add (local.get $bad)
        (i32.eqz (call $good (array.get $nodes (global.get $arr)
                                       (local.get $i))))))
      (br_if $arr (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 64))))
    (local.set $i (i32.const 0))
    (loop $big
      (local.set $bad (i32.add (local.get $bad)
        (i32.eqz (call $good (array.get $nodes (global.get $big)
                                       (local.get $i))))))
      (br_if $big (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 9000))))
    (local.set $i (i32.const 0))
    (loop $tab
      (local.set $bad (i32.add (local.get $bad)
        (i32.eqz (call $good (table.get $t (local.get $i))))))
      (br_if $tab (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                   (i32.const 1)))
                            (i32.const 8))))
    (local.set $bad (i32.add (local.get $bad)
                             (i32.eqz (call $good (global.get $g)))))
    (local.get $s)
    (local.get $bad))

  ;; The value every slot of the old array holds after "spray"
  (func (export "sprayed") (result i32)
    (local $i i32) (local $c i32)
    (loop $next
      (local.set $c (i32.add (local.get $c)
        (struct.get $node $v (array.get $nodes (global.get $big)
                                       (local.get $i)))))
      (br_if $next (i32.lt_u (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 9000))))
    (local.get $c))
)

(assert_return (invoke "setup"))
(assert_return (invoke "run" (i32.const 2000)) (i32.const 153153))
(assert_return (invoke "check") (i32.const 2001000) (i32.const 0))
(assert_return (invoke "spray" (i32.const 9000) (i32.const 5)))
(assert_return (invoke "sprayed") (i32.const 45000))
(assert_return (invoke "run" (i32.const 1000)) (i32.const 38038))
(assert_return (invoke "check") (i32.const 2501500) (i32.const 0))
(assert_return (invoke "spray" (i32.const 6500) (i32.const 6)))
(assert_return (invoke "sprayed") (i32.const 51500))
(assert_return (invoke "check") (i32.const 2501500) (i32.const 0))
