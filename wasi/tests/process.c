// process.c: arguments, environment and exit statuses
//
//   process echo ARG...  print argc, each argument but argv[0], then
//                        each variable
//   process exit N       exit with N from deep in the stack
//   process abort        abort(), a trap
//   process stdin        copy standard input to standard output
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern char **environ;

static int deep(int n, int status)
{
    if (n) {
        return deep(n-1, status) + 1;
    }
    exit(status);
}

int main(int argc, char **argv)
{
    if (argc>1 && !strcmp(argv[1], "echo")) {
        printf("argc = %d\n", argc);
        for (int i = 1; i < argc; i++) {
            printf("argv[%d] = [%s]\n", i, argv[i]);
        }
        for (char **e = environ; *e; e++) {
            printf("env [%s]\n", *e);
        }
        return 0;
    } else if (argc>2 && !strcmp(argv[1], "exit")) {
        return deep(1000, atoi(argv[2]));
    } else if (argc>1 && !strcmp(argv[1], "abort")) {
        fputs("aborting\n", stderr);
        abort();
    } else if (argc>1 && !strcmp(argv[1], "stdin")) {
        char buf[64];
        ssize_t n;
        long total = 0;
        while ((n = read(0, buf, sizeof(buf))) > 0) {
            write(1, buf, (size_t)n);
            total += n;
        }
        printf("[%ld bytes]\n", total);
        return 0;
    }
    return 2;
}
