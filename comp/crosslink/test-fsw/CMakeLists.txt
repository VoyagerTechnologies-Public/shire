##################################################################
#
# Coverage Unit Test build recipe
#
# This CMake file contains the recipe for building the crosslink unit tests.
# It is invoked from the parent directory when unit tests are enabled.
#
##################################################################

#
#
# NOTE on the subdirectory structures here:
#
# - "inc" provides local header files shared between the coveragetest,
#    wrappers, and overrides source code units
# - "coveragetest" contains source code for the actual unit test cases
#    The primary objective is to get line/path coverage on the FSW 
#    code units.
#


# Top-level FSW solution directory (selectable via cfg/shire-config.yaml).
# Falls back to "cfs" if not provided by the parent build invocation.
if(DEFINED ENV{FSW_DIR})
    set(FSW_DIR "$ENV{FSW_DIR}")
else()
    set(FSW_DIR "cfs")
endif()

add_cfe_coverage_stubs(crosslink-internal stubs/crosslink_device_stubs.c stubs/libuart_stubs.c) 
target_link_libraries(coverage-crosslink-internal-stubs ut_core_api_stubs ut_assert)
target_include_directories(coverage-crosslink-internal-stubs PUBLIC $<TARGET_PROPERTY:crosslink,INCLUDE_DIRECTORIES>)

 
# Use the UT assert public API, and allow direct
# inclusion of source files that are normally private
include_directories(${PROJECT_SOURCE_DIR}/src)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/inc)
include_directories(${PROJECT_SOURCE_DIR}/../../../${FSW_DIR}/psp/fsw/hwlib/inc)
include_directories(${PROJECT_SOURCE_DIR}/../../${FSW_DIR}/osal/ut_assert/inc)


# Add a coverage test executable called "crosslink-ALL" that 
# covers all of the functions in crosslink_app.  
#
# Also note in a more complex app/lib the coverage test can also
# be broken down into smaller units (in which case one should use
# a unique suffix other than "ALL" for each unit).  For example,
# OSAL implements a separate coverage test per source unit.
add_cfe_coverage_test(crosslink ALL 
    "coveragetest/coveragetest_crosslink_app.c"
    "../src/crosslink_app.c"
)

add_cfe_coverage_test(crosslink DEVICE 
    "coveragetest/coveragetest_crosslink_device.c"
    "../shared/crosslink_device.c"
    "stubs/libuart_stubs.c"
)

add_cfe_coverage_dependency(crosslink ALL crosslink-internal)

# Both test units are built with a fixed configuration in place of the device_cfg.h the orchestrator renders, so they
# do not depend on which spacecraft was configured.
foreach(UNIT ALL DEVICE)
    foreach(KIND object testrunner)
        target_compile_options(coverage-crosslink-${UNIT}-${KIND} PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/crosslink_test_cfg.h)
    endforeach()
endforeach()


# The crosslink uses library functions provided by crosslink_lib so must be linked
# with the crosslink_lib stub library (this is mainly just an example of how this 
# can be done).
#add_cfe_coverage_dependency(crosslink ALL crosslink_lib)

