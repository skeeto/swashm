// check.h: the tests' one assertion, which names the failed line
#include <stdio.h>
#include <stdlib.h>
#define CHECK(c) \
    do if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
                   exit(1); } while (0)
