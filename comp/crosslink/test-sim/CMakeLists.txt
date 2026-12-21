# Tests for the crosslink component simulator.
#
# test_crosslink_link checks the pure link model. test_crosslink_sim compiles the simulator itself into the test with
# a fixed configuration (crosslink_test_cfg.h), plays the neighboring vehicle over UDP, and drives the simulated UART
# as the flight software does.
#
# Included from comp/crosslink/sim/CMakeLists.txt when BUILD_SIM_TESTS=ON.
# Inherits SIMULITH_DIR, ZeroMQ_*, and the component flags applied by ../../CompFlags.cmake from the parent scope.

# Top-level FSW solution directory (selectable via cfg/shire-config.yaml).
# Falls back to "cfs" if not provided by the parent build invocation.
if(DEFINED ENV{FSW_DIR})
    set(FSW_DIR "$ENV{FSW_DIR}")
else()
    set(FSW_DIR "cfs")
endif()

set(UNITY_SRC ${SIMULITH_DIR}/test/unity/unity.c)
set(UNITY_INC ${SIMULITH_DIR}/test/unity)

if(NOT EXISTS "${UNITY_SRC}")
    message(FATAL_ERROR "Unity source not found at ${UNITY_SRC}")
endif()

enable_testing()

# Pure link-model tests (range, light time, occlusion, disruptions, loss, delivery queue).
add_executable(test_crosslink_link
    test_crosslink_link.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../sim/crosslink_link.c
    ${UNITY_SRC}
)
target_include_directories(test_crosslink_link PRIVATE
    ${UNITY_INC}
    ${CMAKE_CURRENT_SOURCE_DIR}/../sim
)
target_link_libraries(test_crosslink_link PRIVATE m)
add_test(NAME CrosslinkLinkTests COMMAND test_crosslink_link)

# The simulator, with a fixed configuration, against a UDP neighbor and a UART client.
add_executable(test_crosslink_sim
    test_crosslink_sim.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../sim/crosslink_link.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../shared/crosslink_device.c
    ${UNITY_SRC}
)
target_include_directories(test_crosslink_sim PRIVATE
    ${UNITY_INC}
    ${SIMULITH_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../sim
    ${CMAKE_CURRENT_SOURCE_DIR}/../shared
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../${FSW_DIR}/psp/fsw/hwlib/inc
    ${ZeroMQ_INCLUDE_DIRS}
)
# The fixed configuration replaces device_cfg.h, and the table build define leaves out the flight UART client.
target_compile_options(test_crosslink_sim PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/crosslink_test_cfg.h)
target_compile_definitions(test_crosslink_sim PRIVATE CFE_TABLE_BUILD)
target_link_libraries(test_crosslink_sim PRIVATE simulith pthread m)
add_test(NAME CrosslinkSimTests COMMAND test_crosslink_sim)
