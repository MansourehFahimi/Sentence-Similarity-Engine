cmake_minimum_required(VERSION 3.21)
project(sentence_similarity_detector LANGUAGES CXX)

include(CTest)

add_subdirectory(modules/baseline)
add_subdirectory(modules/matcher)
add_subdirectory(modules/indexed)
add_subdirectory(modules/app)

add_executable(sentence_detector main.cpp)
set_target_properties(sentence_detector PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_link_libraries(sentence_detector PRIVATE
    cmp_app cmp_baseline cmp_matcher cmp_indexed)
install(TARGETS sentence_detector RUNTIME DESTINATION bin)

set(CMP3005_SAMPLE_DIR "" CACHE PATH "Directory containing the official sample main_doc.txt")
if(BUILD_TESTING)
    add_executable(test_integration tests/test_integration.cpp)
    set_target_properties(test_integration PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_include_directories(test_integration PRIVATE modules/app)
    target_link_libraries(test_integration PRIVATE
        cmp_app cmp_baseline cmp_matcher cmp_indexed)
    add_test(NAME detector.integration COMMAND test_integration)
    add_test(NAME detector.help COMMAND sentence_detector --help)
    foreach(mode baseline indexed)
        add_test(NAME detector.fixture.${mode} COMMAND sentence_detector
            --data-dir "${CMAKE_CURRENT_SOURCE_DIR}/modules/app/fixtures/two_sentences"
            --mode ${mode})
        set_tests_properties(detector.fixture.${mode} PROPERTIES
            PASS_REGULAR_EXPRESSION "similarity 50.0%")
    endforeach()
    foreach(fixture saint_louis saint_name)
        foreach(mode baseline indexed)
            add_test(NAME detector.${fixture}.${mode} COMMAND sentence_detector
                --data-dir "${CMAKE_CURRENT_SOURCE_DIR}/modules/app/fixtures/${fixture}"
                --mode ${mode})
            set_tests_properties(detector.${fixture}.${mode} PROPERTIES
                PASS_REGULAR_EXPRESSION "similarity 50.0%")
        endforeach()
    endforeach()
    add_test(NAME detector.fixture.defaults COMMAND sentence_detector)
    set_tests_properties(detector.fixture.defaults PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/modules/app/fixtures/two_sentences"
        PASS_REGULAR_EXPRESSION "similarity 50.0%")
    if(CMP3005_SAMPLE_DIR)
        if(NOT EXISTS "${CMP3005_SAMPLE_DIR}/main_doc.txt" OR
           NOT IS_DIRECTORY "${CMP3005_SAMPLE_DIR}/documents")
            message(FATAL_ERROR "CMP3005_SAMPLE_DIR must contain main_doc.txt and documents/")
        endif()
        add_test(NAME detector.sample COMMAND test_integration "${CMP3005_SAMPLE_DIR}")
    endif()
endif()
