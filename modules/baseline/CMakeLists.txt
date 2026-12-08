cmake_minimum_required(VERSION 3.21)
project(cmp_baseline LANGUAGES CXX)

add_library(cmp_baseline STATIC baseline.cpp)
target_compile_features(cmp_baseline PUBLIC cxx_std_17)
set_target_properties(cmp_baseline PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_include_directories(cmp_baseline PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
