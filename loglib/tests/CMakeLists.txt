add_executable(loglib_smoke_test test_placeholder.cpp)
target_link_libraries(loglib_smoke_test PRIVATE loglib)

add_test(
    NAME loglib.smoke
    COMMAND loglib_smoke_test
)

