#include "common.h"
__attribute__((noinline)) static i32 fib(i32 n) { return n < 2 ? n : fib(n-1) + fib(n-2); }
EXPORT u32 run(i32 n) { return (u32)fib(n); }
