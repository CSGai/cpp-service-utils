include(GoogleTest)

# one process per test case, since a raised process stop never goes back
foreach(test_name test_aggregate test_datetime test_http test_service)
    add_executable(${test_name} ${test_name}.cpp)

    target_link_libraries(${test_name} PRIVATE service_utils GTest::gtest_main)

    if(MSVC)
        target_compile_options(${test_name} PRIVATE /wd4267 /wd4996)
    endif()

    gtest_discover_tests(${test_name})
endforeach()
