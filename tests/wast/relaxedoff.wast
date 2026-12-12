;; relaxedoff.wast: relaxed SIMD's opcodes with its bit clear (§5.6, §11)
;;
;; At level 2.0 (SWASHM_F_V2) the 0xFD opcodes 256-275 are 2.0's: none,
;; so each is malformed, "illegal opcode", as the 2.0 reference reads it,
;; as for any other code with no row. relaxed.wast has the
;; same modules under 3.0, where they decode and fail validation instead.
;;
;; This is free and unencumbered software released into the public domain.

(assert_malformed
  (module binary  ;; 0xFD 256
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\80\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 257
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\81\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 260
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\84\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 261
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\85\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 264
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\88\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 265
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\89\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 268
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\8c\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 269
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\8d\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 272
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\90\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 273
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\91\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 274
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\92\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 275
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\93\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 276
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\94\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 32767
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\08\01\06\00\fd\ff\ff\01\0b")
  "illegal opcode")
