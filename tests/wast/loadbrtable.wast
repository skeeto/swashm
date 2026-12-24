;; loadbrtable.wast: a byte load that indexes a br_table (§6.13)
;;
;; runner: --level 3.0
;;
;; The linker gives an I32LOAD8U followed by a BRTABLE indexed by its
;; result the LINKED op I32LOAD8UBRTABLE, which runs both, the table
;; from the loaded value; plain mode keeps the two, so every mode must
;; agree. Here: in-range and default edges, a load at an offset, a load
;; that traps before the table, the loaded value also carried to the
;; target, a loop back to the load, a br straight to the table from a
;; loop parameter (the jump runs the table's own handler, from its
;; slot), an i64 load wrapped first (linked, as the wrap emits nothing
;; but in plain mode), and a load from memory 1 (an M op, not linked).
;; The chunked modes stop at each charge, the table's included, and
;; resume from the value in its slot.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (memory $m0 1 1)
  (memory $m1 1 1)
  (data (memory $m0) (i32.const 0) "\00\01\02\03\ff")
  (data (memory $m1) (i32.const 0) "\02\00")

  (func (export "pick") (param i32) (result i32)
    (block (block (block
      (br_table 0 1 2 (i32.load8_u (local.get 0))))
      (return (i32.const 10)))
      (return (i32.const 11)))
    (i32.const 12))

  (func (export "offset") (param i32) (result i32)
    (block (block
      (br_table 0 1 (i32.load8_u offset=3 (local.get 0))))
      (return (i32.const 20)))
    (i32.const 21))

  (func (export "carry") (param i32) (result i32)
    (local i32)
    (block (result i32) (block (result i32)
      (local.tee 1 (i32.load8_u (local.get 0)))
      (br_table 0 1 (local.get 1)))
      (return (i32.add (i32.const 100))))
    (i32.add (i32.const 200)))

  ;; Sum the table's picks over bytes 0..n, the table at each iteration
  (func (export "loop") (param i32) (result i32)
    (local i32 i32)
    (loop $l
      (block $two (block $one (block $zero
        (br_table $zero $one $two (i32.load8_u (local.get 1))))
        (local.set 2 (i32.add (local.get 2) (i32.const 1)))
        (br $two))
        (local.set 2 (i32.add (local.get 2) (i32.const 10))))
      (local.set 1 (i32.add (local.get 1) (i32.const 1)))
      (br_if $l (i32.lt_u (local.get 1) (local.get 0))))
    (local.get 2))

  (func (export "wide") (param i32) (result i32)
    (block (block
      (br_table 0 1 (i32.wrap_i64 (i64.load8_u (local.get 0)))))
      (return (i32.const 30)))
    (i32.const 31))

  (func (export "mem1") (param i32) (result i32)
    (block (block (block
      (br_table 0 1 2 (i32.load8_u $m1 (local.get 0))))
      (return (i32.const 40)))
      (return (i32.const 41)))
    (i32.const 42))

  (func (export "poke") (param i32 i32)
    (i32.store8 (local.get 0) (local.get 1)))

  ;; Count the zero bytes from address n: the first load links, and
  ;; br $l lands on the BRTABLE itself, the next byte copied into the
  ;; loop parameter, its index slot
  (func (export "reloop") (param i32) (result i32)
    (local i32)
    (i32.load8_u (local.get 0))
    (loop $l (param i32)
      (block $stop (param i32)
        (block $go (param i32)
          (br_table $go $stop))
        (local.set 1 (i32.add (local.get 1) (i32.const 1)))
        (local.set 0 (i32.add (local.get 0) (i32.const 1)))
        (br $l (i32.load8_u (local.get 0)))))
    (local.get 1)))

(assert_return (invoke "pick" (i32.const 0)) (i32.const 10))
(assert_return (invoke "pick" (i32.const 1)) (i32.const 11))
(assert_return (invoke "pick" (i32.const 2)) (i32.const 12))
(assert_return (invoke "pick" (i32.const 3)) (i32.const 12))
(assert_return (invoke "pick" (i32.const 4)) (i32.const 12))
(assert_return (invoke "pick" (i32.const 65535)) (i32.const 10))
(assert_trap (invoke "pick" (i32.const 65536)) "out of bounds memory access")
(assert_trap (invoke "pick" (i32.const -1)) "out of bounds memory access")
(assert_return (invoke "offset" (i32.const 0)) (i32.const 21))
(assert_return (invoke "offset" (i32.const 1)) (i32.const 21))
(assert_return (invoke "offset" (i32.const 65532)) (i32.const 20))
(assert_trap (invoke "offset" (i32.const 65533)) "out of bounds memory access")
(assert_return (invoke "carry" (i32.const 0)) (i32.const 100))
(assert_return (invoke "carry" (i32.const 1)) (i32.const 201))
(assert_return (invoke "carry" (i32.const 4)) (i32.const 455))
(assert_return (invoke "loop" (i32.const 5)) (i32.const 11))
(assert_return (invoke "poke" (i32.const 3) (i32.const 0)))
(assert_return (invoke "pick" (i32.const 3)) (i32.const 10))
(assert_return (invoke "loop" (i32.const 5)) (i32.const 12))
(assert_return (invoke "reloop" (i32.const 1)) (i32.const 0))
(assert_return (invoke "reloop" (i32.const 0)) (i32.const 1))
(assert_return (invoke "poke" (i32.const 65532) (i32.const 1)))
(assert_return (invoke "reloop" (i32.const 65530)) (i32.const 2))
(assert_return (invoke "poke" (i32.const 65532) (i32.const 0)))
(assert_trap (invoke "reloop" (i32.const 65530)) "out of bounds memory access")
(assert_return (invoke "wide" (i32.const 0)) (i32.const 30))
(assert_return (invoke "wide" (i32.const 4)) (i32.const 31))
(assert_return (invoke "mem1" (i32.const 0)) (i32.const 42))
(assert_return (invoke "mem1" (i32.const 1)) (i32.const 40))
(assert_trap (invoke "mem1" (i32.const 65536)) "out of bounds memory access")
