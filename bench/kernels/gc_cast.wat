;; gc_cast (M11, design §11.8's benchmarks): dispatch on casts. An array
;; of L anyref values, each a circle, rectangle, square (a final
;; subtype of rectangle), triangle (subtypes of an open $shape with an
;; id) or an i31, made from rng; n passes dispatch on each with a
;; br_on_cast chain, square before rectangle, the i31 last by ref.cast,
;; and mix a kind-specific result into the checksum. Hand-written;
;; gc_cast_lin.wat is its linear-memory twin, gc_cast.c its native
;; reference.
;;
;; This is free and unencumbered software released into the public domain.
(module
  (type $shape (sub (struct (field $id i32))))
  (type $circle (sub final $shape (struct (field $id i32) (field $r i32))))
  (type $rect (sub $shape (struct (field $id i32) (field $w i32)
                                  (field $h i32))))
  (type $square (sub final $rect (struct (field $id i32) (field $w i32)
                                         (field $h i32))))
  (type $tri (sub final $shape (struct (field $id i32) (field $a i32)
                                       (field $b i32) (field $c i32))))
  (type $vals (array (mut anyref)))
  (global $rng (mut i32) (i32.const 0x12345678))

  (func $rng (result i32)
    (local $x i32)
    (local.set $x (global.get $rng))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shl (local.get $x) (i32.const 13))))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shr_u (local.get $x) (i32.const 17))))
    (local.set $x (i32.xor (local.get $x)
                           (i32.shl (local.get $x) (i32.const 5))))
    (global.set $rng (local.get $x))
    (local.get $x))

  ;; Value i of kind k: 0 circle, 1 rectangle, 2 square, 3 triangle,
  ;; 4 i31, with rng's a, b (a for a square) and c, in that order.
  (func $make (param $i i32) (result anyref)
    (local $k i32) (local $a i32) (local $b i32) (local $c i32)
    (local.set $k (i32.rem_u (call $rng) (i32.const 5)))
    (local.set $a (i32.rem_u (call $rng) (i32.const 100)))
    (local.set $b (if (result i32) (i32.eq (local.get $k) (i32.const 2))
                    (then (local.get $a))
                    (else (i32.rem_u (call $rng) (i32.const 100)))))
    (local.set $c (i32.rem_u (call $rng) (i32.const 100)))
    (if (i32.eqz (local.get $k))
      (then (return (struct.new $circle (local.get $i) (local.get $a)))))
    (if (i32.eq (local.get $k) (i32.const 1))
      (then (return (struct.new $rect (local.get $i) (local.get $a)
                                      (local.get $b)))))
    (if (i32.eq (local.get $k) (i32.const 2))
      (then (return (struct.new $square (local.get $i) (local.get $a)
                                        (local.get $a)))))
    (if (i32.eq (local.get $k) (i32.const 3))
      (then (return (struct.new $tri (local.get $i) (local.get $a)
                                     (local.get $b) (local.get $c)))))
    (ref.i31 (local.get $a)))

  (func $dispatch (param $x anyref) (param $k i32) (result i32)
    (local $c (ref $circle)) (local $r (ref $rect)) (local $t (ref $tri))
    (block $done (result i32)
      (block $isc (result (ref $circle))
        (block $iss (result (ref $square))
          (block $isr (result (ref $rect))
            (block $ist (result (ref $tri))
              local.get $x
              br_on_cast $isc anyref (ref $circle)
              br_on_cast $iss anyref (ref $square)
              br_on_cast $isr anyref (ref $rect)
              br_on_cast $ist anyref (ref $tri)
              ref.cast (ref i31)
              i31.get_u
              local.get $k
              i32.xor
              br $done)
            local.set $t
            (i32.add (i32.add (i32.add (struct.get $tri $a (local.get $t))
                                       (struct.get $tri $b (local.get $t)))
                              (struct.get $tri $c (local.get $t)))
                     (struct.get $tri $id (local.get $t)))
            br $done)
          local.set $r
          (i32.add (i32.mul (struct.get $rect $w (local.get $r))
                            (struct.get $rect $h (local.get $r)))
                   (struct.get $rect $id (local.get $r)))
          br $done)
        local.set $r
        (i32.add (i32.mul (struct.get $rect $w (local.get $r))
                          (struct.get $rect $w (local.get $r)))
                 (struct.get $rect $id (local.get $r)))
        br $done)
      local.set $c
      (i32.add (i32.mul (i32.mul (struct.get $circle $r (local.get $c))
                                 (struct.get $circle $r (local.get $c)))
                        (i32.const 3))
               (struct.get $circle $id (local.get $c)))))

  (func (export "run") (param $n i32) (result i32)
    (local $i i32) (local $k i32) (local $acc i32) (local $vals (ref $vals))
    (local.set $vals (array.new_default $vals (i32.const 1024)))
    (loop $init
      (array.set $vals (local.get $vals) (local.get $i)
                 (call $make (local.get $i)))
      (br_if $init (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                    (i32.const 1)))
                             (i32.const 1024))))
    (block $done
      (br_if $done (i32.le_s (local.get $n) (i32.const 0)))
      (loop $pass
        (local.set $i (i32.const 0))
        (loop $each
          (local.set $acc
            (i32.add (i32.mul (local.get $acc) (i32.const 31))
                     (call $dispatch
                       (array.get $vals (local.get $vals) (local.get $i))
                       (local.get $k))))
          (br_if $each (i32.lt_s (local.tee $i (i32.add (local.get $i)
                                                        (i32.const 1)))
                                 (i32.const 1024))))
        (br_if $pass (i32.lt_s (local.tee $k (i32.add (local.get $k)
                                                      (i32.const 1)))
                               (local.get $n)))))
    (local.get $acc)))
