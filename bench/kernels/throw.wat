;; throw (M10, design §10.1): throw/catch and throw/catch_ref loops.
;; Hand-written, since C has no Wasm exceptions: assembled with
;;   wasm-tools parse throw.wat -o throw.wasm
;; and throw.c computes the same checksum natively (native.c), without
;; exceptions. Each round i of run(n) throws twice:
;;   - $odd throws $e (i32) when i is odd, one frame below a try_table
;;     whose catch $e lands the payload; even i returns normally, so
;;     half the rounds take the landing and half fall through;
;;   - $deep recurses 3 calls and throws $f (i32 i32) from 4 frames
;;     down, to a catch_ref $f, which makes the exception object; every
;;     16th round rethrows it with throw_ref to an outer catch $f, the
;;     rest drop it, so the heap collects them.
;; Each landing mixes its payload into the checksum.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (tag $e (param i32))
  (tag $f (param i32 i32))

  (func $odd (param $x i32) (result i32)
    (if (i32.and (local.get $x) (i32.const 1))
      (then (throw $e (i32.mul (local.get $x) (i32.const 3)))))
    (local.get $x))

  (func $deep (param $x i32) (param $d i32) (result i32)
    (if (i32.eqz (local.get $d))
      (then (throw $f (local.get $x) (i32.const 7))))
    (i32.add (call $deep (local.get $x)
                         (i32.sub (local.get $d) (i32.const 1)))
             (i32.const 1)))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $acc i32) (local $a i32) (local $b i32)
    (local $ex exnref)
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $round
        ;; throw/catch through one frame, or no throw
        (block $h (result i32)
          (try_table (result i32) (catch $e $h)
            (call $odd (local.get $i))))
        (local.set $a)
        (local.set $acc (i32.add (i32.mul (local.get $acc) (i32.const 31))
                                 (local.get $a)))

        ;; throw/catch_ref through four frames, sometimes rethrown
        (block $outer (result i32 i32)
          (try_table (result i32 i32) (catch $f $outer)
            (block $h2 (result i32 i32 exnref)
              (try_table (catch_ref $f $h2)
                (drop (call $deep (local.get $i) (i32.const 3))))
              unreachable)
            (local.set $ex)
            (if (i32.eqz (i32.and (local.get $i) (i32.const 15)))
              (then (throw_ref (local.get $ex))))))
        (local.set $b)
        (local.set $a)
        (local.set $acc (i32.add (i32.mul (local.get $acc) (i32.const 31))
                                 (i32.xor (local.get $a) (local.get $b))))

        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br_if $round (i32.lt_s (local.get $i) (local.get $n)))))
    (local.get $acc)))
