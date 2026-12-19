;; spin.wat: forever, until the fuel runs out
(module
  (memory (export "memory") 1)
  (func (export "_start") (loop $l (br $l))))
