// end.inc: undo the unity build's macros and pragmas (§1.3)
//
// Last in swashm.cpp. A host that includes swashm.cpp into its own unity
// build sees its own definitions again after the include: swashm's
// internal macros are gone, affirm goes only if swashm defined it, and
// countof and the FP pragmas return to what they were before swashm.cpp.
//
// This is free and unencumbered software released into the public domain.

// run()'s vocabulary (interp.cpp, h_ctl.inc): run() undefines these
// itself, so this is a backstop.
#undef OA
#undef OB
#undef OC
#undef OD
#undef CHAOS
#undef NEXT
#undef JUMP
#undef CHARGE
#undef TRAP
#undef SYNC
#undef ENTERWASM
#undef RETURN

// base.cpp
#undef STEPS
#undef STEPADD
#undef STEPMARK
#undef STEPMOVE
#undef STEPENTER
#undef STEPLEAVE
#undef harden
#ifdef SWASHM_AFFIRM
#  undef affirm
#  undef SWASHM_AFFIRM
#endif
#undef countof
#pragma pop_macro("countof")

// swashm.cpp
#undef SWASHM_HWSQRT
#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wignored-pragmas"
#  pragma float_control(pop)
#  pragma clang diagnostic pop
#else
#  pragma GCC pop_options
#endif
