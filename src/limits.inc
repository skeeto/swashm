// limits.inc: implementation limits (§14), each overridable with -D
//
// Structural limits: exceeding one is SWASHM_LIMIT at load. They follow
// the JS API's limits unless noted. Runtime defaults: what a zero field
// of swashm_Config or swashm_ExecConfig means.
//
// This is free and unencumbered software released into the public domain.

// Structural limits

#ifndef SWASHM_MAXMODULE
#  define SWASHM_MAXMODULE    1073741824    // module bytes; offsets fit in i32
#endif
#ifndef SWASHM_MAXTYPES
#  define SWASHM_MAXTYPES     1000000       // types; also rec groups, and
#endif                                      //   types per group
#ifndef SWASHM_MAXSUBDEPTH
#  define SWASHM_MAXSUBDEPTH  63            // subtype depth: bounds the display
#endif
#ifndef SWASHM_MAXFUNCS
#  define SWASHM_MAXFUNCS     1000000       // functions, imports included
#endif
#ifndef SWASHM_MAXIMPORTS
#  define SWASHM_MAXIMPORTS   1000000
#endif
#ifndef SWASHM_MAXEXPORTS
#  define SWASHM_MAXEXPORTS   1000000
#endif
#ifndef SWASHM_MAXGLOBALS
#  define SWASHM_MAXGLOBALS   1000000
#endif
#ifndef SWASHM_MAXTAGS
#  define SWASHM_MAXTAGS      1000000
#endif
#ifndef SWASHM_MAXDATAS
#  define SWASHM_MAXDATAS     100000        // data segments
#endif
#ifndef SWASHM_MAXELEMS
#  define SWASHM_MAXELEMS     10000000      // element segments: swashm's
#endif                                      //   choice, the JS API names
                                            //   none (§16)
#ifndef SWASHM_MAXSEGITEMS
#  define SWASHM_MAXSEGITEMS  10000000      // items per element segment
#endif
#ifndef SWASHM_MAXTABLES
#  define SWASHM_MAXTABLES    100000
#endif
#ifndef SWASHM_MAXMEMORIES
#  define SWASHM_MAXMEMORIES  100
#endif
#ifndef SWASHM_MAXPAGES32
#  define SWASHM_MAXPAGES32   65536         // i32 memory pages, min and
#endif                                      //   max: the spec
#ifndef SWASHM_MAXPAGES64
#  define SWASHM_MAXPAGES64   (1ull<<48)    // i64 memory pages: as
#endif                                      //   memory64.wast needs, beyond
                                            //   the JS API's 2^37 - 1
#ifndef SWASHM_MAXPARAMS
#  define SWASHM_MAXPARAMS    1000          // per function or block type; at
#endif                                      //   most 1023 (EXN_BLOCK)
#ifndef SWASHM_MAXRESULTS
#  define SWASHM_MAXRESULTS   1000          // likewise; at most 1024
#endif                                      //   (PAT_SLOTS)
#ifndef SWASHM_MAXBODY
#  define SWASHM_MAXBODY      7654321       // function body bytes
#endif
#ifndef SWASHM_MAXLOCALS
#  define SWASHM_MAXLOCALS    50000         // locals including parameters
#endif                                      //   (LIMIT); 2^32 or more is
                                            //   MALFORMED
#ifndef SWASHM_MAXFRAME
#  define SWASHM_MAXFRAME     65535         // slots per frame, v128
#endif                                      //   counted twice: operands
                                            //   are u16
#ifndef SWASHM_MAXFIELDS
#  define SWASHM_MAXFIELDS    10000         // struct fields, array.new_fixed
#endif                                      //   operands

// Runtime defaults (§14)

#ifndef SWASHM_DEFMEMPAGES
#  if __SIZEOF_POINTER__ == 4
#    define SWASHM_DEFMEMPAGES  16384       // 1 GiB on 32-bit hosts
#  else
#    define SWASHM_DEFMEMPAGES  262144      // 16 GiB; i32 memories stop
                                            //   at 65536
#  endif
#endif
#ifndef SWASHM_DEFTABLEELEMS
#  define SWASHM_DEFTABLEELEMS  10000000
#endif
#ifndef SWASHM_DEFREENTRY
#  define SWASHM_DEFREENTRY     32          // run() activations, the outermost
#endif                                      //   counted
#ifndef SWASHM_DEFSTACK
#  define SWASHM_DEFSTACK       (1<<20)     // value stack bytes
#endif
#ifndef SWASHM_DEFFRAMES
#  define SWASHM_DEFFRAMES      16384       // frame records
#endif
#ifndef SWASHM_DEFSLICE
#  define SWASHM_DEFSLICE       (1<<20)     // fuel per refill: interrupt
                                            //   latency
#endif

static_assert(SWASHM_MAXTYPES < 1<<20, "ValType holds a 20-bit index");
static_assert(SWASHM_MAXFRAME <= 65535, "slot operands are u16");
// A frame holds as many scalar locals as the limit allows. v128 locals
// take two slots, so xbegin still checks each function's frame.
static_assert(SWASHM_MAXLOCALS <= SWASHM_MAXFRAME, "scalar locals fit a frame");
