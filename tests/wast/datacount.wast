;; datacount.wast: the runner's data count retry (spectest.cpp: adddatacount)
;;
;; wast2json encodes a module with no data segments whose code uses a
;; data index without the data count section, so its bytes are
;; malformed. The runner loads such an assert_invalid module again with
;; the section, as the reference encoder writes it, and must then see
;; the validation error (memory_init.wast:190 and :227).
;;
;; This is free and unencumbered software released into the public domain.

(assert_invalid
  (module
    (func (data.drop 0)))
  "unknown data segment")

(assert_invalid
  (module
    (func
      (memory.init 0 (i32.const 0) (i32.const 0) (i32.const 0))))
  "unknown memory 0")

(assert_invalid
  (module
    (memory 1)
    (func (data.drop 0)))
  "unknown data segment")

;; Without the retry, the same bytes stay malformed.
(assert_malformed
  (module binary
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"                ;; type section: [] -> []
    "\03\02\01\00"                      ;; function section
    "\0a\07\01\05\00\fc\09\00\0b"       ;; code: data.drop 0
  )
  "data count section required")

;; With the section, a valid module still loads.
(module
  (memory 1)
  (data "\37")
  (func (data.drop 0)))
