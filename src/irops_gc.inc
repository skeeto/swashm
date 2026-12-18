// irops_gc.inc: IR ops for GC (M11, §11.8)
//
// Rows IR(NAME, FORMAT, WIDTH, FLAGS); irops.inc explains the columns
// and the names. Included last, after irops_exn.inc, so that no earlier
// op renumbers; IR_GCFIRST (defs.cpp) is the first row, and the acc
// variants of irops_gcacc.inc follow the last. Owner: M11 interp (the
// rows from M11's contract), handlers in h_gc.inc.
//
// A reference word w names the object at x->gc.top - w (§11.8): every
// access first checks the word against the cage with one unsigned
// compare, (u64)w - fe <= x->gc.ext - fe, fe the end of what it reads
// or writes in the object (a struct field's offset plus its size,
// which the IR carries; 8, the header, for an array), which also fails
// for null (w == 0); the cold path traps NULLSTRUCT or NULLARRAY for
// null and INTERNAL for any other word. An array element is then
// checked against the header's length (ARRAY) and against the cage: 8 +
// (i + 1) x the element size must not pass w. Layouts are immediates
// (field ends, a struct's bytes, an element size's log2, a cast's depth
// and final bit): module constants, so the IR is store-independent; the
// verifier checks each against the module's type. Type records come
// from the instance (inst->gcrecs[type index]) and the store's table
// (x->gc.tab), a header's record always masked (x->gc.tabmask).
//
// Allocating ops are CHARGES: each takes the object's bytes / 32 with
// its charge (§6.6), plus x->debt on a cold path when it is nonzero,
// bumps x->gc.ext when the object fits below x->gc.limit, and
// otherwise leaves through run()'s collecting exit to gcalloc (gc.cpp),
// then reruns. Its size needs no table load: an immediate. A reference
// operand is read from its slot after the allocation, which may have
// moved it (the map at the op's start names it). No allocating op has
// acc variants.
//   STRUCTNEW      b: r.d the base of the field values, in their home
//                  slots like call arguments, and the result's slot;
//                  cell 2 w.lo the type (X1), w.hi the object's bytes
//                  (DefType.size). The verifier's base is the struct's
//                  field slots, at least 1. The generic form walks the
//                  record's field list;
//   STRUCTNEW4     every field 4 bytes (i32, f32, any-hierarchy words),
//   STRUCTNEW8     or every field 8 bytes (i64, f64, funcref, extern,
//                  exnref): field i at 8 + 4i or 8 + 8i from slot base + i
//   STRUCTNEWD     ri.d the result, ri.i the type (X1): struct.new_default
//   ARRAYNEW       r.d the result, r.a the initial value, r.b the length,
//   ARRAYNEWV      r.c the element size's log2; cell 2 w.lo the type
//                  (X1); V: a v128 element
//   ARRAYNEWD      as ARRAYNEW, r.a 0: array.new_default
//   ARRAYNEWFIXED  as STRUCTNEW, w.hi the count n, r.a the element
//                  size's log2: the base span is n x the element's
//                  slots, at least 1
//   ARRAYNEWDATA   r.a the source offset, r.b the length, r.c the log2;
//   ARRAYNEWELEM   cell 2 w.lo the type (X1), w.hi the data or element
//                  segment (X2). MEMORY or TABLE when the source range is
//                  out of bounds, checked before the size and before the
//                  collecting exit
// Accesses: STRUCT ops take DAI/SAI, ri.d the value, ri.a the reference,
// ri.i the field's end in the object (its offset plus its size, at
// most GC_MAXSTRUCT); ARRAY ops r.d the value, r.a the array, r.b the
// index. 32 serves i32, f32 and any-hierarchy words (4 bytes,
// zero-extended), 64 i64, f64, funcref and exnref, REF stores an
// any-hierarchy word and EXT an extern-hierarchy word (8 bytes): REF and
// EXT are M12's write barrier sites, so no other op stores a traced word
// into an object but the bulk ones (ARRAYFILL, ARRAYCOPY,
// ARRAYINITELEM). STRUCTGET32, STRUCTGET64, ARRAYGET32 and ARRAYGET64
// are ACCPUT (irops_gcacc.inc has their variants).
// Bulk ops carry their static array type (X1; ARRAYCOPY the
// destination's, ARRAYINIT* with the segment as X2): the element size
// and kind come from it, never from an object's header, and every range
// is checked with the one size that moves the bytes.
// Casts (CK_* classes, defs.cpp): REFTEST and REFCAST take an abstract
// class in ri.i (CK_* | CK_NULL); the T forms (format CAST) a module
// type index in ri.i (X1TYPE) and cell 2 w.lo the target's depth |
// GC_CASTFINAL, TN admitting null. A function type's record offset is
// 0, which sends the T forms to the funcref test (canonsub on
// inst->types). REFCAST writes the word to ri.d or traps CAST. The
// BRCAST format's r.a is the reference, r.b the class (abstract) or
// CK_NULL alone (T), r.c the fall cost, cell 2 w.lo the type (X1, T
// forms only, else 0) and w.hi the depth | GC_CASTFINAL (T forms, else
// 0), cell 3 the branch; F branches on failure. A br_on_cast with
// values to move is REFTEST into a scratch slot, then BRCM (taken) or
// BRNULL (the fail form).
// M12's barrier forms for containers (§11.8): GLOBALSETREF and
// TABLESETREF are GLOBALSET and TABLESET (format DX, as irops_ref.inc's)
// for a global or table whose type vtbarrier accepts, in a GC module:
// the store, then gcremember when the word is young (gcisyoung). Other
// globals and tables keep the 2.0 rows, so non-GC code never pays.
//
// This is free and unencumbered software released into the public domain.
//  name           format width flags
IR(STRUCTNEW,     NEWS,  1, CHARGES|X1TYPE)
IR(STRUCTNEW4,    NEWS,  1, CHARGES|X1TYPE)
IR(STRUCTNEW8,    NEWS,  1, CHARGES|X1TYPE)
IR(STRUCTNEWD,    DI,    1, PRODUCES|CHARGES|X1TYPE)
IR(ARRAYNEW,      ANEW,  1, PRODUCES|CHARGES|X1TYPE)
IR(ARRAYNEWV,     ANEW,  2, PRODUCES|CHARGES|X1TYPE)
IR(ARRAYNEWD,     ANEW,  1, PRODUCES|CHARGES|X1TYPE)
IR(ARRAYNEWFIXED, NEWS,  1, CHARGES|X1TYPE)
IR(ARRAYNEWDATA,  ANEW,  1, PRODUCES|CHARGES|TRAPS|X1TYPE|X2DATA)
IR(ARRAYNEWELEM,  ANEW,  1, PRODUCES|CHARGES|TRAPS|X1TYPE|X2ELEM)
IR(STRUCTGET32,   DAI,   1, PRODUCES|TRAPS|ACCPUT)
IR(STRUCTGET64,   DAI,   1, PRODUCES|TRAPS|ACCPUT)
IR(STRUCTGET8S,   DAI,   1, PRODUCES|TRAPS)
IR(STRUCTGET8U,   DAI,   1, PRODUCES|TRAPS)
IR(STRUCTGET16S,  DAI,   1, PRODUCES|TRAPS)
IR(STRUCTGET16U,  DAI,   1, PRODUCES|TRAPS)
IR(STRUCTGETV,    DAI,   2, PRODUCES|TRAPS)
IR(STRUCTSET8,    SAI,   1, TRAPS)
IR(STRUCTSET16,   SAI,   1, TRAPS)
IR(STRUCTSET32,   SAI,   1, TRAPS)
IR(STRUCTSET64,   SAI,   1, TRAPS)
IR(STRUCTSETV,    SAI,   2, TRAPS)
IR(STRUCTSETREF,  SAI,   1, TRAPS)
IR(STRUCTSETEXT,  SAI,   1, TRAPS)
IR(ARRAYGET32,    AX,    1, PRODUCES|TRAPS|ACCPUT)
IR(ARRAYGET64,    AX,    1, PRODUCES|TRAPS|ACCPUT)
IR(ARRAYGET8S,    AX,    1, PRODUCES|TRAPS)
IR(ARRAYGET8U,    AX,    1, PRODUCES|TRAPS)
IR(ARRAYGET16S,   AX,    1, PRODUCES|TRAPS)
IR(ARRAYGET16U,   AX,    1, PRODUCES|TRAPS)
IR(ARRAYGETV,     AX,    2, PRODUCES|TRAPS)
IR(ARRAYSET8,     AX,    1, TRAPS)
IR(ARRAYSET16,    AX,    1, TRAPS)
IR(ARRAYSET32,    AX,    1, TRAPS)
IR(ARRAYSET64,    AX,    1, TRAPS)
IR(ARRAYSETV,     AX,    2, TRAPS)
IR(ARRAYSETREF,   AX,    1, TRAPS)
IR(ARRAYSETEXT,   AX,    1, TRAPS)
IR(ARRAYLEN,      DA,    1, PRODUCES|TRAPS)
IR(ARRAYFILL,     AFILL, 1, CHARGES|TRAPS|X1TYPE)    // r.d value, r.a array, r.b i, r.c n
IR(ARRAYFILLV,    AFILL, 2, CHARGES|TRAPS|X1TYPE)
IR(ARRAYCOPY,     ACOPY, 1, CHARGES|TRAPS|X1TYPE)    // cell 2 w.hi: n's slot
IR(ARRAYINITDATA, BULK,  1, CHARGES|TRAPS|X1TYPE|X2DATA) // r.d array, r.a d, r.b s, r.c n
IR(ARRAYINITELEM, BULK,  1, CHARGES|TRAPS|X1TYPE|X2ELEM)
IR(REFI31,        DA,    1, PRODUCES)            // (u32)a << 1 | 1
IR(I31GETS,       DA,    1, PRODUCES|TRAPS)      // null: NULLI31
IR(I31GETU,       DA,    1, PRODUCES|TRAPS)
IR(REFEQ,         DAB,   1, PRODUCES)            // the words, as u64
IR(ANYCONVERT,    DA,    1, PRODUCES|CHARGES|TRAPS) // boxes a host word >= 2^32
IR(EXTCONVERT,    DA,    1, PRODUCES|TRAPS)      // unboxes a box
IR(REFTEST,       DAI,   1, PRODUCES|TRAPS)      // ri.i CK_* | CK_NULL
IR(REFTESTT,      CAST,  1, PRODUCES|TRAPS|X1TYPE)
IR(REFTESTTN,     CAST,  1, PRODUCES|TRAPS|X1TYPE)
IR(REFCAST,       DAI,   1, PRODUCES|TRAPS)
IR(REFCASTT,      CAST,  1, PRODUCES|TRAPS|X1TYPE)
IR(REFCASTTN,     CAST,  1, PRODUCES|TRAPS|X1TYPE)
IR(BRONCAST,      BRCAST, 1, BRANCH|CHARGES|TRAPS)
IR(BRONCASTF,     BRCAST, 1, BRANCH|CHARGES|TRAPS)
IR(BRONCASTT,     BRCAST, 1, BRANCH|CHARGES|TRAPS|X1TYPE)
IR(BRONCASTFT,    BRCAST, 1, BRANCH|CHARGES|TRAPS|X1TYPE)
IR(GLOBALSETREF,  DX,    1, X1GLOBAL)            // M12: ri.d value, ri.i global
IR(TABLESETREF,   DX,    1, TRAPS|X1TABLE)       // M12: ri.d value, ri.a index
