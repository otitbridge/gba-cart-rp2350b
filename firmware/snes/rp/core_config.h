/* Only the built-in XIP probe is supported. No file I/O or logging. */
#include <stdio.h>
#include <stdlib.h>
_Noreturn void probe_fail(unsigned code);
#define printf(...) ((void)0)
#define fprintf(...) ((void)0)
#define exit(code) probe_fail(90)
