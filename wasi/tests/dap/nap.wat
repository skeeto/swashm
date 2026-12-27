;; nap.wat: a program that sleeps for 50 ms, for wasi-unit and --dap. It
;; exits with poll_oneoff's errno plus the number of events, so with 1
(module
  (import "wasi_snapshot_preview1" "poll_oneoff"
    (func $poll (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)
  (data (i32.const 16) "\01")                ;; the monotonic clock
  (data (i32.const 24) "\80\f0\fa\02")       ;; 50,000,000 ns from now

  (func $_start (export "_start")
    (call $exit
      (i32.add (call $poll (i32.const 0) (i32.const 48) (i32.const 1)
                           (i32.const 80))
               (i32.load (i32.const 80))))))
