;; names.wat: names the listing must show safely (a newline, 300 bytes)
;; and a function whose last instructions never run, exported as ""
(module
  (func $tail (@name "bad\nname") (result i32)
    i32.const 1
    return
    i32.const 2
    drop
    i32.const 3)
  (func $long (@name "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx")
    nop)
  (export "" (func $long))
  (func (export "_start")
    (drop (call $tail))
    (call $long)))
