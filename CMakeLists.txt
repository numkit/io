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
    "KEEL_HDF5:hdf5"
    "KEEL_MATFILE:matfile"
    "KEEL_HTTP:http"
    "KEEL_CRYPTO:crypto"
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

set(KEEL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_COMPRESS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_COMPRESS_WITH_HIGHWAY ${NUMKIT_WITH_SIMD} CACHE BOOL "" FORCE)
set(KEEL_HDF5_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_HDF5_WITH_HIGHWAY ${NUMKIT_WITH_SIMD} CACHE BOOL "" FORCE)
set(KEEL_MATFILE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_HTTP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_CRYPTO_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_JSON_BUILD_TESTS OFF CACHE BOOL "" FORCE)

if(NOT TARGET keel::keel)
    find_package(keel QUIET CONFIG)
endif()
if(NOT TARGET keel::keel)
    FetchContent_Declare(keel GIT_REPOSITORY https://github.com/keelcpp/keel.git GIT_TAG main)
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

if(NOT TARGET keel::hdf5)
    find_package(keel_hdf5 QUIET CONFIG)
    if(TARGET keel::keel_hdf5 AND NOT TARGET keel::hdf5)
        add_library(keel::hdf5 ALIAS keel::keel_hdf5)
    endif()
endif()
if(NOT TARGET keel::hdf5)
    FetchContent_Declare(keel_hdf5 GIT_REPOSITORY https://github.com/keelcpp/hdf5.git GIT_TAG main)
    FetchContent_MakeAvailable(keel_hdf5)
endif()

if(NOT TARGET keel::matfile)
    find_package(keel_matfile QUIET CONFIG)
    if(TARGET keel::keel_matfile AND NOT TARGET keel::matfile)
        add_library(keel::matfile ALIAS keel::keel_matfile)
    endif()
endif()
if(NOT TARGET keel::matfile)
    FetchContent_Declare(keel_matfile GIT_REPOSITORY https://github.com/keelcpp/matfile.git GIT_TAG main)
    FetchContent_MakeAvailable(keel_matfile)
endif()

if(NOT TARGET keel::http)
    find_package(keel_http QUIET CONFIG)
    if(TARGET keel::keel_http AND NOT TARGET keel::http)
        add_library(keel::http ALIAS keel::keel_http)
    endif()
endif()
if(NOT TARGET keel::http)
    FetchContent_Declare(keel_http GIT_REPOSITORY https://github.com/keelcpp/http.git GIT_TAG main)
    FetchContent_MakeAvailable(keel_http)
endif()

if(NOT TARGET keel::crypto)
    find_package(keel_crypto QUIET CONFIG)
    if(TARGET keel::keel_crypto AND NOT TARGET keel::crypto)
        add_library(keel::crypto ALIAS keel::keel_crypto)
    endif()
endif()
if(NOT TARGET keel::crypto)
    FetchContent_Declare(keel_crypto GIT_REPOSITORY https://github.com/keelcpp/crypto.git GIT_TAG main)
    FetchContent_MakeAvailable(keel_crypto)
endif()

if(NOT TARGET keel::json)
    find_package(keel_json QUIET CONFIG)
    if(TARGET keel::keel_json AND NOT TARGET keel::json)
        add_library(keel::json ALIAS keel::keel_json)
    endif()
endif()
if(NOT TARGET keel::json)
    FetchContent_Declare(keel_json GIT_REPOSITORY https://github.com/keelcpp/json.git GIT_TAG main)
    FetchContent_MakeAvailable(keel_json)
endif()

add_library(numkit_io STATIC
    src/fileio.cpp
    src/print_scan_io.cpp
    src/csv_text.cpp
    src/paths_fs.cpp
    src/json.cpp
    src/web.cpp
    src/archive.cpp
    src/crypto_digest.cpp
    src/saveload.cpp
    src/saveload_ascii.cpp
    src/saveload_mat.cpp
    src/table_io.cpp
    src/xls_biff8.cpp
    src/hdf5_high_info.cpp
    src/hdf5_high_rw.cpp
    src/hdf5_low_core.cpp
    src/hdf5_low_fg.cpp
    src/hdf5_low_h5d_h5a.cpp
    src/hdf5_low_h5s.cpp
    src/hdf5_low_h5t.cpp
    src/hdf5_low_links_obj.cpp
    src/hdf5_low_plist.cpp
    src/hdf5_low_plist_ext.cpp
    src/hdf5_low_refs_ds.cpp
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
    PRIVATE
        keel::keel
        keel::hdf5
        keel::matfile
        keel::compress
        keel::http
        keel::crypto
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
