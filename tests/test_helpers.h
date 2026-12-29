/* SPDX-License-Identifier: MPL-2.0 */
#ifndef MEL_TEST_HELPERS_H
#define MEL_TEST_HELPERS_H

#include <stdio.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

#endif
