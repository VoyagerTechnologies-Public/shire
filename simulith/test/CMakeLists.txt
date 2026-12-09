# Unity source and include path
set(UNITY_SRC ./unity/unity.c)
set(UNITY_INC ./unity)

# Include paths for tests
add_executable(test_network_config test_network_config.c ${UNITY_SRC})
target_include_directories(test_network_config PRIVATE ${UNITY_INC} ../include)
target_link_libraries(test_network_config simulith)
target_compile_definitions(test_network_config PRIVATE
    SIMULITH_SERVER_PATH="$<TARGET_FILE:simulith_server_standalone>")
add_dependencies(test_network_config simulith_server_standalone)
add_test(NAME NetworkConfigurationTests COMMAND test_network_config)
# These suites normally take 2-7 seconds. Allow roughly ten times that, so a slow or contended machine
# does not fail them, while a hung fixture is still stopped.
set_tests_properties(NetworkConfigurationTests PROPERTIES TIMEOUT 60)

include_directories(
    ${UNITY_INC}
    ../include
    ${ZeroMQ_INCLUDE_DIRS}
)

add_executable(test_42_command_api test_42.c ${UNITY_SRC})
target_link_libraries(test_42_command_api simulith ${ZeroMQ_LIBRARIES} pthread)
target_compile_definitions(test_42_command_api PRIVATE SIMULITH_TESTING)
add_test(NAME 42Tests COMMAND test_42_command_api)

add_executable(test_common test_common.c ${UNITY_SRC})
target_link_libraries(test_common simulith ${ZeroMQ_LIBRARIES})
target_compile_definitions(test_common PRIVATE SIMULITH_TESTING)
add_test(NAME CommonTests COMMAND test_common)

add_executable(test_simulith test_simulith.c ${UNITY_SRC})
target_link_libraries(test_simulith simulith ${ZeroMQ_LIBRARIES} pthread)
target_compile_definitions(test_simulith PRIVATE
    SIMULITH_TESTING
    SIMULITH_SERVER_PATH="$<TARGET_FILE:simulith_server_standalone>")
add_dependencies(test_simulith simulith_server_standalone)
add_test(NAME SimulithTests COMMAND test_simulith)

add_executable(test_server_failures test_server_failures.c ../src/simulith_server.c
    ../src/simulith_shared_barrier.c ${UNITY_SRC})
target_link_libraries(test_server_failures ${ZeroMQ_LIBRARIES} pthread)
target_compile_definitions(test_server_failures PRIVATE SIMULITH_TESTING)
target_link_options(test_server_failures PRIVATE
    -Wl,--wrap=zmq_ctx_new
    -Wl,--wrap=zmq_ctx_term
    -Wl,--wrap=zmq_socket
    -Wl,--wrap=zmq_bind
    -Wl,--wrap=zmq_setsockopt
    -Wl,--wrap=zmq_close
    -Wl,--wrap=zmq_send
    -Wl,--wrap=zmq_recv
    -Wl,--wrap=socket
    -Wl,--wrap=bind
    -Wl,--wrap=fcntl
    -Wl,--wrap=gethostbyname
    -Wl,--wrap=sendto)
add_test(NAME ServerFailureTests COMMAND test_server_failures)

add_executable(test_client_failures test_client_failures.c ../src/simulith_client.c
    ../src/simulith_shared_barrier.c ${UNITY_SRC})
target_link_libraries(test_client_failures ${ZeroMQ_LIBRARIES} pthread)
target_compile_definitions(test_client_failures PRIVATE SIMULITH_TESTING)
target_link_options(test_client_failures PRIVATE
    -Wl,--wrap=zmq_ctx_new
    -Wl,--wrap=zmq_ctx_term
    -Wl,--wrap=zmq_socket
    -Wl,--wrap=zmq_connect
    -Wl,--wrap=zmq_setsockopt
    -Wl,--wrap=zmq_close
    -Wl,--wrap=zmq_send
    -Wl,--wrap=zmq_recv
    -Wl,--wrap=simulith_shared_barrier_connect
    -Wl,--wrap=simulith_shared_barrier_receive
    -Wl,--wrap=simulith_shared_barrier_complete)
add_test(NAME ClientFailureTests COMMAND test_client_failures)

add_executable(test_time test_time.c ${UNITY_SRC})
target_link_libraries(test_time simulith ${ZeroMQ_LIBRARIES} pthread)
target_compile_definitions(test_time PRIVATE SIMULITH_TESTING)
add_test(NAME TimeTests COMMAND test_time)

add_executable(test_time_failures test_time_failures.c ../src/simulith_time.c ../src/simulith_common.c ${UNITY_SRC})
target_link_libraries(test_time_failures ${ZeroMQ_LIBRARIES})
target_compile_definitions(test_time_failures PRIVATE SIMULITH_TESTING)
target_link_options(test_time_failures PRIVATE
    -Wl,--wrap=malloc
    -Wl,--wrap=zmq_ctx_new
    -Wl,--wrap=zmq_ctx_destroy
    -Wl,--wrap=zmq_socket
    -Wl,--wrap=zmq_connect
    -Wl,--wrap=zmq_setsockopt
    -Wl,--wrap=zmq_close
    -Wl,--wrap=zmq_recv)
add_test(NAME TimeFailureTests COMMAND test_time_failures)

add_executable(test_transport test_transport.c ${UNITY_SRC})
target_link_libraries(test_transport simulith ${ZeroMQ_LIBRARIES} pthread)
target_compile_definitions(test_transport PRIVATE SIMULITH_TESTING)
add_test(NAME TransportTests COMMAND test_transport)

add_executable(test_transport_failures test_transport_failures.c ../src/simulith_transport.c ${UNITY_SRC})
target_link_libraries(test_transport_failures ${ZeroMQ_LIBRARIES} pthread)
target_compile_definitions(test_transport_failures PRIVATE SIMULITH_TESTING)
target_link_options(test_transport_failures PRIVATE
    -Wl,--wrap=snprintf
    -Wl,--wrap=zmq_ctx_new
    -Wl,--wrap=zmq_ctx_term
    -Wl,--wrap=zmq_socket
    -Wl,--wrap=zmq_setsockopt
    -Wl,--wrap=zmq_close
    -Wl,--wrap=zmq_send
    -Wl,--wrap=zmq_poll
    -Wl,--wrap=zmq_msg_recv)
add_test(NAME TransportFailureTests COMMAND test_transport_failures)

add_executable(test_shared_barrier test_shared_barrier.c
    ../src/simulith_shared_barrier.c ${UNITY_SRC})
target_link_libraries(test_shared_barrier pthread)
add_test(NAME SharedBarrierTests COMMAND test_shared_barrier)

add_executable(test_shared_barrier_failures test_shared_barrier_failures.c
    ../src/simulith_shared_barrier.c ${UNITY_SRC})
target_link_libraries(test_shared_barrier_failures pthread)
target_link_options(test_shared_barrier_failures PRIVATE
    -Wl,--wrap=open -Wl,--wrap=unlink -Wl,--wrap=ftruncate -Wl,--wrap=mmap
    -Wl,--wrap=fstat -Wl,--wrap=nanosleep -Wl,--wrap=pthread_mutexattr_init
    -Wl,--wrap=pthread_mutexattr_setpshared -Wl,--wrap=pthread_condattr_init
    -Wl,--wrap=pthread_condattr_setpshared -Wl,--wrap=pthread_condattr_setclock
    -Wl,--wrap=pthread_mutex_init -Wl,--wrap=pthread_cond_init)
add_test(NAME SharedBarrierFailureTests COMMAND test_shared_barrier_failures)


add_executable(test_42_socket_client test_42_socket_client.c ${UNITY_SRC})
target_link_libraries(test_42_socket_client simulith pthread)
target_compile_definitions(test_42_socket_client PRIVATE SIMULITH_TESTING)
add_test(NAME 42SocketClientTests COMMAND test_42_socket_client)

add_executable(test_42_socket_client_failures test_42_socket_client_failures.c
    ../src/simulith_42_socket_client.c ${UNITY_SRC})
target_include_directories(test_42_socket_client_failures PRIVATE ../../42/Include)
target_link_libraries(test_42_socket_client_failures m pthread)
target_compile_definitions(test_42_socket_client_failures PRIVATE SIMULITH_TESTING)
target_link_options(test_42_socket_client_failures PRIVATE
    -Wl,--wrap=socket -Wl,--wrap=open -Wl,--wrap=fstat -Wl,--wrap=mmap
    -Wl,--wrap=recv -Wl,--wrap=send -Wl,--wrap=syscall)
add_test(NAME 42SocketClientFailureTests COMMAND test_42_socket_client_failures)

add_executable(test_director test_director.c ${UNITY_SRC})
target_link_libraries(test_director simulith_director_core)
set(DIRECTOR_FIXTURE_DIR "${CMAKE_CURRENT_BINARY_DIR}/director-fixtures")

add_library(director_fixture_valid MODULE director_component_fixture.c)
add_library(director_fixture_duplicate MODULE director_component_fixture.c)
add_library(director_fixture_null MODULE director_component_fixture.c)
add_library(director_fixture_no_interface MODULE director_component_fixture.c)
add_library(director_fixture_bad_version MODULE director_component_fixture.c)
add_library(director_fixture_bad_size MODULE director_component_fixture.c)
target_compile_definitions(director_fixture_null PRIVATE DIRECTOR_FIXTURE_NULL_INTERFACE)
target_compile_definitions(director_fixture_no_interface PRIVATE DIRECTOR_FIXTURE_NO_INTERFACE)
target_compile_definitions(director_fixture_bad_version PRIVATE DIRECTOR_FIXTURE_BAD_VERSION)
target_compile_definitions(director_fixture_bad_size PRIVATE DIRECTOR_FIXTURE_BAD_SIZE)
set_target_properties(
    director_fixture_valid director_fixture_duplicate director_fixture_null director_fixture_no_interface
    director_fixture_bad_version director_fixture_bad_size
    PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY "${DIRECTOR_FIXTURE_DIR}")

add_dependencies(test_director
    director_fixture_valid director_fixture_duplicate director_fixture_null director_fixture_no_interface
    director_fixture_bad_version director_fixture_bad_size)
target_link_options(test_director PRIVATE
    -Wl,--wrap=sendto -Wl,--wrap=gethostbyname
    -Wl,--wrap=getaddrinfo -Wl,--wrap=nanosleep -Wl,--wrap=socket
    -Wl,--wrap=malloc -Wl,--wrap=fread -Wl,--wrap=fseek
    -Wl,--wrap=eventfd
    -Wl,--wrap=pthread_create
    -Wl,--wrap=pthread_mutex_init
    -Wl,--wrap=pthread_condattr_init
    -Wl,--wrap=pthread_condattr_setclock
    -Wl,--wrap=pthread_cond_init)
target_compile_definitions(test_director PRIVATE
    SIMULITH_TESTING
    DIRECTOR_FIXTURE_DIR="${DIRECTOR_FIXTURE_DIR}")
add_test(NAME DirectorTests COMMAND test_director)

add_executable(test_control_trace test_control_trace.c ../src/simulith_control_trace.c)
target_link_libraries(test_control_trace pthread)
target_link_options(test_control_trace PRIVATE
    -Wl,--wrap=fwrite -Wl,--wrap=pthread_create -Wl,--wrap=fflush
    -Wl,--wrap=fsync -Wl,--wrap=fclose -Wl,--wrap=rename)
add_test(NAME ControlTraceTests COMMAND test_control_trace)

# Exercise every entry-point outcome with the real main source and deterministic
# service stubs. Renaming main is confined to this object target.
add_library(director_main_test_object OBJECT ../src/simulith_director_main.c)
target_compile_definitions(director_main_test_object PRIVATE main=simulith_director_main)
add_executable(test_director_main test_director_main.c ../src/simulith_common.c
    $<TARGET_OBJECTS:director_main_test_object> ${UNITY_SRC})
target_link_libraries(test_director_main pthread)
target_link_options(test_director_main PRIVATE -Wl,--wrap=sleep)
target_compile_definitions(test_director_main PRIVATE SIMULITH_TESTING)
add_test(NAME DirectorMainTests COMMAND test_director_main)

# Exercise the thin standalone entry points without starting external services.
add_test(NAME DirectorHelpTest COMMAND $<TARGET_FILE:simulith_director_standalone> --help)
add_test(NAME DirectorWithoutServerTest COMMAND $<TARGET_FILE:simulith_director_standalone>)
set_tests_properties(DirectorWithoutServerTest PROPERTIES
    WILL_FAIL TRUE
    ENVIRONMENT "SIMULITH_42_RECONNECT_ATTEMPTS=1;SIMULITH_42_RECONNECT_DELAY_MS=0;FORTYTWO_HOST=127.0.0.1;FORTYTWO_PORT=1;SIMULITH_GSW_HOST=127.0.0.1")
add_test(NAME ServerInvalidClientCountTest COMMAND $<TARGET_FILE:simulith_server_standalone> 0)
set_tests_properties(ServerInvalidClientCountTest PROPERTIES WILL_FAIL TRUE)
add_test(NAME ServerHelpTest COMMAND $<TARGET_FILE:simulith_server_standalone> --help)
add_test(NAME ServerInvalidSpeedTest COMMAND $<TARGET_FILE:simulith_server_standalone> --speed invalid)
set_tests_properties(ServerInvalidSpeedTest PROPERTIES WILL_FAIL TRUE)
add_test(NAME ServerInvalidEnvironmentSpeedTest COMMAND $<TARGET_FILE:simulith_server_standalone>)
set_tests_properties(ServerInvalidEnvironmentSpeedTest PROPERTIES
    WILL_FAIL TRUE ENVIRONMENT "SIMULITH_SPEED=invalid")
add_test(NAME ServerInvalidDurationTest COMMAND $<TARGET_FILE:simulith_server_standalone> --duration 0)
set_tests_properties(ServerInvalidDurationTest PROPERTIES WILL_FAIL TRUE)
add_test(NAME ServerInvalidWarmupTest COMMAND $<TARGET_FILE:simulith_server_standalone> --warmup -1)
set_tests_properties(ServerInvalidWarmupTest PROPERTIES WILL_FAIL TRUE)
add_test(NAME ServerUnknownOptionTest COMMAND $<TARGET_FILE:simulith_server_standalone> --unknown)
set_tests_properties(ServerUnknownOptionTest PROPERTIES WILL_FAIL TRUE)
add_test(NAME ServerValidOptionsThenUnknownTest
    COMMAND $<TARGET_FILE:simulith_server_standalone> 1 --speed max --duration 0.001 --warmup 0 --unknown)
set_tests_properties(ServerValidOptionsThenUnknownTest PROPERTIES WILL_FAIL TRUE TIMEOUT 5)
add_test(NAME ServerNumericSpeedAndMetricsThenUnknownTest
    COMMAND $<TARGET_FILE:simulith_server_standalone> 1 --speed 25 --metrics-json /tmp/shire-unused-metrics.json --unknown)
set_tests_properties(ServerNumericSpeedAndMetricsThenUnknownTest PROPERTIES
    WILL_FAIL TRUE TIMEOUT 5
    ENVIRONMENT "SIMULITH_METRICS_JSON=/tmp/shire-env-unused-metrics.json")

# Prevent a failed socket/thread fixture from stalling CI indefinitely.
set_tests_properties(
    SimulithTests DirectorTests DirectorMainTests DirectorWithoutServerTest
    42SocketClientTests 42SocketClientFailureTests ControlTraceTests
    SharedBarrierTests SharedBarrierFailureTests
    PROPERTIES TIMEOUT 60)

# The server and director resolve the ground-software host (default "shire-gsw")
# while starting, and that lookup blocks. On a host with a slow or unreachable
# resolver it can outlast a test's own wait and fail it, so every test gets a
# numeric address, which never touches the resolver. ENVIRONMENT_MODIFICATION
# merges with the per-test ENVIRONMENT values above instead of replacing them.
get_directory_property(SIMULITH_ALL_TESTS TESTS)
set_tests_properties(${SIMULITH_ALL_TESTS} PROPERTIES
    ENVIRONMENT_MODIFICATION "SIMULITH_GSW_HOST=set:127.0.0.1")
