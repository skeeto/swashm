;; refill.wast: throws after collections that nobody paid for
;;
;; runner: --level 3.0 --steps 2
;; runner digests: test
;;
;; A collection empties the blocks without a live exception, so the next
;; throw has to fill one with free cells again: for the smallest size,
;; 1,024 steps in a throw of 9 units. The program's own collections have
;; paid for as much. One that the test build's swashm.collect forces, as
;; here, charges nobody, and nor does one that the host's own exceptions
;; bring (regionrefill in unit_region.inc has those). So the test runner
;; allows for what they leave to do apart from the 2 steps a unit
;; (swashm_test.h's refill, §9.5).
;;
;; This is free and unencumbered software released into the public domain.

(module
  (import "swashm" "collect" (func $collect))
  (tag $e)
  (func (export "throws") (param $n i32)
    (loop $l
      (call $collect)
      (block $h (result exnref)
        (try_table (catch_all_ref $h) (throw $e))
        (unreachable))
      (drop)
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
)

(assert_return (invoke "throws" (i32.const 1)))
(assert_return (invoke "throws" (i32.const 200)))
