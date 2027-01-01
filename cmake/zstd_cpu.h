// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// This file replaces common/cpu.h of zstd on 32-bit x86 processors. zstd asks
// the processor for its functions, but it uses the answer only in 64-bit code.
// A 386 and an old 486 do not have that instruction, and the program stops.
#ifndef ZSTD_COMMON_CPU_H
#define ZSTD_COMMON_CPU_H

typedef int ZSTD_cpuid_t;

/* Get the functions of the processor: none. */
static inline ZSTD_cpuid_t ZSTD_cpuid(void) { return 0; }

/*
 * Tell if the processor has the BMI1 or the BMI2 instructions: no.
 *   cpuid  The functions of the processor.
 */
static inline int ZSTD_cpuid_bmi1(ZSTD_cpuid_t cpuid) { return cpuid; }
static inline int ZSTD_cpuid_bmi2(ZSTD_cpuid_t cpuid) { return cpuid; }

#endif
