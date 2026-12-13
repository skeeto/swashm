;; swashm-run-refs.wat: typed references for the swashm-run CTests
;; (tools/; M9): results and arguments of concrete and abstract
;; reference types. Converted by wasm-tools, which wat2wasm can't do.
;; This is free and unencumbered software released into the public domain.
(module
  (type $u (func (param i32) (result i32)))
  (type $t (func (result i32)))
  (func $k (type $t) (i32.const 7))
  (elem declare func $k)
  (func (export "nt") (result (ref $t)) (ref.func $k))
  (func (export "nn") (result (ref null $t)) (ref.null $t))
  (func (export "nf") (result (ref func)) (ref.func $k))
  (func (export "nofunc") (result nullfuncref) (ref.null nofunc))
  (func (export "callr") (param (ref null $t)) (result i32)
    (if (result i32) (ref.is_null (local.get 0))
      (then (i32.const -1))
      (else (call_ref $t (local.get 0)))))
  (func (export "nonnull") (param (ref $t)) (result i32)
    (call_ref $t (local.get 0)))
  (func (export "ext") (param (ref extern)) (result (ref extern))
    (local.get 0))
  (func (export "next") (param nullexternref) (result i32)
    (ref.is_null (local.get 0)))
)
