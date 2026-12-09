;; extconst.wast: extended constant expressions (§11.2)
;;
;; runner: --level 3.0
;;
;; i32 and i64 add, sub and mul in every constant expression, wrapping;
;; global.get of imported or earlier immutable globals in a global's
;; initializer, of every immutable global in a segment's offset or item,
;; and of imported globals only in a table initializer. The deep
;; expressions keep up to 200 values on the stack, beyond the validator's
;; 64 inline type codes, and the long one runs 1000 operations on two.
;; extconst2.wast has 2.0's verdicts for the same constructs.
;;
;; This is free and unencumbered software released into the public domain.

;; Wrapping arithmetic, and i32 results with clear upper bits
(module
  (global (export "add32") i32 (i32.add (i32.const 0x7fffffff) (i32.const 1)))
  (global (export "sub32") i32 (i32.sub (i32.const 0) (i32.const 1)))
  (global (export "mul32") i32
    (i32.mul (i32.const 0x10000) (i32.const 0x10000)))
  (global (export "mul32b") i32
    (i32.mul (i32.const 0x7fffffff) (i32.const 0x7fffffff)))
  (global (export "add64") i64
    (i64.add (i64.const 0x7fffffffffffffff) (i64.const 1)))
  (global (export "sub64") i64
    (i64.sub (i64.const 0x8000000000000000) (i64.const 1)))
  (global (export "mul64") i64
    (i64.mul (i64.const 0x100000000) (i64.const 0x100000000)))
  (global (export "mul64b") i64 (i64.mul (i64.const -1) (i64.const -1)))
  (global $neg i32 (i32.sub (i32.const 5) (i32.const 7)))
  (func (export "neg-extended") (result i64)
    (i64.extend_i32_u (global.get $neg)))
)
(assert_return (get "add32") (i32.const 0x80000000))
(assert_return (get "sub32") (i32.const -1))
(assert_return (get "mul32") (i32.const 0))
(assert_return (get "mul32b") (i32.const 1))
(assert_return (get "add64") (i64.const 0x8000000000000000))
(assert_return (get "sub64") (i64.const 0x7fffffffffffffff))
(assert_return (get "mul64") (i64.const 0))
(assert_return (get "mul64b") (i64.const 1))
(assert_return (invoke "neg-extended") (i64.const 0xfffffffe))

;; Chains of global.get through imported and own globals
(module
  (import "spectest" "global_i32" (global $i i32))
  (import "spectest" "global_i64" (global $j i64))
  (global $a i32 (i32.add (global.get $i) (i32.const 1)))
  (global $b i32 (i32.mul (global.get $a) (global.get $a)))
  (global $c i32 (i32.sub (global.get $b) (global.get $i)))
  (global $d i64 (i64.mul (global.get $j) (i64.const 0x100000001)))
  (global $e i64 (i64.sub (global.get $d) (global.get $d)))
  (global $v v128 (v128.const i32x4 1 2 3 4))
  (global $fr funcref (ref.func $fn))
  (global (export "a") i32 (global.get $a))
  (global (export "b") i32 (global.get $b))
  (global (export "c") i32 (global.get $c))
  (global (export "d") i64 (global.get $d))
  (global (export "e") i64 (global.get $e))
  (global (export "v") v128 (global.get $v))
  (global $fr2 funcref (global.get $fr))
  (table $t 2 funcref)
  (elem (table $t) (i32.const 1) funcref (global.get $fr2))
  (func $fn (result i32) (i32.const 42))
  (func (export "call") (param i32) (result i32)
    (call_indirect (result i32) (local.get 0)))
)
(assert_return (get "a") (i32.const 667))
(assert_return (get "b") (i32.const 444889))
(assert_return (get "c") (i32.const 444223))
(assert_return (get "d") (i64.const 2860448219802))
(assert_return (get "e") (i64.const 0))
(assert_return (get "v") (v128.const i32x4 1 2 3 4))
(assert_return (invoke "call" (i32.const 1)) (i32.const 42))
(assert_trap (invoke "call" (i32.const 0)) "uninitialized element")

;; Segment offsets
(module
  (global $base i32 (i32.const 8))
  (global $four i32 (i32.const 4))
  (global $off i32 (i32.add (global.get $base) (global.get $four)))
  (memory 1)
  (data (i32.add (global.get $off) (i32.const 4)) "\01\02\03\04")
  (data (i32.add (i32.const -1) (i32.const 2)) "\aa")
  (data (global.get $off) "\05")
  (table 8 funcref)
  (elem (i32.sub (global.get $base) (i32.const 3)) $f1 $f2)
  (elem (offset (i32.mul (global.get $four) (i32.const 0))) $f2)
  (func $f1 (result i32) (i32.const 1))
  (func $f2 (result i32) (i32.const 2))
  (func (export "load") (param i32) (result i32)
    (i32.load8_u (local.get 0)))
  (func (export "call") (param i32) (result i32)
    (call_indirect (result i32) (local.get 0)))
)
(assert_return (invoke "load" (i32.const 0)) (i32.const 0))
(assert_return (invoke "load" (i32.const 1)) (i32.const 0xaa))
(assert_return (invoke "load" (i32.const 12)) (i32.const 5))
(assert_return (invoke "load" (i32.const 16)) (i32.const 1))
(assert_return (invoke "load" (i32.const 19)) (i32.const 4))
(assert_return (invoke "call" (i32.const 0)) (i32.const 2))
(assert_return (invoke "call" (i32.const 5)) (i32.const 1))
(assert_return (invoke "call" (i32.const 6)) (i32.const 2))
(assert_trap (invoke "call" (i32.const 4)) "uninitialized element")

;; An offset that wraps past the end
(assert_trap
  (module
    (memory 1)
    (data (i32.mul (i32.const 0x8000) (i32.const 3)) "\00"))
  "out of bounds memory access")
(assert_trap
  (module
    (table 1 funcref)
    (func $f)
    (elem (i32.add (i32.const -1) (i32.const 0)) $f))
  "out of bounds table access")

;; Table initializers see the imported globals
(module
  (func $f (result i32) (i32.const 77))
  (global (export "gf") funcref (ref.func $f))
  (global (export "seven") i32 (i32.const 7))
)
(register "ext")
(module
  (import "ext" "gf" (global $gf funcref))
  (import "ext" "seven" (global $seven i32))
  (global $own i32 (i32.mul (global.get $seven) (global.get $seven)))
  (global (export "own") i32 (global.get $own))
  (table 3 funcref (global.get $gf))
  (table $u 2 funcref (ref.null func))
  (func (export "call") (param i32) (result i32)
    (call_indirect (result i32) (local.get 0)))
  (func (export "null") (param i32) (result i32)
    (ref.is_null (table.get $u (local.get 0))))
)
(assert_return (invoke "call" (i32.const 0)) (i32.const 77))
(assert_return (invoke "call" (i32.const 2)) (i32.const 77))
(assert_return (invoke "null" (i32.const 1)) (i32.const 1))
(assert_return (get "own") (i32.const 49))

;; Deep and long expressions (generated)
(module
  (global (export "deep32") i32
    i32.const 7919 i32.const 15838 i32.const 23757 i32.const 31676
    i32.const 39595 i32.const 47514 i32.const 55433 i32.const 63352
    i32.const 5735 i32.const 13654 i32.const 21573 i32.const 29492
    i32.const 37411 i32.const 45330 i32.const 53249 i32.const 61168
    i32.const 3551 i32.const 11470 i32.const 19389 i32.const 27308
    i32.const 35227 i32.const 43146 i32.const 51065 i32.const 58984
    i32.const 1367 i32.const 9286 i32.const 17205 i32.const 25124
    i32.const 33043 i32.const 40962 i32.const 48881 i32.const 56800
    i32.const 64719 i32.const 7102 i32.const 15021 i32.const 22940
    i32.const 30859 i32.const 38778 i32.const 46697 i32.const 54616
    i32.const 62535 i32.const 4918 i32.const 12837 i32.const 20756
    i32.const 28675 i32.const 36594 i32.const 44513 i32.const 52432
    i32.const 60351 i32.const 2734 i32.const 10653 i32.const 18572
    i32.const 26491 i32.const 34410 i32.const 42329 i32.const 50248
    i32.const 58167 i32.const 550 i32.const 8469 i32.const 16388
    i32.const 24307 i32.const 32226 i32.const 40145 i32.const 48064
    i32.const 55983 i32.const 63902 i32.const 6285 i32.const 14204
    i32.const 22123 i32.const 30042 i32.const 37961 i32.const 45880
    i32.const 53799 i32.const 61718 i32.const 4101 i32.const 12020
    i32.const 19939 i32.const 27858 i32.const 35777 i32.const 43696
    i32.const 51615 i32.const 59534 i32.const 1917 i32.const 9836
    i32.const 17755 i32.const 25674 i32.const 33593 i32.const 41512
    i32.const 49431 i32.const 57350 i32.const 65269 i32.const 7652
    i32.const 15571 i32.const 23490 i32.const 31409 i32.const 39328
    i32.const 47247 i32.const 55166 i32.const 63085 i32.const 5468
    i32.const 13387 i32.const 21306 i32.const 29225 i32.const 37144
    i32.const 45063 i32.const 52982 i32.const 60901 i32.const 3284
    i32.const 11203 i32.const 19122 i32.const 27041 i32.const 34960
    i32.const 42879 i32.const 50798 i32.const 58717 i32.const 1100
    i32.const 9019 i32.const 16938 i32.const 24857 i32.const 32776
    i32.const 40695 i32.const 48614 i32.const 56533 i32.const 64452
    i32.const 6835 i32.const 14754 i32.const 22673 i32.const 30592
    i32.const 38511 i32.const 46430 i32.const 54349 i32.const 62268
    i32.const 4651 i32.const 12570 i32.const 20489 i32.const 28408
    i32.const 36327 i32.const 44246 i32.const 52165 i32.const 60084
    i32.const 2467 i32.const 10386 i32.const 18305 i32.const 26224
    i32.const 34143 i32.const 42062 i32.const 49981 i32.const 57900
    i32.const 283 i32.const 8202 i32.const 16121 i32.const 24040
    i32.const 31959 i32.const 39878 i32.const 47797 i32.const 55716
    i32.const 63635 i32.const 6018 i32.const 13937 i32.const 21856
    i32.const 29775 i32.const 37694 i32.const 45613 i32.const 53532
    i32.const 61451 i32.const 3834 i32.const 11753 i32.const 19672
    i32.const 27591 i32.const 35510 i32.const 43429 i32.const 51348
    i32.const 59267 i32.const 1650 i32.const 9569 i32.const 17488
    i32.const 25407 i32.const 33326 i32.const 41245 i32.const 49164
    i32.const 57083 i32.const 65002 i32.const 7385 i32.const 15304
    i32.const 23223 i32.const 31142 i32.const 39061 i32.const 46980
    i32.const 54899 i32.const 62818 i32.const 5201 i32.const 13120
    i32.const 21039 i32.const 28958 i32.const 36877 i32.const 44796
    i32.const 52715 i32.const 60634 i32.const 3017 i32.const 10936 i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add
    i32.sub i32.mul i32.add i32.sub i32.mul i32.add i32.sub i32.mul i32.add)
  (global (export "deep64") i64
    i64.const -7046029254386353131 i64.const 4354685564936845354
    i64.const -2691343689449507777 i64.const 8709371129873690708
    i64.const 1663341875487337577 i64.const -5382687378899015554
    i64.const 6018027440424182931 i64.const -1028001813962170200
    i64.const -8074031068348523331 i64.const 3326683750974675154
    i64.const -3719345503411677977 i64.const 7681369315911520508
    i64.const 635340061525167377 i64.const -6410689192861185754
    i64.const 4990025626462012731 i64.const -2056003627924340400
    i64.const -9102032882310693531 i64.const 2298681937012504954
    i64.const -4747347317373848177 i64.const 6653367501949350308
    i64.const -392661752437002823 i64.const -7438691006823355954
    i64.const 3962023812499842531 i64.const -3084005441886510600
    i64.const 8316709377436687885 i64.const 1270680123050334754
    i64.const -5775349131336018377 i64.const 5625365687987180108
    i64.const -1420663566399173023 i64.const -8466692820785526154
    i64.const 2934021998537672331 i64.const -4112007255848680800
    i64.const 7288707563474517685 i64.const 242678309088164554
    i64.const -6803350945298188577 i64.const 4597363874025009908
    i64.const -2448665380361343223 i64.const 8952049438961855262
    i64.const 1906020184575502131 i64.const -5140009069810851000
    i64.const 6260705749512347485 i64.const -785323504874005646
    i64.const -7831352759260358777 i64.const 3569362060062839708
    i64.const -3476667194323513423 i64.const 7924047624999685062
    i64.const 878018370613331931 i64.const -6168010883773021200
    i64.const 5232703935550177285 i64.const -1813325318836175846
    i64.const -8859354573222528977 i64.const 2541360246100669508
    i64.const -4504669008285683623 i64.const 6896045811037514862
    i64.const -149983443348838269 i64.const -7196012697735191400
    i64.const 4204702121588007085 i64.const -2841327132798346046
    i64.const 8559387686524852439 i64.const 1513358432138499308
    i64.const -5532670822247853823 i64.const 5868043997075344662
    i64.const -1177985257311008469 i64.const -8224014511697361600
    i64.const 3176700307625836885 i64.const -3869328946760516246
    i64.const 7531385872562682239 i64.const 485356618176329108
    i64.const -6560672636210024023 i64.const 4840042183113174462
    i64.const -2205987071273178669 i64.const 9194727748050019816
    i64.const 2148698493663666685 i64.const -4897330760722686446
    i64.const 6503384058600512039 i64.const -542645195785841092
    i64.const -7588674450172194223 i64.const 3812040369151004262
    i64.const -3233988885235348869 i64.const 8166725934087849616
    i64.const 1120696679701496485 i64.const -5925332574684856646
    i64.const 5475382244638341839 i64.const -1570647009748011292
    i64.const -8616676264134364423 i64.const 2784038555188834062
    i64.const -4261990699197519069 i64.const 7138724120125679416
    i64.const 92694865739326285 i64.const -6953334388647026846
    i64.const 4447380430676171639 i64.const -2598648823710181492
    i64.const 8802065995613016993 i64.const 1756036741226663862
    i64.const -5289992513159689269 i64.const 6110722306163509216
    i64.const -935306948222843915 i64.const -7981336202609197046
    i64.const 3419378616714001439 i64.const -3626650637672351692
    i64.const 7774064181650846793 i64.const 728034927264493662
    i64.const -6317994327121859469 i64.const 5082720492201339016
    i64.const -1963308762185014115 i64.const -9009338016571367246
    i64.const 2391376802751831239 i64.const -4654652451634521892
    i64.const 6746062367688676593 i64.const -299966886697676538
    i64.const -7345996141084029669 i64.const 4054718678239168816
    i64.const -2991310576147184315 i64.const 8409404243176014170
    i64.const 1363374988789661039 i64.const -5682654265596692092
    i64.const 5718060553726506393 i64.const -1327968700659846738
    i64.const -8373997955046199869 i64.const 3026716864276998616
    i64.const -4019312390109354515 i64.const 7381402429213843970
    i64.const 335373174827490839 i64.const -6710656079558862292
    i64.const 4690058739764336193 i64.const -2355970514622016938
    i64.const 9044744304701181547 i64.const 1998715050314828416
    i64.const -5047314204071524715 i64.const 6353400615251673770 i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub i64.mul i64.add i64.sub i64.mul i64.add i64.sub i64.mul
    i64.add i64.sub)
  (global (export "long32") i32
    i32.const 1 i32.const 3 i32.mul i32.const 0 i32.sub i32.const 3 i32.mul
    i32.const 1 i32.sub i32.const 3 i32.mul i32.const 2 i32.sub i32.const 3
    i32.mul i32.const 3 i32.sub i32.const 3 i32.mul i32.const 4 i32.sub
    i32.const 3 i32.mul i32.const 5 i32.sub i32.const 3 i32.mul i32.const 6
    i32.sub i32.const 3 i32.mul i32.const 7 i32.sub i32.const 3 i32.mul
    i32.const 8 i32.sub i32.const 3 i32.mul i32.const 9 i32.sub i32.const 3
    i32.mul i32.const 10 i32.sub i32.const 3 i32.mul i32.const 11 i32.sub
    i32.const 3 i32.mul i32.const 12 i32.sub i32.const 3 i32.mul
    i32.const 13 i32.sub i32.const 3 i32.mul i32.const 14 i32.sub
    i32.const 3 i32.mul i32.const 15 i32.sub i32.const 3 i32.mul
    i32.const 16 i32.sub i32.const 3 i32.mul i32.const 17 i32.sub
    i32.const 3 i32.mul i32.const 18 i32.sub i32.const 3 i32.mul
    i32.const 19 i32.sub i32.const 3 i32.mul i32.const 20 i32.sub
    i32.const 3 i32.mul i32.const 21 i32.sub i32.const 3 i32.mul
    i32.const 22 i32.sub i32.const 3 i32.mul i32.const 23 i32.sub
    i32.const 3 i32.mul i32.const 24 i32.sub i32.const 3 i32.mul
    i32.const 25 i32.sub i32.const 3 i32.mul i32.const 26 i32.sub
    i32.const 3 i32.mul i32.const 27 i32.sub i32.const 3 i32.mul
    i32.const 28 i32.sub i32.const 3 i32.mul i32.const 29 i32.sub
    i32.const 3 i32.mul i32.const 30 i32.sub i32.const 3 i32.mul
    i32.const 31 i32.sub i32.const 3 i32.mul i32.const 32 i32.sub
    i32.const 3 i32.mul i32.const 33 i32.sub i32.const 3 i32.mul
    i32.const 34 i32.sub i32.const 3 i32.mul i32.const 35 i32.sub
    i32.const 3 i32.mul i32.const 36 i32.sub i32.const 3 i32.mul
    i32.const 37 i32.sub i32.const 3 i32.mul i32.const 38 i32.sub
    i32.const 3 i32.mul i32.const 39 i32.sub i32.const 3 i32.mul
    i32.const 40 i32.sub i32.const 3 i32.mul i32.const 41 i32.sub
    i32.const 3 i32.mul i32.const 42 i32.sub i32.const 3 i32.mul
    i32.const 43 i32.sub i32.const 3 i32.mul i32.const 44 i32.sub
    i32.const 3 i32.mul i32.const 45 i32.sub i32.const 3 i32.mul
    i32.const 46 i32.sub i32.const 3 i32.mul i32.const 47 i32.sub
    i32.const 3 i32.mul i32.const 48 i32.sub i32.const 3 i32.mul
    i32.const 49 i32.sub i32.const 3 i32.mul i32.const 50 i32.sub
    i32.const 3 i32.mul i32.const 51 i32.sub i32.const 3 i32.mul
    i32.const 52 i32.sub i32.const 3 i32.mul i32.const 53 i32.sub
    i32.const 3 i32.mul i32.const 54 i32.sub i32.const 3 i32.mul
    i32.const 55 i32.sub i32.const 3 i32.mul i32.const 56 i32.sub
    i32.const 3 i32.mul i32.const 57 i32.sub i32.const 3 i32.mul
    i32.const 58 i32.sub i32.const 3 i32.mul i32.const 59 i32.sub
    i32.const 3 i32.mul i32.const 60 i32.sub i32.const 3 i32.mul
    i32.const 61 i32.sub i32.const 3 i32.mul i32.const 62 i32.sub
    i32.const 3 i32.mul i32.const 63 i32.sub i32.const 3 i32.mul
    i32.const 64 i32.sub i32.const 3 i32.mul i32.const 65 i32.sub
    i32.const 3 i32.mul i32.const 66 i32.sub i32.const 3 i32.mul
    i32.const 67 i32.sub i32.const 3 i32.mul i32.const 68 i32.sub
    i32.const 3 i32.mul i32.const 69 i32.sub i32.const 3 i32.mul
    i32.const 70 i32.sub i32.const 3 i32.mul i32.const 71 i32.sub
    i32.const 3 i32.mul i32.const 72 i32.sub i32.const 3 i32.mul
    i32.const 73 i32.sub i32.const 3 i32.mul i32.const 74 i32.sub
    i32.const 3 i32.mul i32.const 75 i32.sub i32.const 3 i32.mul
    i32.const 76 i32.sub i32.const 3 i32.mul i32.const 77 i32.sub
    i32.const 3 i32.mul i32.const 78 i32.sub i32.const 3 i32.mul
    i32.const 79 i32.sub i32.const 3 i32.mul i32.const 80 i32.sub
    i32.const 3 i32.mul i32.const 81 i32.sub i32.const 3 i32.mul
    i32.const 82 i32.sub i32.const 3 i32.mul i32.const 83 i32.sub
    i32.const 3 i32.mul i32.const 84 i32.sub i32.const 3 i32.mul
    i32.const 85 i32.sub i32.const 3 i32.mul i32.const 86 i32.sub
    i32.const 3 i32.mul i32.const 87 i32.sub i32.const 3 i32.mul
    i32.const 88 i32.sub i32.const 3 i32.mul i32.const 89 i32.sub
    i32.const 3 i32.mul i32.const 90 i32.sub i32.const 3 i32.mul
    i32.const 91 i32.sub i32.const 3 i32.mul i32.const 92 i32.sub
    i32.const 3 i32.mul i32.const 93 i32.sub i32.const 3 i32.mul
    i32.const 94 i32.sub i32.const 3 i32.mul i32.const 95 i32.sub
    i32.const 3 i32.mul i32.const 96 i32.sub i32.const 3 i32.mul
    i32.const 97 i32.sub i32.const 3 i32.mul i32.const 98 i32.sub
    i32.const 3 i32.mul i32.const 99 i32.sub i32.const 3 i32.mul
    i32.const 100 i32.sub i32.const 3 i32.mul i32.const 101 i32.sub
    i32.const 3 i32.mul i32.const 102 i32.sub i32.const 3 i32.mul
    i32.const 103 i32.sub i32.const 3 i32.mul i32.const 104 i32.sub
    i32.const 3 i32.mul i32.const 105 i32.sub i32.const 3 i32.mul
    i32.const 106 i32.sub i32.const 3 i32.mul i32.const 107 i32.sub
    i32.const 3 i32.mul i32.const 108 i32.sub i32.const 3 i32.mul
    i32.const 109 i32.sub i32.const 3 i32.mul i32.const 110 i32.sub
    i32.const 3 i32.mul i32.const 111 i32.sub i32.const 3 i32.mul
    i32.const 112 i32.sub i32.const 3 i32.mul i32.const 113 i32.sub
    i32.const 3 i32.mul i32.const 114 i32.sub i32.const 3 i32.mul
    i32.const 115 i32.sub i32.const 3 i32.mul i32.const 116 i32.sub
    i32.const 3 i32.mul i32.const 117 i32.sub i32.const 3 i32.mul
    i32.const 118 i32.sub i32.const 3 i32.mul i32.const 119 i32.sub
    i32.const 3 i32.mul i32.const 120 i32.sub i32.const 3 i32.mul
    i32.const 121 i32.sub i32.const 3 i32.mul i32.const 122 i32.sub
    i32.const 3 i32.mul i32.const 123 i32.sub i32.const 3 i32.mul
    i32.const 124 i32.sub i32.const 3 i32.mul i32.const 125 i32.sub
    i32.const 3 i32.mul i32.const 126 i32.sub i32.const 3 i32.mul
    i32.const 127 i32.sub i32.const 3 i32.mul i32.const 128 i32.sub
    i32.const 3 i32.mul i32.const 129 i32.sub i32.const 3 i32.mul
    i32.const 130 i32.sub i32.const 3 i32.mul i32.const 131 i32.sub
    i32.const 3 i32.mul i32.const 132 i32.sub i32.const 3 i32.mul
    i32.const 133 i32.sub i32.const 3 i32.mul i32.const 134 i32.sub
    i32.const 3 i32.mul i32.const 135 i32.sub i32.const 3 i32.mul
    i32.const 136 i32.sub i32.const 3 i32.mul i32.const 137 i32.sub
    i32.const 3 i32.mul i32.const 138 i32.sub i32.const 3 i32.mul
    i32.const 139 i32.sub i32.const 3 i32.mul i32.const 140 i32.sub
    i32.const 3 i32.mul i32.const 141 i32.sub i32.const 3 i32.mul
    i32.const 142 i32.sub i32.const 3 i32.mul i32.const 143 i32.sub
    i32.const 3 i32.mul i32.const 144 i32.sub i32.const 3 i32.mul
    i32.const 145 i32.sub i32.const 3 i32.mul i32.const 146 i32.sub
    i32.const 3 i32.mul i32.const 147 i32.sub i32.const 3 i32.mul
    i32.const 148 i32.sub i32.const 3 i32.mul i32.const 149 i32.sub
    i32.const 3 i32.mul i32.const 150 i32.sub i32.const 3 i32.mul
    i32.const 151 i32.sub i32.const 3 i32.mul i32.const 152 i32.sub
    i32.const 3 i32.mul i32.const 153 i32.sub i32.const 3 i32.mul
    i32.const 154 i32.sub i32.const 3 i32.mul i32.const 155 i32.sub
    i32.const 3 i32.mul i32.const 156 i32.sub i32.const 3 i32.mul
    i32.const 157 i32.sub i32.const 3 i32.mul i32.const 158 i32.sub
    i32.const 3 i32.mul i32.const 159 i32.sub i32.const 3 i32.mul
    i32.const 160 i32.sub i32.const 3 i32.mul i32.const 161 i32.sub
    i32.const 3 i32.mul i32.const 162 i32.sub i32.const 3 i32.mul
    i32.const 163 i32.sub i32.const 3 i32.mul i32.const 164 i32.sub
    i32.const 3 i32.mul i32.const 165 i32.sub i32.const 3 i32.mul
    i32.const 166 i32.sub i32.const 3 i32.mul i32.const 167 i32.sub
    i32.const 3 i32.mul i32.const 168 i32.sub i32.const 3 i32.mul
    i32.const 169 i32.sub i32.const 3 i32.mul i32.const 170 i32.sub
    i32.const 3 i32.mul i32.const 171 i32.sub i32.const 3 i32.mul
    i32.const 172 i32.sub i32.const 3 i32.mul i32.const 173 i32.sub
    i32.const 3 i32.mul i32.const 174 i32.sub i32.const 3 i32.mul
    i32.const 175 i32.sub i32.const 3 i32.mul i32.const 176 i32.sub
    i32.const 3 i32.mul i32.const 177 i32.sub i32.const 3 i32.mul
    i32.const 178 i32.sub i32.const 3 i32.mul i32.const 179 i32.sub
    i32.const 3 i32.mul i32.const 180 i32.sub i32.const 3 i32.mul
    i32.const 181 i32.sub i32.const 3 i32.mul i32.const 182 i32.sub
    i32.const 3 i32.mul i32.const 183 i32.sub i32.const 3 i32.mul
    i32.const 184 i32.sub i32.const 3 i32.mul i32.const 185 i32.sub
    i32.const 3 i32.mul i32.const 186 i32.sub i32.const 3 i32.mul
    i32.const 187 i32.sub i32.const 3 i32.mul i32.const 188 i32.sub
    i32.const 3 i32.mul i32.const 189 i32.sub i32.const 3 i32.mul
    i32.const 190 i32.sub i32.const 3 i32.mul i32.const 191 i32.sub
    i32.const 3 i32.mul i32.const 192 i32.sub i32.const 3 i32.mul
    i32.const 193 i32.sub i32.const 3 i32.mul i32.const 194 i32.sub
    i32.const 3 i32.mul i32.const 195 i32.sub i32.const 3 i32.mul
    i32.const 196 i32.sub i32.const 3 i32.mul i32.const 197 i32.sub
    i32.const 3 i32.mul i32.const 198 i32.sub i32.const 3 i32.mul
    i32.const 199 i32.sub i32.const 3 i32.mul i32.const 200 i32.sub
    i32.const 3 i32.mul i32.const 201 i32.sub i32.const 3 i32.mul
    i32.const 202 i32.sub i32.const 3 i32.mul i32.const 203 i32.sub
    i32.const 3 i32.mul i32.const 204 i32.sub i32.const 3 i32.mul
    i32.const 205 i32.sub i32.const 3 i32.mul i32.const 206 i32.sub
    i32.const 3 i32.mul i32.const 207 i32.sub i32.const 3 i32.mul
    i32.const 208 i32.sub i32.const 3 i32.mul i32.const 209 i32.sub
    i32.const 3 i32.mul i32.const 210 i32.sub i32.const 3 i32.mul
    i32.const 211 i32.sub i32.const 3 i32.mul i32.const 212 i32.sub
    i32.const 3 i32.mul i32.const 213 i32.sub i32.const 3 i32.mul
    i32.const 214 i32.sub i32.const 3 i32.mul i32.const 215 i32.sub
    i32.const 3 i32.mul i32.const 216 i32.sub i32.const 3 i32.mul
    i32.const 217 i32.sub i32.const 3 i32.mul i32.const 218 i32.sub
    i32.const 3 i32.mul i32.const 219 i32.sub i32.const 3 i32.mul
    i32.const 220 i32.sub i32.const 3 i32.mul i32.const 221 i32.sub
    i32.const 3 i32.mul i32.const 222 i32.sub i32.const 3 i32.mul
    i32.const 223 i32.sub i32.const 3 i32.mul i32.const 224 i32.sub
    i32.const 3 i32.mul i32.const 225 i32.sub i32.const 3 i32.mul
    i32.const 226 i32.sub i32.const 3 i32.mul i32.const 227 i32.sub
    i32.const 3 i32.mul i32.const 228 i32.sub i32.const 3 i32.mul
    i32.const 229 i32.sub i32.const 3 i32.mul i32.const 230 i32.sub
    i32.const 3 i32.mul i32.const 231 i32.sub i32.const 3 i32.mul
    i32.const 232 i32.sub i32.const 3 i32.mul i32.const 233 i32.sub
    i32.const 3 i32.mul i32.const 234 i32.sub i32.const 3 i32.mul
    i32.const 235 i32.sub i32.const 3 i32.mul i32.const 236 i32.sub
    i32.const 3 i32.mul i32.const 237 i32.sub i32.const 3 i32.mul
    i32.const 238 i32.sub i32.const 3 i32.mul i32.const 239 i32.sub
    i32.const 3 i32.mul i32.const 240 i32.sub i32.const 3 i32.mul
    i32.const 241 i32.sub i32.const 3 i32.mul i32.const 242 i32.sub
    i32.const 3 i32.mul i32.const 243 i32.sub i32.const 3 i32.mul
    i32.const 244 i32.sub i32.const 3 i32.mul i32.const 245 i32.sub
    i32.const 3 i32.mul i32.const 246 i32.sub i32.const 3 i32.mul
    i32.const 247 i32.sub i32.const 3 i32.mul i32.const 248 i32.sub
    i32.const 3 i32.mul i32.const 249 i32.sub)
)
(assert_return (get "deep32") (i32.const 876367299))
(assert_return (get "deep64") (i64.const -1712758464879650146))
(assert_return (get "long32") (i32.const -1418275444))

;; Typing
(assert_invalid (module (global i32 (i32.add (i32.const 1)))) "type mismatch")
(assert_invalid (module (global i32 i32.add)) "type mismatch")
(assert_invalid
  (module (global i32 (i32.add (i64.const 1) (i64.const 2))))
  "type mismatch")
(assert_invalid
  (module (global i64 (i32.add (i32.const 1) (i32.const 2))))
  "type mismatch")
(assert_invalid
  (module (global i64 (i64.mul (i32.const 1) (i64.const 2))))
  "type mismatch")
(assert_invalid
  (module (global i32 i32.const 1 i32.const 2 i32.add i32.const 3))
  "type mismatch")
(assert_invalid
  (module (global i64 i64.const 1 v128.const i64x2 0 0 i64.add))
  "type mismatch")
(assert_invalid
  (module (memory 1) (data (i64.add (i64.const 0) (i64.const 0)) ""))
  "type mismatch")
(assert_invalid                             ;; wast2json drops the extras
  (module binary
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"                  ;; type 0: [] -> []
    "\03\02\01\00"                        ;; function 0
    "\04\04\01\70\00\01"                  ;; table 0: funcref 1
    "\09\0e\01\04\41\00\0b\01"            ;; active, offset 0, one item:
    "\d2\00\41\01\41\01\6a\0b"            ;; ref.func 0 i32.const 1 ...
    "\0a\04\01\02\00\0b")
  "type mismatch")
;; Mismatches deep in the stack: an i64 under 100 i32s, and an i64 at
;; entry 65, both among the type codes kept beyond the inline ones
(assert_invalid
  (module (global i64
    i64.const 0
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add i32.add i32.add i32.add
    i32.add i32.add i32.add i32.add i32.add
    i64.add))
  "type mismatch")
(assert_invalid
  (module (global i32
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i32.const 1 i32.const 1 i32.const 1 i32.const 1 i32.const 1
    i64.const 1 i32.const 1 i32.add))
  "type mismatch")

;; Constness comes first, in order: an unknown global, a mutable one, or
;; an operator outside the three wins over any typing error
(assert_invalid
  (module (global i32 (i32.div_s (i32.const 1) (i32.const 1))))
  "constant expression required")
(assert_invalid
  (module (global i32 (i32.and (i32.const 1) (i32.const 1))))
  "constant expression required")
(assert_invalid
  (module (global f32 (f32.add (f32.const 1) (f32.const 2))))
  "constant expression required")
(assert_invalid
  (module (global i32 i32.add i32.const 1 i32.div_u))
  "constant expression required")
(assert_invalid
  (module (global i32 i32.add (global.get 5)))
  "unknown global 5")

;; Which globals each expression sees
(assert_invalid
  (module (global $a i32 (global.get $b)) (global $b i32 (i32.const 0)))
  "unknown global 1")
(assert_invalid
  (module (global $a i32 (i32.add (global.get $a) (i32.const 1))))
  "unknown global 0")
(assert_invalid
  (module
    (import "spectest" "global_i32" (global i32))
    (global i32 (global.get 1)))
  "unknown global 1")
(assert_invalid
  (module
    (global $m (mut i32) (i32.const 0))
    (global i32 (i32.add (global.get $m) (i32.const 0))))
  "constant expression required")
(assert_invalid
  (module
    (global $m (mut i32) (i32.const 0))
    (memory 1)
    (data (global.get $m) ""))
  "constant expression required")
(assert_invalid
  (module
    (global $m (mut i32) (i32.const 0))
    (table 1 funcref)
    (elem (i32.add (global.get $m) (i32.const 0))))
  "constant expression required")
(assert_invalid
  (module
    (global $g funcref (ref.null func))
    (table 1 funcref (global.get $g)))
  "unknown global 0")
(assert_invalid
  (module (memory 1) (data (global.get 0) ""))
  "unknown global 0")

;; A table initializer that fails to decode is the plain form's error,
;; at its 0x40: a zero byte missing, and an illegal opcode
(assert_malformed
  (module binary
    "\00asm" "\01\00\00\00"
    "\04\08\01"                             ;; table section, one table
    "\40\01\70\00\01\d0\70\0b")             ;; 40 01: no zero byte
  "malformed reference type")
(assert_malformed
  (module binary
    "\00asm" "\01\00\00\00"
    "\04\07\01"
    "\40\00\70\00\01\06\0b")                ;; 06: illegal opcode
  "malformed reference type")
