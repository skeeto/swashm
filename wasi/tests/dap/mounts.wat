;; mounts.wat: swashm-wasi --dap's test program for launch's mounts: it
;; writes each preopened directory's guest name, a line each
(module
  (import "wasi_snapshot_preview1" "fd_prestat_get"
    (func $get (param i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_prestat_dir_name"
    (func $name (param i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_write"
    (func $write (param i32 i32 i32 i32) (result i32)))
  (memory (export "memory") 1)
  (func $_start (export "_start") (local $fd i32) (local $len i32)
    i32.const 3
    local.set $fd
    block $done
      loop $next
        local.get $fd
        i32.const 0
        call $get
        br_if $done
        local.get $fd
        i32.const 64
        i32.const 4
        i32.load
        local.tee $len
        call $name
        br_if $done
        local.get $len
        i32.const 10
        i32.store8 offset=64
        i32.const 8
        i32.const 64
        i32.store
        i32.const 12
        local.get $len
        i32.const 1
        i32.add
        i32.store
        i32.const 1
        i32.const 8
        i32.const 1
        i32.const 16
        call $write
        drop
        local.get $fd
        i32.const 1
        i32.add
        local.set $fd
        br $next
      end
    end))
