#
# Example arch_build_custom.cmake
# -------------------------------
#
# This file will be automatically included in the arch-specific build scope
#
# Definitions and options specified here will be used when cross-compiling
# _all_ FSW code for _all_ targets defined in targets.cmake.
#
# Avoid machine-specific code generation options in this file (e.g. -f,-m options); such 
# options should be localized to the toolchain file such that they will only be
# included on the machines where they apply.
#
# CAUTION: In heterogeneous environments where different cross compilers are
# used for different CPUs, particularly if from different vendors, it is likely
# that compile options will need to be different as well.
#
# In general, options in this file can only be used in cases where all CPUs use a
# compiler from the same vendor and/or are all GCC based such that they accept similar
# command line options.
#
# This file can alternatively be named as "arch_build_custom_${TARGETSYSTEM}.cmake"
# where ${TARGETSYSTEM} represents the system type, matching the toolchain.
#
# These example options assume a GCC-style toolchain is used for cross compilation,
# and uses the same warning options that are applied at the mission level.
#
add_compile_options(
    -std=c99                    # Target the C99 standard (without gcc extensions)
    -pedantic                   # Issue all the warnings demanded by strict ISO C
    -Wall                       # Warn about most questionable operations
    -Wstrict-prototypes         # Warn about missing prototypes
    -Wwrite-strings             # Warn if not treating string literals as "const"
    -Wpointer-arith             # Warn about suspicious pointer operations
    -Werror                     # Treat warnings as errors (code should be clean)
    -Wno-error=strict-overflow  # GCC 14 warns in upstream OSAL inline time helpers
    -Wno-error=maybe-uninitialized  # GCC 14 warns in upstream BPLib unit tests (bplib_cla_test.c)
    -Wno-error=stringop-overread    # GCC 14 warns in upstream BPLib unit tests (bplib_arp_test.c)
    -Wno-format-truncation      # Inhibit printf-style format truncation warnings
    -Wno-stringop-truncation    # Inhibit string operation truncation warnings
    -Wno-packed-bitfield-compat # CryptoLib's packed SecurityAssociation_t names the GCC 4.4 bit-field layout change; the layout is what the library and its tests expect
)

# Instrument every source target in host unit-test builds, and in the separate
# target-only baseline build used to account for SHIRE OSAL/PSP sources that
# cannot execute on the host.
set(SHIRE_COVERAGE "$ENV{SHIRE_COVERAGE}" CACHE BOOL "Enable SHIRE coverage instrumentation")
if((ENABLE_UNIT_TESTS OR SHIRE_COVERAGE) AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    add_compile_options(
        -O0
        -g
        --coverage
        -fcondition-coverage
        -fprofile-update=atomic
    )
    add_link_options(--coverage)
endif()

# Per-spacecraft Bundle Protocol settings (for example the node number) that tools/shire-orchestrator.py generates
# from the spacecraft's `dtn:` block. The file is absent for spacecraft that do not run BPNode.
include("${MISSION_DEFS}/dtn.cmake" OPTIONAL)
