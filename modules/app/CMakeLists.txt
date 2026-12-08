cmake_minimum_required(VERSION 3.21)
project(cmp_app LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
endif()

add_library(cmp_app STATIC app.cpp parser.cpp)
target_compile_features(cmp_app PUBLIC cxx_std_17)
set_target_properties(cmp_app PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_include_directories(cmp_app PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../../include")

if(BUILD_TESTING)
    add_executable(test_app test_app.cpp)
    set_target_properties(test_app PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_link_libraries(test_app PRIVATE cmp_app)
    add_test(NAME app.unit COMMAND test_app)
    set_tests_properties(app.unit PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/two_sentences")
endif()
