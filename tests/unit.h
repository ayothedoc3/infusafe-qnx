/* Copyright 2026 InfuSafe-QNX contributors
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef INFUSAFE_UNIT_H
#define INFUSAFE_UNIT_H

#include <stdio.h>
#include <stdlib.h>

void unit_check(const char *name, int cond, const char *file, int line);
int unit_finish(void);

#define CHECK(name, cond) unit_check((name), !!(cond), __FILE__, __LINE__)

#endif
