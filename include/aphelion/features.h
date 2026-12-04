#ifndef APHELION_FEATURES_H
#define APHELION_FEATURES_H

/*
 * Build-time feature switches.
 *
 * The CMake build and the Makefile define these to 0 or 1.  A direct C
 * compilation (for example a test driver that lists a subset of the source
 * files) gets the full feature set by default, matching the historical
 * behaviour before the switches existed.
 */

#ifndef APHELION_ENABLE_ACSL
#define APHELION_ENABLE_ACSL 1
#endif

#ifndef APHELION_ENABLE_ANSL_TLS
#define APHELION_ENABLE_ANSL_TLS 1
#endif

#if APHELION_ENABLE_ACSL != 0 && APHELION_ENABLE_ACSL != 1
#error "APHELION_ENABLE_ACSL must be 0 or 1"
#endif

#if APHELION_ENABLE_ANSL_TLS != 0 && APHELION_ENABLE_ANSL_TLS != 1
#error "APHELION_ENABLE_ANSL_TLS must be 0 or 1"
#endif

#endif /* APHELION_FEATURES_H */
