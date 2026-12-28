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