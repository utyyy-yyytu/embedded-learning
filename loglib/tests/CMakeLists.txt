add_executable(loglib_test_logger test_logger.cpp)
target_link_libraries(loglib_test_logger PRIVATE loglib)
add_test(NAME loglib.logger COMMAND loglib_test_logger)

add_executable(loglib_test_default_stderr test_default_stderr.cpp)
target_link_libraries(loglib_test_default_stderr PRIVATE loglib)
add_test(NAME loglib.default_stderr COMMAND loglib_test_default_stderr)

add_executable(loglib_test_buffer test_buffer.cpp)
target_link_libraries(loglib_test_buffer PRIVATE loglib)
add_test(NAME loglib.buffer COMMAND loglib_test_buffer)

add_executable(loglib_test_multithread test_multithread.cpp)
target_link_libraries(loglib_test_multithread PRIVATE loglib)
add_test(NAME loglib.multithread COMMAND loglib_test_multithread)

add_executable(loglib_test_async test_async.cpp)
target_link_libraries(loglib_test_async PRIVATE loglib)
add_test(NAME loglib.async COMMAND loglib_test_async)

add_executable(loglib_test_overflow test_overflow.cpp)
target_link_libraries(loglib_test_overflow PRIVATE loglib)
add_test(NAME loglib.overflow COMMAND loglib_test_overflow)

add_executable(loglib_test_ring_buffer test_ring_buffer.cpp)
target_link_libraries(loglib_test_ring_buffer PRIVATE loglib)
add_test(NAME loglib.ring.basic COMMAND loglib_test_ring_buffer basic)
add_test(NAME loglib.ring.wrap COMMAND loglib_test_ring_buffer wrap)
add_test(NAME loglib.ring.oversize COMMAND loglib_test_ring_buffer oversize)
add_test(NAME loglib.ring.concurrent COMMAND loglib_test_ring_buffer concurrent)

set_tests_properties(
    loglib.ring.basic
    loglib.ring.wrap
    loglib.ring.oversize
    loglib.ring.concurrent
    PROPERTIES TIMEOUT 30
)

add_executable(loglib_test_rotation test_rotation.cpp)
target_link_libraries(loglib_test_rotation PRIVATE loglib)
add_test(NAME loglib.rotation.continuity COMMAND loglib_test_rotation continuity)
add_test(NAME loglib.rotation.cleanup COMMAND loglib_test_rotation cleanup)

set_tests_properties(
    loglib.rotation.continuity
    loglib.rotation.cleanup
    PROPERTIES TIMEOUT 60
)

add_executable(loglib_test_spsc test_spsc.cpp)
target_link_libraries(loglib_test_spsc PRIVATE loglib)
add_test(NAME loglib.spsc COMMAND loglib_test_spsc)

set_tests_properties(
    loglib.spsc
    PROPERTIES TIMEOUT 60
)