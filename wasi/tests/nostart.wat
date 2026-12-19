;; nostart.wat: a module with no _start, so not a command
(module
  (memory (export "memory") 1)
  (func (export "main")))
