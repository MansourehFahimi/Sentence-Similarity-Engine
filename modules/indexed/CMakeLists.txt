cmake_minimum_required(VERSION 3.21)
project(cmp_indexed LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
endif()

add_library(cmp_indexed STATIC indexed.cpp)
target_compile_features(cmp_indexed PUBLIC cxx_std_17)
set_target_properties(cmp_indexed PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_include_directories(cmp_indexed PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
target_include_directories(cmp_indexed PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if(BUILD_TESTING)
    add_executable(test_indexed test_indexed.cpp)
    set_target_properties(test_indexed PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_link_libraries(test_indexed PRIVATE cmp_indexed)
    add_test(NAME indexed.unit COMMAND test_indexed)
endif()
