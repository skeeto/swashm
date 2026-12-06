// alone.cpp: swashm.cpp as a translation unit of its own (§1.3)
//
// Built with -Wall -Wextra -Werror and the mandatory flags, and without
// -Wno-unused-function: every static function must be used or marked
// [[maybe_unused]].
//
// This is free and unencumbered software released into the public domain.
#include "../../src/swashm.cpp"

int main()
{
    return swashm_statusname(SWASHM_OK).len != 2;
}
