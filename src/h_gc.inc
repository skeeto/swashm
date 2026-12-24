// h_gc.inc: GC handlers (M11, §11.8)
//
// Included by run() in interp.cpp, after h_exn.inc. Handlers use run()'s
// registers, its scratch variables and its macros only, and follow
// §7.7, as h_ctl.inc's do; what does not fit in a handler is a helper
// in interp.cpp (gcput and the rest, the bulk ops' gcxop). Owner: M11
// interp.
//
// The cage check (irops_gc.inc). A word w names the object at x->gc.top
// - w. A field ending at fe in it, of s bytes, is read or written only
// after u = w - fe passed u <= x->gc.ext - fe, one compare that also
// fails for null and for words too small to hold the field (fe <= ext,
// I13); the field is then at top - u - s. An array's header is checked
// with fe = GC_ARRAYHEADER, then the index against its length (ARRAY), then
// that the element lies inside the object as that length claims it,
// against w (INTERNAL: a forged header). The cold paths tell null
// (NULLSTRUCT, NULLARRAY) from a forged word (INTERNAL) by the slot.
// Words are read as u32, the any hierarchy's width (I12), and every
// field through interp.cpp's unaligned may_alias types, in host order.
//
// Allocation (GCALLOC). The object's bytes b come from the IR or the
// module's type, never from the heap: past x->gc.limit, run()'s
// collecting exit hands b to gcalloc and reruns the op; then the charge,
// b / 32, plus x->debt on a cold path that pays and clears it (the
// collection's work, §11.8), then the bump, the header and the fields,
// every slot read after the bump, and the word last (I11). The op is
// CHARGES: a refuel or a collection reruns it whole, nothing written.
// ARRAYNEWDATA and ARRAYNEWELEM check their source range first, so an
// out-of-range length traps as the spec says, never collects or OOMs.
//
// Bulk ops (ARRAYFILL, ARRAYCOPY, ARRAYINIT*) run out of line in
// interp.cpp's gcxop, from one shared block, as memx's do (h_mem.inc).
// Casts: the abstract ones call gctest, the concrete ones test a
// monomorphic hit inline (an object whose header names the target's
// record) and call gccast otherwise.
//
// M12's write barrier (§11.8) is in STRUCTSETREF, STRUCTSETEXT,
// ARRAYSETREF, ARRAYSETEXT and gcxop's reference kinds: no other op
// stores a traced word into an object. After the cage and bounds checks
// a set tests what is already in registers, the value young (its low
// bits, then above x->gc.old) and the object old (w <= old), and only
// then loads the slot's previous word p: the store, and if p is not
// young (a young p was logged when it arrived), the slot's word, top -
// its address (| GC_SBEXTERN for an extern slot), to gcbarrierslow, the
// one cold block that calls gcbarrier. So a value that is not young, or
// a young object, costs a load of old and two compares. GLOBALSETREF
// and TABLESETREF, the container forms, store, then remember the
// global or table when the word is young (gcremember). A struct's
// header is one word, GC_HEADER bytes, an array's GC_ARRAYHEADER, its
// length the second word; the box's word follows its header.
//
// This is free and unencumbered software released into the public domain.

// Every trap leaves through one block, gctrap, with its code in t0: one
// x->trap store for all of them (x's uses decide clang's registers).
#define GCTRAP(k)       do { t0 = (u64)(k); goto gctrap; } while (0)

// The checks (above), and where they leave what passed: GCSTRUCT(w)
// checks the field ending at ri.i in the object w names, GCFIELD(s) is
// then its s bytes; GCAT(w, i, s) checks element i of s bytes of the
// array w names, GCEP is then the element; GCHEAD(w) checks the array's
// header, GCLEN is then its length. Inline, t0 holds u (or the element)
// and t1 the index; 32-bit -O0 builds call interp.cpp's helpers instead
// (GCO0CALL), which leave a pointer in e, the header for GCHEAD. An
// array's length lies GCLENAT bytes below its elements.
#define GCLENAT                                                             \
    (GC_ARRAYHEADER - (i32)__builtin_offsetof(GcArrayHeader, len))
#if !GCO0CALL
#  define GCSTRUCT(w)                                                       \
    t0 = (u64)(u32)(w) - (u32)ip[1].ri.i;                                   \
    if (t0 > x->gc.ext - (u32)ip[1].ri.i) goto gcstructbad
#  define GCFIELD(s)    (x->gc.top - t0 - (s))
#  define GCHEAD(w)                                                         \
    t0 = (u64)(u32)(w) - GC_ARRAYHEADER;                                    \
    if (t0 > x->gc.ext - GC_ARRAYHEADER) goto gcarraybad
#  define GCLEN         (*(GcField32 *)(x->gc.top - t0 - GCLENAT))
#  define GCAT(w, i, s)                                                     \
    GCHEAD(w);                                                              \
    t1 = (u32)(i);                                                          \
    if (t1 >= GCLEN) GCTRAP(SWASHM_TRAP_ARRAY);                             \
    if ((t1 + 1)*(s) > t0) GCTRAP(SWASHM_TRAP_INTERNAL);                    \
    t0 = (uptr)(x->gc.top - t0 + t1*(s))    /* PUT takes t1 */
#  define GCEP          ((u8 *)(uptr)t0)
#else
#  define GCSTRUCT(w)                                                       \
    e = (Cell *)gcfieldend(x, (u32)(w), (u32)ip[1].ri.i);                   \
    if (!e) goto gcstructbad
#  define GCFIELD(s)    ((u8 *)e - (s))
#  define GCHEAD(w)                                                         \
    e = (Cell *)gcheadat(x, (u32)(w));                                      \
    if (!e) goto gcarraybad
#  define GCLEN         (*(GcField32 *)((u8 *)e + GC_ARRAYHEADER - GCLENAT))
#  define GCAT(w, i, s)                                                     \
    e = (Cell *)gcelemat(x, (u32)(w), (u32)(i), (s));                       \
    if ((uptr)e < 3) goto gcarrayfail
#  define GCEP          ((u8 *)e)
#endif

// Allocate t0 bytes (above); t0 becomes the new object's word, whose
// header GCINIT writes
#ifndef SWASHM_BENCH_NOFUEL
#  define GCDEBT    __builtin_expect(x->debt != 0, 0)
#else
#  define GCDEBT    0
#endif
#if !GCO0CALL
#  define GCALLOC                                                           \
    if (x->gc.ext + t0 > x->gc.limit) goto collecting;                      \
    if (GCDEBT) {                                                           \
        CHARGE((i64)(t0 / GC_BYTEFUEL) + x->debt);                          \
        STEPADD(debt, -x->debt);                                            \
        x->debt = 0;                                                        \
    } else {                                                                \
        CHARGE((i64)(t0 / GC_BYTEFUEL));                                    \
    }                                                                       \
    t0 = x->gc.ext += t0
#else
#  define GCALLOC       /* one CHARGE, the debt's add out of line */        \
    if (gcfull(x, t0)) goto collecting;                                     \
    CHARGE(gccost(x, t0));                                                  \
    STEPADD(debt, -x->debt);                                                \
    x->debt = 0;                                                            \
    t0 = gcbump(x, t0)
#endif
// A struct's header (GCINIT), an array's (GCINITA): the record, and
// the length
#define GCINIT(rec)                                                         \
    *(GcField32 *)(x->gc.top - t0) = (rec)
#define GCINITA(rec, len)                                                   \
    GCINIT(rec);                                                            \
    *(GcField32 *)(x->gc.top - t0 + GC_ARRAYHEADER - GCLENAT) = (len)

// The box (GC_BOXREC): a header, then its 8-byte word
#define GCBOX   (GC_HEADER + 8)

// Is a 32-bit any word v (GCYOUNG32), a 64-bit extern word (GCYOUNG64),
// young (gcisyoung, by the running exec's boundary)? The low bits
// first, then the boundary, as the barrier's order wants (§11.8). 32-bit
// -O0 builds call a helper, whose 64-bit compares cost run() frame.
// GCOLD(w): does the word w, which passed the cage check, name an old
// object?
#if !GCO0CALL
#  define GCYOUNG32(v)  (!((u32)(v) & (GC_GRAIN-1)) && (u32)(v)>x->gc.old)
#  define GCYOUNG64(v)                                                      \
    (!((v) & (GC_GRAIN-1)) && (v)>x->gc.old && (v)<=0xffffffffu)
#  define GCOLD(w)      ((u32)(w) <= x->gc.old)
#else
#  define GCYOUNG32(v)  gcyoungO0(x, (u32)(v))
#  define GCYOUNG64(v)  gcyoungO0(x, (v))
#  define GCOLD(w)      gcoldO0(x, (u32)(w))
#endif

// An array's bytes for n elements of 1 << lg bytes: GC_ARRAYHEADER +
// n x size, rounded up to GC_GRAIN. n < 2^32, so it cannot overflow.
// Whether n such elements from item or byte s pass a segment of len. A
// concrete cast's gccast of w against module type t, dfin its depth |
// GC_CASTFINAL | GC_CASTNULL. 32-bit -O0 builds call helpers for these:
// inline, each 64-bit temporary took 8 B of armhf GCC's -O0 frame
// (§7.7).
#if !GCO0CALL
#  define GCARRAYBYTES(n, lg)                                               \
    ((((u64)(n) << (lg)) + GC_ARRAYHEADER + GC_GRAIN-1) & ~(u64)(GC_GRAIN-1))
#  define GCSRCOUT(s, n, lg, len)                                           \
    ((u64)(u32)(s) + ((u64)(u32)(n) << (lg)) > (len))
#  define GCCAST(w, t, dfin)                                                \
    gccast(inst, x, (w), (u32)(t) | (u64)(dfin) << 32)
#else
#  define GCARRAYBYTES(n, lg)  gcarraybytes((u32)(n), (lg))
#  define GCSRCOUT(s, n, lg, len) gcsrcout((u32)(s), (u32)(n), (lg), (len))
#  define GCCAST(w, t, dfin)   gccastO0(inst, x, (w), (u32)(t), (dfin))
#endif

// A concrete cast's monomorphic hit: the word w names an object, inside
// the cage, whose header's record is module type t's, t no function
// type (record 0)
#if !GCO0CALL
#  define GCHIT(w, t)                                                       \
    (t0 = (u64)(u32)(w) - GC_HEADER,                                        \
     !(((u32)(w) & (GC_GRAIN-1)) | (t0 > x->gc.ext - GC_HEADER)) &&         \
     inst->gcrecs[t] &&                                                     \
     (*(GcField32 *)(x->gc.top - t0 - GC_HEADER) & GC_TYPEMASK) ==          \
     inst->gcrecs[t])
#else
#  define GCHIT(w, t)   0       /* gccast decides it all */
#endif


// Allocation

  L_STRUCTNEW:                  // r.d base and result; cell 2 w.lo type,
    t0 = ip[2].w.hi;            //   w.hi bytes
    GCALLOC;
    GCINIT(inst->gcrecs[ip[2].w.lo]);
    gcfields(x->gc.top - t0, inst->module->types + ip[2].w.lo,
             fp + ip[1].r.d);
    OD = x->gc.ext;               // the word, after the call
    NEXT(3);

  L_STRUCTNEW4:                 // every field 4 bytes: slot base + i to
    t0 = ip[2].w.hi;            //   GC_HEADER + 4i
    GCALLOC;
    GCINIT(inst->gcrecs[ip[2].w.lo]);
    t1 = (u64)inst->module->types[ip[2].w.lo].nparams;
    SPANCHECK(ip[1].r.d, (i32)t1);
    gcfields4(x->gc.top - t0 + GC_HEADER, fp + ip[1].r.d, (i32)t1);
    OD = t0;
    NEXT(3);

  L_STRUCTNEW8:                 // every field 8 bytes: slot base + i to
    t0 = ip[2].w.hi;            //   GC_HEADER + 8i
    GCALLOC;
    GCINIT(inst->gcrecs[ip[2].w.lo]);
    t1 = (u64)inst->module->types[ip[2].w.lo].nparams;
    SPANCHECK(ip[1].r.d, (i32)t1);
    gcfields8(x->gc.top - t0 + GC_HEADER, fp + ip[1].r.d, (i32)t1);
    OD = t0;
    NEXT(3);

  L_STRUCTNEWD:                 // ri.d result, ri.i type: zeroed
    t0 = inst->module->types[ip[1].ri.i].size;
    GCALLOC;
    GCINIT(inst->gcrecs[ip[1].ri.i]);
    xset(x->gc.top - t0 + GC_HEADER, 0,
         inst->module->types[ip[1].ri.i].size - GC_HEADER);
    OD = x->gc.ext;               // the word, after the call
    NEXT(2);

  L_ARRAYNEW:                   // r.d result, r.a value, r.b n, r.c log2;
  L_ARRAYNEWV:                  //   cell 2 w.lo type; V: a v128 value,
    t0 = GCARRAYBYTES((u32)OB, ip[1].r.c);  // slots r.a and r.a + 1
    GCALLOC;
    GCINITA(inst->gcrecs[ip[2].w.lo], (u32)OB);
    gcsplat(x->gc.top - t0 + GC_ARRAYHEADER, (u32)OB, ip[1].r.c, &OA);
    OD = x->gc.ext;               // the word, after the call
    NEXT(3);

  L_ARRAYNEWD:                  // zeroed
    t0 = GCARRAYBYTES((u32)OB, ip[1].r.c);
    GCALLOC;
    GCINITA(inst->gcrecs[ip[2].w.lo], (u32)OB);
    xset(x->gc.top - t0 + GC_ARRAYHEADER, 0,
         (iz)GCARRAYBYTES((u32)OB, ip[1].r.c) - GC_ARRAYHEADER);
    OD = x->gc.ext;               // the word, after the call
    NEXT(3);

  L_ARRAYNEWFIXED:              // r.d base and result, r.a log2; cell 2
    t0 = GCARRAYBYTES(ip[2].w.hi, ip[1].r.a);  // w.lo type, w.hi n
    GCALLOC;
    GCINITA(inst->gcrecs[ip[2].w.lo], ip[2].w.hi);
    SPANCHECK(ip[1].r.d, (i64)ip[2].w.hi << (ip[1].r.a==4));
    gcslots(x->gc.top - t0 + GC_ARRAYHEADER, fp + ip[1].r.d, ip[2].w.hi,
            ip[1].r.a);
    OD = x->gc.ext;               // the word, after the call
    NEXT(3);

  L_ARRAYNEWDATA:               // r.a offset, r.b n, r.c log2; w.hi data
    if (GCSRCOUT(OA, OB, ip[1].r.c, datalen(inst, ip[2].w.hi))) {
        GCTRAP(SWASHM_TRAP_MEMORY);
    }
    t0 = GCARRAYBYTES((u32)OB, ip[1].r.c);
    GCALLOC;
    GCINITA(inst->gcrecs[ip[2].w.lo], (u32)OB);
    gcdata(x->gc.top - t0 + GC_ARRAYHEADER,
           inst->module->datas[ip[2].w.hi].bytes.data + (uptr)(u32)OA,
           (u32)OB, ip[1].r.c);
    OD = x->gc.ext;               // the word, after the call
    NEXT(3);

  L_ARRAYNEWELEM:               // r.a offset, r.b n, r.c log2; w.hi elem
    if (GCSRCOUT(OA, OB, 0, elemlen(inst, ip[2].w.hi))) {
        GCTRAP(SWASHM_TRAP_TABLE);
    }
    t0 = GCARRAYBYTES((u32)OB, ip[1].r.c);
    GCALLOC;
    GCINITA(inst->gcrecs[ip[2].w.lo], (u32)OB);
    if (!gcelems(inst, ip[2].w.hi, (u32)OA, (u32)OB,
                 x->gc.top - t0 + GC_ARRAYHEADER, ip[1].r.c)) {
        GCTRAP(SWASHM_TRAP_INTERNAL);
    }
    OD = x->gc.ext;               // the word, after the call
    NEXT(3);

  L_ANYCONVERT:                 // any.convert_extern: a host word of 2^32
    if (OA <= 0xffffffff) {     //   or more is boxed (GC_BOXREC), every
        OD = OA;                //   other word kept
        NEXT(2);
    }
    t0 = GCBOX;
    GCALLOC;
    GCINIT(GC_BOXREC);
    *(GcField64 *)(x->gc.top - t0 + GC_HEADER) = OA;
    OD = t0;
    NEXT(2);


// Struct fields: DAI and SAI, ri.d the value, ri.a the reference, ri.i
// the field's end. 32 and 64 (and their acc variants) are the hot ones.

  L_STRUCTGET32:
    GCSTRUCT(OA);
    PUT(*(GcField32 *)GCFIELD(4));
    PUTNEXT(2);
  L_STRUCTGET32_AA:
    GCSTRUCT(AA);
    PUT(*(GcField32 *)GCFIELD(4));
    PUTNEXT(2);
  L_STRUCTGET64:
    GCSTRUCT(OA);
    PUT(*(GcField64 *)GCFIELD(8));
    PUTNEXT(2);
  L_STRUCTGET64_AA:
    GCSTRUCT(AA);
    PUT(*(GcField64 *)GCFIELD(8));
    PUTNEXT(2);
  L_STRUCTGET8S:
    GCSTRUCT(OA);
    OD = (u32)(i32)(i8)*GCFIELD(1);
    NEXT(2);
  L_STRUCTGET8U:
    GCSTRUCT(OA);
    OD = *GCFIELD(1);
    NEXT(2);
  L_STRUCTGET16S:
    GCSTRUCT(OA);
    OD = (u32)(i32)(i16)*(GcField16 *)GCFIELD(2);
    NEXT(2);
  L_STRUCTGET16U:
    GCSTRUCT(OA);
    OD = *(GcField16 *)GCFIELD(2);
    NEXT(2);
  L_STRUCTGETV:
    GCSTRUCT(OA);
    OD = *(GcField64 *)GCFIELD(16);
    fp[ip[1].ri.d+1] = *(GcField64 *)GCFIELD(8);
    NEXT(2);

  L_STRUCTSET8:
    GCSTRUCT(OA);
    *GCFIELD(1) = (u8)OD;
    NEXT(2);
  L_STRUCTSET16:
    GCSTRUCT(OA);
    *(GcField16 *)GCFIELD(2) = (u16)OD;
    NEXT(2);
  L_STRUCTSET32:
    GCSTRUCT(OA);
    *(GcField32 *)GCFIELD(4) = (u32)OD;
    NEXT(2);
  L_STRUCTSETREF:               // M12's barrier: an any-hierarchy word
    GCSTRUCT(OA);
    if (GCYOUNG32(OD) && GCOLD(OA) && !GCYOUNG32(*(GcField32 *)GCFIELD(4))) {
        *(GcField32 *)GCFIELD(4) = (u32)OD;
        t0 = (u64)(x->gc.top - GCFIELD(4));
        goto gcbarrierslow;
    }
    *(GcField32 *)GCFIELD(4) = (u32)OD;
    NEXT(2);
  L_STRUCTSET32_AA:
    GCSTRUCT(AA);
    *(GcField32 *)GCFIELD(4) = (u32)OD;
    NEXT(2);
  L_STRUCTSET32_AD:
    GCSTRUCT(OA);
    *(GcField32 *)GCFIELD(4) = (u32)AD;
    NEXT(2);
  L_STRUCTSET64:
    GCSTRUCT(OA);
    *(GcField64 *)GCFIELD(8) = OD;
    NEXT(2);
  L_STRUCTSETEXT:               // M12's barrier: an extern-hierarchy word
    GCSTRUCT(OA);
    if (GCYOUNG64(OD) && GCOLD(OA) && !GCYOUNG64(*(GcField64 *)GCFIELD(8))) {
        *(GcField64 *)GCFIELD(8) = OD;
        t0 = (u64)(x->gc.top - GCFIELD(8)) | GC_SBEXTERN;
        goto gcbarrierslow;
    }
    *(GcField64 *)GCFIELD(8) = OD;
    NEXT(2);
  L_STRUCTSETV:
    GCSTRUCT(OA);
    *(GcField64 *)GCFIELD(16) = OD;
    *(GcField64 *)GCFIELD(8)  = fp[ip[1].ri.d+1];
    NEXT(2);
  gcstructbad:                  // ri.a: null, or a word outside the cage
    GCTRAP((u32)OA ? SWASHM_TRAP_INTERNAL : SWASHM_TRAP_NULLSTRUCT);


// Array elements: AX, r.d the value, r.a the array, r.b the index

  L_ARRAYGET32:
    GCAT(OA, OB, 4);
    PUT(*(GcField32 *)GCEP);
    PUTNEXT(2);
  L_ARRAYGET32_AA:
    GCAT(AA, OB, 4);
    PUT(*(GcField32 *)GCEP);
    PUTNEXT(2);
  L_ARRAYGET32_AB:
    GCAT(OA, AB, 4);
    PUT(*(GcField32 *)GCEP);
    PUTNEXT(2);
  L_ARRAYGET64:
    GCAT(OA, OB, 8);
    PUT(*(GcField64 *)GCEP);
    PUTNEXT(2);
  L_ARRAYGET64_AA:
    GCAT(AA, OB, 8);
    PUT(*(GcField64 *)GCEP);
    PUTNEXT(2);
  L_ARRAYGET64_AB:
    GCAT(OA, AB, 8);
    PUT(*(GcField64 *)GCEP);
    PUTNEXT(2);
  L_ARRAYGET8S:
    GCAT(OA, OB, 1);
    OD = (u32)(i32)(i8)*GCEP;
    NEXT(2);
  L_ARRAYGET8U:
    GCAT(OA, OB, 1);
    OD = *GCEP;
    NEXT(2);
  L_ARRAYGET16S:
    GCAT(OA, OB, 2);
    OD = (u32)(i32)(i16)*(GcField16 *)GCEP;
    NEXT(2);
  L_ARRAYGET16U:
    GCAT(OA, OB, 2);
    OD = *(GcField16 *)GCEP;
    NEXT(2);
  L_ARRAYGETV:
    GCAT(OA, OB, 16);
    OD = *(GcField64 *)GCEP;
    fp[ip[1].r.d+1] = *(GcField64 *)(GCEP + 8);
    NEXT(2);

  L_ARRAYSET8:
    GCAT(OA, OB, 1);
    *GCEP = (u8)OD;
    NEXT(2);
  L_ARRAYSET16:
    GCAT(OA, OB, 2);
    *(GcField16 *)GCEP = (u16)OD;
    NEXT(2);
  L_ARRAYSET32:
    GCAT(OA, OB, 4);
    *(GcField32 *)GCEP = (u32)OD;
    NEXT(2);
  L_ARRAYSETREF:                // M12's barrier: an any-hierarchy word
    GCAT(OA, OB, 4);
    if (GCYOUNG32(OD) && GCOLD(OA) && !GCYOUNG32(*(GcField32 *)GCEP)) {
        *(GcField32 *)GCEP = (u32)OD;
        t0 = (u64)(x->gc.top - GCEP);
        goto gcbarrierslow;
    }
    *(GcField32 *)GCEP = (u32)OD;
    NEXT(2);
  L_ARRAYSET64:
    GCAT(OA, OB, 8);
    *(GcField64 *)GCEP = OD;
    NEXT(2);
  L_ARRAYSETEXT:                // M12's barrier: an extern-hierarchy word
    GCAT(OA, OB, 8);
    if (GCYOUNG64(OD) && GCOLD(OA) && !GCYOUNG64(*(GcField64 *)GCEP)) {
        *(GcField64 *)GCEP = OD;
        t0 = (u64)(x->gc.top - GCEP) | GC_SBEXTERN;
        goto gcbarrierslow;
    }
    *(GcField64 *)GCEP = OD;
    NEXT(2);
  L_ARRAYSETV:
    GCAT(OA, OB, 16);
    *(GcField64 *)GCEP       = OD;
    *(GcField64 *)(GCEP + 8) = fp[ip[1].r.d+1];
    NEXT(2);

  L_ARRAYLEN:                   // DA
    GCHEAD(OA);
    OD = GCLEN;
    NEXT(2);
  gcarraybad:                   // r.a: null, or a word outside the cage
    GCTRAP((u32)OA ? SWASHM_TRAP_INTERNAL : SWASHM_TRAP_NULLARRAY);
#if GCO0CALL
  gcarrayfail:                  // gcelemat's 0, 1 or 2
    if (!e) goto gcarraybad;
    GCTRAP((uptr)e == 1 ? SWASHM_TRAP_ARRAY : SWASHM_TRAP_INTERNAL);
#endif

  L_ARRAYFILL:      t0 = IR_ARRAYFILL;      goto gcx;
  L_ARRAYFILLV:     t0 = IR_ARRAYFILLV;     goto gcx;
  L_ARRAYCOPY:      t0 = IR_ARRAYCOPY;      goto gcx;
  L_ARRAYINITDATA:  t0 = IR_ARRAYINITDATA;  goto gcx;
  L_ARRAYINITELEM:  t0 = IR_ARRAYINITELEM;  goto gcx;
  gcx:                          // each 3 cells
    t1 = (u64)gcxop(inst, x, ip, fp, fuel, (i32)t0);
    if ((i64)t1 < 0) goto gcxfail;
    fuel = (i64)t1;
    FUELPIN;
    NEXT(3);
  gcxfail:
    if ((i64)t1 > -64) GCTRAP((i32)-(i64)t1);
    if ((i64)t1 == GCX_COLLECT) {   // M12: a minor first, then the op
        t0 = 0;                     //   again, which counts nothing
        goto collecting;
    }
    pending = -64 - (i64)t1;
    goto refuel;


// i31, ref.eq and the extern conversions

  L_REFI31:
    OD = (u32)OA<<1 | 1;
    NEXT(2);
  L_I31GETS:
    if (!(u32)OA) GCTRAP(SWASHM_TRAP_NULLI31);
    OD = (u32)((i32)(u32)OA >> 1);
    NEXT(2);
  L_I31GETU:
    if (!(u32)OA) GCTRAP(SWASHM_TRAP_NULLI31);
    OD = (u32)OA >> 1;
    NEXT(2);
  L_REFEQ:
    OD = OA == OB;
    NEXT(2);

  L_EXTCONVERT:                 // extern.convert_any: a box's word, else
    t0 = (u32)OA;               //   the word as it is
    if (!t0 || (t0 & (GC_GRAIN-1))) {
        OD = t0;
        NEXT(2);
    }
    t0 -= GCBOX;                // a box's word ends at GCBOX
    if (t0 > x->gc.ext - GCBOX) GCTRAP(SWASHM_TRAP_INTERNAL);
    if ((*(GcField32 *)(x->gc.top - t0 - GCBOX) & GC_TYPEMASK) == GC_BOXREC) {
        OD = *(GcField64 *)(x->gc.top - t0 - 8);
        NEXT(2);
    }
    OD = t0 + GCBOX;
    NEXT(2);


// Casts. REFTEST and REFCAST (DAI) take an abstract class in ri.i; the T
// forms (CAST) a module type in ri.i, cell 2 w.lo its depth | final.

  L_REFTEST:
    t0 = (u64)(i64)gctest(x, OA, (u32)ip[1].ri.i);
    if ((i64)t0 < 0) GCTRAP(SWASHM_TRAP_INTERNAL);
    OD = t0;
    NEXT(2);
  L_REFCAST:
    t0 = (u64)(i64)gctest(x, OA, (u32)ip[1].ri.i);
    if (t0 != 1) GCTRAP(t0 ? SWASHM_TRAP_INTERNAL : SWASHM_TRAP_CAST);
    OD = OA;
    NEXT(2);

  L_REFTESTT:
    t1 = 0;
    goto gcreftest;
  L_REFTESTTN:
    t1 = GC_CASTNULL;
  gcreftest:
    if (GCHIT(OA, ip[1].ri.i)) {
        OD = 1;
        NEXT(3);
    }
    t0 = (u64)(i64)GCCAST(OA, ip[1].ri.i, ip[2].w.lo | (u32)t1);
    if ((i64)t0 < 0) GCTRAP(SWASHM_TRAP_INTERNAL);
    OD = t0;
    NEXT(3);

  L_REFCASTT:
    t1 = 0;
    goto gcrefcast;
  L_REFCASTTN:
    t1 = GC_CASTNULL;
  gcrefcast:
    if (!GCHIT(OA, ip[1].ri.i)) {
        t0 = (u64)(i64)GCCAST(OA, ip[1].ri.i, ip[2].w.lo | (u32)t1);
        if (t0 != 1) GCTRAP(t0 ? SWASHM_TRAP_INTERNAL : SWASHM_TRAP_CAST);
    }
    OD = OA;
    NEXT(3);

// br_on_cast and br_on_cast_fail (BRCAST): r.a the reference, r.b the
// class, or CK_NULL alone for T; r.c the fall cost; cell 2 w.lo the
// type and w.hi its depth | final for T; cell 3 the branch. t0 is
// whether the branch is taken, negative for a broken invariant. GCBRTK
// is a T form's dfin for GCCAST: CK_NULL << 1 is GC_CASTNULL.
#define GCBRTK  (ip[2].w.hi | (u32)ip[1].r.b << 1)
  L_BRONCAST:
    t0 = (u64)(i64)gctest(x, OA, ip[1].r.b);
    goto gcbr;
  L_BRONCASTF:
    t0 = (u64)(i64)(gctest(x, OA, ip[1].r.b) ^ 1);
    goto gcbr;
  L_BRONCASTT:
    if (GCHIT(OA, ip[2].w.lo)) goto gcbrtaken;
    t0 = (u64)(i64)GCCAST(OA, ip[2].w.lo, GCBRTK);
    goto gcbr;
  L_BRONCASTFT:
    t0 = (u64)(i64)(GCCAST(OA, ip[2].w.lo, GCBRTK) ^ 1);
  gcbr:
    if ((i64)t0 < 0) GCTRAP(SWASHM_TRAP_INTERNAL);
    if (t0) {
      gcbrtaken:
        CHARGE(ip[3].br.cost);
        JUMP(ip + 3);
    }
    CHARGE(ip[1].r.c);
    NEXT(4);

  gctrap:
    TRAP((i32)t0);


// M12's container barriers (§11.8): GLOBALSET and TABLESET, then the
// global or table remembered when the word is young. Both are DX, ri.i
// the global or table, which their shared cold block reads.

  L_GLOBALSETREF:
    inst->globals[ip[1].ri.i]->val[0] = OD;
    if (!GCYOUNG64(OD)) NEXT(2);
    tab = 0;
    goto gcrem;
  L_TABLESETREF:                // ri.d value, ri.a i; ri.i table
    tab = inst->tables[ip[1].ri.i];
    t0  = (u32)OA;
    if (t0 >= tab->size) GCTRAP(SWASHM_TRAP_TABLE);
    if (badref(inst->store, tab, OD)) GCTRAP(SWASHM_TRAP_INTERNAL);
    tab->elems[(uptr)t0] = OD;
    if (!GCYOUNG64(OD)) NEXT(2);
  gcrem:                        // tab, or 0 for ri.i's global
    gcremember(inst->store, tab ? 0 : inst->globals[ip[1].ri.i], tab);
    NEXT(2);

// The single-store barrier's slow path (above): the four set handlers,
// each 2 cells, store, then log the slot's entry from t0. gcbarrier
// never collects, so this is no pause point.
  gcbarrierslow:
    gcbarrier(x, (u32)t0);
    NEXT(2);

#undef GCTRAP
#undef GCBRTK
#undef GCSTRUCT
#undef GCFIELD
#undef GCHEAD
#undef GCLEN
#undef GCAT
#undef GCEP
#undef GCFULL
#undef GCDEBT
#undef GCALLOC
#undef GCINIT
#undef GCARRAYBYTES
#undef GCCAST
#undef GCSRCOUT
#undef GCHIT
#undef GCLENAT
#undef GCINITA
#undef GCBOX
#undef GCYOUNG32
#undef GCYOUNG64
#undef GCOLD
