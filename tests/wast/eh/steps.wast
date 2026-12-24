;; steps.wast: what a unit of fuel buys in throws and their collections
;;
;; runner: --level 3.0 --steps 2
;;
;; As in ../steps.wast, for a throw's search and the exception heap: no
;; command here may do more than 2 steps a unit, and 8,192 more, which are
;; for what comes once in a store (../gc/once.wast).
;;   - nest: a throw under 100 frames, each inside 200 try_tables without
;;     clauses, which cost nothing up to 0.5.0 (the review of 2026-12-23
;;     had 200,000 in 10,000 frames, for 4.6 s of search);
;;   - closed: throws after 200 try_tables that have ended, free then too;
;;   - clauses: throws that a try_table's last clause catches, of 200;
;;   - again: one exception, thrown again and again to a clause that takes
;;     its 124 slots, which nothing pushes a second time;
;;   - frames: collections under 8,000 frames, which were free, each for as
;;     little fuel as code can bring one.
;; rootsteps.wast has the collections with much to visit.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (tag $e)
  (tag $no)
  (tag $big (param
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128))

  (func $under (param $n i32)
    (if (i32.eqz (local.get $n)) (then (throw $e)))
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table (try_table (try_table (try_table (try_table
    (try_table (try_table
    (call $under (i32.sub (local.get $n) (i32.const 1)))
    ))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))
    ))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))
    )))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))
  (func (export "nest")
    (block $h
      (try_table (catch $e $h) (call $under (i32.const 100)))))

  (func $closed
    (block $h
      (try_table (catch $e $h)
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table (try_table (try_table (try_table (try_table
        (try_table (try_table
        ))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))
        ))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))
        ))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))
        (throw $e))))
  (func (export "closed") (param $n i32)
    (loop $l
      (call $closed)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (func (export "clauses") (param $n i32)
    (loop $l
      (block $h
        (try_table
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $no $h) (catch $no $h) (catch $no $h)
          (catch $e $h)
          (throw $e)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (type $values (func (result
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128)))
  (func (export "again") (param $n i32) (local $x exnref) (local $v v128)
    (local.set $x
      (block $h (result exnref)
        (try_table (catch_all_ref $h)
          (throw $big
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v) (local.get $v) (local.get $v)
            (local.get $v) (local.get $v)))
        (unreachable)))
    (loop $l
      (block $done
        (block $h (type $values)
          (try_table (catch $big $h) (throw_ref (local.get $x)))
          (unreachable))
        (br $done))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  ;; 4n exceptions, each garbage at once. One of 1,032 bytes takes a cell
  ;; of 1,536, and the catch of one has pushed the values of the next
  (type $have (func (param i64
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128)))
  (type $next (func (param i64
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128)
    (result i64
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128
    exnref)))
  (tag $odd (type $have))
  (func $garbage (param $n i32) (local $v v128)
    (i64.const 0)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v)
    (loop $l (type $have)
      (block $h (type $next)
        (try_table (type $have) (catch_ref $odd $h) (throw $odd))
        (unreachable))
      (drop)
      (block $h (type $next)
        (try_table (type $have) (catch_ref $odd $h) (throw $odd))
        (unreachable))
      (drop)
      (block $h (type $next)
        (try_table (type $have) (catch_ref $odd $h) (throw $odd))
        (unreachable))
      (drop)
      (block $h (type $next)
        (try_table (type $have) (catch_ref $odd $h) (throw $odd))
        (unreachable))
      (drop)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))
      (return))
    (unreachable))
  (func $deep (param $d i32) (param $n i32)
    (if (local.get $d)
      (then (call $deep (i32.sub (local.get $d) (i32.const 1))
                        (local.get $n)))
      (else (call $garbage (local.get $n)))))
  (func (export "frames") (param $n i32)
    (call $deep (i32.const 8000) (local.get $n)))
)

(assert_return (invoke "nest"))
(assert_return (invoke "closed" (i32.const 200)))
(assert_return (invoke "clauses" (i32.const 1000)))
(assert_return (invoke "again" (i32.const 2000)))
(assert_return (invoke "frames" (i32.const 600)))
