cmake_minimum_required(VERSION 3.21)
project(cmp_matcher LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
endif()

add_library(cmp_matcher STATIC matcher.cpp)
target_compile_features(cmp_matcher PUBLIC cxx_std_17)
set_target_properties(cmp_matcher PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_include_directories(cmp_matcher PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../../include")

if(BUILD_TESTING)
    add_executable(test_matcher test_matcher.cpp)
    set_target_properties(test_matcher PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_link_libraries(test_matcher PRIVATE cmp_matcher)
    add_test(NAME matcher.unit COMMAND test_matcher)
endif()
