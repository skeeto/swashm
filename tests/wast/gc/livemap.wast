;; livemap.wast: what a waiting frame keeps alive, dropped after its call
;;
;; runner: --level 3.0
;;
;; A frame keeps the references on its stack alive while a call runs,
;; those too that it only drops once the call is over, by the map at the
;; call's return cell (§11.8). In optimized code a drop emits nothing,
;; nor does the local.get of a reference that may come after it, so the
;; next instruction could start at that cell, or be fused into one there,
;; with as many references on the stack as the call had, but not the same
;; ones. Were its map to take the place of the call's, a collection during
;; the call would free what was dropped, in optimized code alone, and so
;; cost less, and move every later collection. In "retype" plain code is
;; the one that emits nothing, for a cast that can't fail, by which a
;; reference that isn't traced becomes one that is; debug code has its
;; probes in between. So such maps stay apart (xlat_exn.cpp's xrefsame,
;; which xrefsplit and xrefclash ask).
;;
;; Results are the same either way, so what fails here is a digest, whose
;; fuel then differs between plain and optimized code
;; (wast-gc-livemap-digest-plain). The object is as large as a hundred of
;; the garbage arrays, so that whether it lives changes when the heap is
;; collected, and what that costs.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $bytes (array (mut i8)))
  (type $s (struct (field (ref null $bytes))))

  (func $big (result (ref $bytes))
    (array.new_default $bytes (i32.const 100000)))

  (func $garbage
    (local $n i32)
    (local.set $n (i32.const 1000))
    (loop $l
      (drop (array.new_default $bytes (i32.const 1000)))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))
  (func $garbage1 (result i32)
    (call $garbage) (i32.const 1))

  ;; the next instruction, an allocation, starts at the return cell
  (func (export "split") (result i32)
    (local $null (ref null $bytes))
    (call $big)
    (call $garbage)
    drop
    (local.get $null)
    (struct.new_default $s)
    drop drop
    (i32.const 1))

  ;; so does a call
  (func (export "call") (result i32)
    (local $null (ref null $bytes))
    (call $big)
    (call $garbage)
    drop
    (local.get $null)
    (call $garbage)
    drop
    (i32.const 1))

  ;; a compare that fuses with a br_if
  (func (export "cmp") (result i32)
    (local $null (ref null $bytes)) (local $i i32)
    (block $b
      (call $big)
      (call $garbage)
      drop
      (local.get $null)
      (br_if $b (i32.eq (local.get $i) (local.get $i)))
      (unreachable))
    (i32.const 1))

  ;; a compare, i32.eqz and br_if
  (func (export "eqz") (result i32)
    (local $null (ref null $bytes)) (local $i i32)
    (block $b
      (call $big)
      (call $garbage)
      drop
      (local.get $null)
      (br_if $b (i32.eqz (i32.ne (local.get $i) (local.get $i))))
      (unreachable))
    (i32.const 1))

  ;; a counter's step, tee'd, and br_if
  (func (export "step") (result i32)
    (local $null (ref null $bytes)) (local $i i32)
    (block $b
      (call $big)
      (call $garbage)
      drop
      (local.get $null)
      (br_if $b (local.tee $i (i32.add (local.get $i) (i32.const 1))))
      (unreachable))
    (local.get $i))

  ;; a copy and br
  (func (export "copy") (result i32)
    (local $null (ref null $bytes)) (local $i i32)
    (block $b
      (call $big)
      (call $garbage1)
      (local.set $i)
      drop
      (local.get $null)
      (br $b))
    (local.get $i))

  ;; an i31ref isn't traced, and as an anyref it is
  (func (export "retype") (result i32)
    (ref.i31 (i32.const 1))
    (call $big)
    (call $garbage)
    drop
    (ref.cast anyref)
    (struct.new_default $s)
    drop
    (i31.get_u (ref.cast (ref i31)))))

(assert_return (invoke "split") (i32.const 1))
(assert_return (invoke "call") (i32.const 1))
(assert_return (invoke "cmp") (i32.const 1))
(assert_return (invoke "eqz") (i32.const 1))
(assert_return (invoke "step") (i32.const 1))
(assert_return (invoke "copy") (i32.const 1))
(assert_return (invoke "retype") (i32.const 1))
