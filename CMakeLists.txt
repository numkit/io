cmake_minimum_required(VERSION 3.20)
project(numkit_io VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(NUMKIT_WITH_SIMD "Enable Google Highway SIMD acceleration" ON)
option(NUMKIT_WITH_THREADS "Enable multi-threaded parallel execution" ON)
option(NUMKIT_BUILD_TESTS "Build GoogleTest suite" ON)
option(NUMKIT_IO_BUILD_TESTS "Build numkit_io C++ unit tests" ON)

include(FetchContent)

foreach(_keel_pair
    "KEEL:keel"
    "KEEL_COMPRESS:compress"
    "KEEL_ARCHIVE:archive"
    "KEEL_CSV:csv"
    "KEEL_XLS:xls"
    "KEEL_MATFILE:matfile"
    "KEEL_HTTP:http"
    "KEEL_JSON:json"
    "KEEL_RANDOM:random"
    "KEEL_VMATH:vmath"
)
    string(REPLACE ":" ";" _keel_parts "${_keel_pair}")
    list(GET _keel_parts 0 _keel_var)
    list(GET _keel_parts 1 _keel_dir)
    if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_${_keel_var})
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../../keelcpp/${_keel_dir}/CMakeLists.txt")
            set(FETCHCONTENT_SOURCE_DIR_${_keel_var}
                "${CMAKE_CURRENT_SOURCE_DIR}/../../../../keelcpp/${_keel_dir}" CACHE PATH "")
        elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../keelcpp/${_keel_dir}/CMakeLists.txt")
            set(FETCHCONTENT_SOURCE_DIR_${_keel_var}
                "${CMAKE_CURRENT_SOURCE_DIR}/../../../keelcpp/${_keel_dir}" CACHE PATH "")
        elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../keelcpp/${_keel_dir}/CMakeLists.txt")
            set(FETCHCONTENT_SOURCE_DIR_${_keel_var}
                "${CMAKE_CURRENT_SOURCE_DIR}/../../keelcpp/${_keel_dir}" CACHE PATH "")
        endif()
    endif()
endforeach()

if(NOT TARGET numkit_value)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../value/CMakeLists.txt")
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../value" _deps/numkit_value)
    else()
        FetchContent_Declare(
            numkit_value
            GIT_REPOSITORY https://github.com/numkit/value.git
            GIT_TAG main
        )
        FetchContent_MakeAvailable(numkit_value)
    endif()
endif()

if(NOT TARGET numkit_sys)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../sys/CMakeLists.txt")
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../sys" _deps/numkit_sys)
    else()
        FetchContent_Declare(
            numkit_sys
            GIT_REPOSITORY https://github.com/numkit/sys.git
            GIT_TAG main
        )
        FetchContent_MakeAvailable(numkit_sys)
    endif()
endif()

if(NOT TARGET numkit_os)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../os/CMakeLists.txt")
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../os" _deps/numkit_os)
    else()
        FetchContent_Declare(
            numkit_os
            GIT_REPOSITORY https://github.com/numkit/os.git
            GIT_TAG main
        )
        FetchContent_MakeAvailable(numkit_os)
    endif()
endif()

set(KEEL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_COMPRESS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_ARCHIVE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_COMPRESS_WITH_HIGHWAY ${NUMKIT_WITH_SIMD} CACHE BOOL "" FORCE)
set(KEEL_CSV_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_XLS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_MATFILE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_HTTP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_JSON_BUILD_TESTS OFF CACHE BOOL "" FORCE)

if(NOT TARGET keel::keel)
    find_package(keel QUIET CONFIG)
endif()
if(NOT TARGET keel::keel)
    FetchContent_Declare(keel GIT_REPOSITORY https://github.com/keelcpp/keel.git GIT_TAG 8002681e58e27238c0ae57b42407def7829ad204)
    FetchContent_MakeAvailable(keel)
endif()

if(NOT TARGET keel::compress)
    find_package(keel_compress QUIET CONFIG)
    if(TARGET keel::keel_compress AND NOT TARGET keel::compress)
        add_library(keel::compress ALIAS keel::keel_compress)
    endif()
endif()
if(NOT TARGET keel::compress)
    FetchContent_Declare(keel_compress GIT_REPOSITORY https://github.com/keelcpp/compress.git GIT_TAG main)
    FetchContent_MakeAvailable(keel_compress)
endif()

if(NOT TARGET keel::archive)
    find_package(keel_archive QUIET CONFIG)
    if(TARGET keel::keel_archive AND NOT TARGET keel::archive)
        add_library(keel::archive ALIAS keel::keel_archive)
    endif()
endif()
if(NOT TARGET keel::archive)
    FetchContent_Declare(keel_archive GIT_REPOSITORY https://github.com/keelcpp/archive.git GIT_TAG main)
    FetchContent_MakeAvailable(keel_archive)
endif()

if(NOT TARGET keel::csv)
    find_package(keel_csv QUIET CONFIG)
    if(TARGET keel::keel_csv AND NOT TARGET keel::csv)
        add_library(keel::csv ALIAS keel::keel_csv)
    endif()
endif()
if(NOT TARGET keel::csv)
    FetchContent_Declare(keel_csv GIT_REPOSITORY https://github.com/keelcpp/csv.git GIT_TAG 8320585a61053417d64b180a22661af434c26153)
    FetchContent_MakeAvailable(keel_csv)
endif()

if(NOT TARGET keel::matfile)
    find_package(keel_matfile QUIET CONFIG)
    if(TARGET keel::keel_matfile AND NOT TARGET keel::matfile)
        add_library(keel::matfile ALIAS keel::keel_matfile)
    endif()
endif()
if(NOT TARGET keel::matfile)
    FetchContent_Declare(keel_matfile GIT_REPOSITORY https://github.com/keelcpp/matfile.git GIT_TAG 785c2a90e49e862d38d165e777c489186ca4b581)
    FetchContent_MakeAvailable(keel_matfile)
endif()

if(NOT TARGET keel::http)
    find_package(keel_http QUIET CONFIG)
    if(TARGET keel::keel_http AND NOT TARGET keel::http)
        add_library(keel::http ALIAS keel::keel_http)
    endif()
endif()
if(NOT TARGET keel::http)
    FetchContent_Declare(keel_http GIT_REPOSITORY https://github.com/keelcpp/http.git GIT_TAG a1189cf94aa2e7345055f6868c82acb1e3c0ab9d)
    FetchContent_MakeAvailable(keel_http)
endif()

if(NOT TARGET keel::xls)
    find_package(keel_xls QUIET CONFIG)
    if(TARGET keel::keel_xls AND NOT TARGET keel::xls)
        add_library(keel::xls ALIAS keel::keel_xls)
    endif()
endif()
if(NOT TARGET keel::xls)
    FetchContent_Declare(keel_xls GIT_REPOSITORY https://github.com/keelcpp/xls.git GIT_TAG 39e831f85ecdbbe842a604ba5c31dd69d16f679d)
    FetchContent_MakeAvailable(keel_xls)
endif()

if(NOT TARGET keel::json)
    find_package(keel_json QUIET CONFIG)
    if(TARGET keel::keel_json AND NOT TARGET keel::json)
        add_library(keel::json ALIAS keel::keel_json)
    endif()
endif()
if(NOT TARGET keel::json)
    FetchContent_Declare(keel_json GIT_REPOSITORY https://github.com/keelcpp/json.git GIT_TAG 6e52149a99f781b4402e33e67f67eee41b92b21b)
    FetchContent_MakeAvailable(keel_json)
endif()

add_library(numkit_io STATIC
    src/fileio.cpp
    src/print_scan_io.cpp
    src/textscan.cpp
    src/csv_text.cpp
    src/text_files.cpp
    src/paths_fs.cpp
    src/json.cpp
    src/web.cpp
    src/archive.cpp
    src/saveload.cpp
    src/saveload_ascii.cpp
    src/saveload_mat.cpp
    src/saveload_mat_sparse.cpp
    src/mat_inspect.cpp
    src/table_io.cpp
    src/module.cpp
)
add_library(numkit::io ALIAS numkit_io)

target_compile_definitions(numkit_io PUBLIC NUMKIT_IO_STATIC=1)

target_include_directories(numkit_io
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(numkit_io
    PUBLIC
        numkit_value
        numkit_sys
        numkit_os
    PRIVATE
        keel::keel
        keel::csv
        keel::xls
        keel::matfile
        keel::compress
        keel::archive
        keel::http
        keel::json
)

if(MSVC)
    target_compile_options(numkit_io PRIVATE /W4 /MP /bigobj)
else()
    target_compile_options(numkit_io PRIVATE -Wall -Wextra -fPIC)
endif()

if(NUMKIT_IO_BUILD_TESTS AND NUMKIT_BUILD_TESTS)
    enable_testing()
    if(NOT TARGET GTest::gtest_main)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG v1.14.0
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(googletest)
    endif()

    add_executable(numkit_io_test tests/cpp_api_test.cpp)
    target_link_libraries(numkit_io_test PRIVATE numkit_io GTest::gtest_main)
    if(MSVC)
        target_compile_options(numkit_io_test PRIVATE /W4 /MP /bigobj)
    endif()
    add_test(NAME numkit_io_test COMMAND numkit_io_test)
endif()
