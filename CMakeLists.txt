cmake_minimum_required(VERSION 3.16)

if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()
if(POLICY CMP0077)
    cmake_policy(SET CMP0077 NEW)
endif()

project(extDB4 VERSION 2.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/submodules/mariadb-connector-c/cmake/WindowsCache.cmake")
        include("${CMAKE_CURRENT_SOURCE_DIR}/submodules/mariadb-connector-c/cmake/WindowsCache.cmake")
    endif()
endif()

option(EXTDB4_BUILD_PLUGIN "Build Arma 3 Intercept plugin (extDB4_x64)" ON)
option(EXTDB4_BUILD_TESTS "Build standalone C++ unit and MariaDB integration tests" ON)
option(EXTDB4_USE_ENGINE_TYPES "Use Intercept engine r_string directly" OFF)

# Configure embedded MariaDB Connector/C (static, zero external DLL/plugin dependencies)
set(WITH_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(WITH_CURL OFF CACHE BOOL "" FORCE)
set(WITH_SIGNCODE OFF CACHE BOOL "" FORCE)
set(WITH_MSI OFF CACHE BOOL "" FORCE)
set(WITH_DOCS OFF CACHE BOOL "" FORCE)
set(WITH_MYSQLCOMPAT OFF CACHE BOOL "" FORCE)
set(WITH_EXTERNAL_ZLIB OFF CACHE BOOL "" FORCE)
set(WITH_DYNCOL OFF CACHE BOOL "" FORCE)
set(DEFAULT_CHARSET "utf8mb4" CACHE STRING "" FORCE)
set(DEFAULT_SSL_VERIFY_SERVER_CERT OFF CACHE BOOL "" FORCE)

if(WIN32)
    set(WITH_SSL "SCHANNEL" CACHE STRING "" FORCE)
    set(WITH_ICONV OFF CACHE BOOL "" FORCE)
    set(CLIENT_PLUGIN_PVIO_NPIPE "STATIC" CACHE STRING "" FORCE)
    set(CLIENT_PLUGIN_PVIO_SHMEM "STATIC" CACHE STRING "" FORCE)
else()
    find_package(OpenSSL QUIET)
    if(OPENSSL_FOUND)
        set(WITH_SSL "OPENSSL" CACHE STRING "" FORCE)
    else()
        set(WITH_SSL "OFF" CACHE STRING "" FORCE)
    endif()
endif()

set(CLIENT_PLUGIN_PVIO_SOCKET "STATIC" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_MYSQL_CLEAR_PASSWORD "STATIC" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_DIALOG "STATIC" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_CLIENT_ED25519 "STATIC" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_CACHING_SHA2_PASSWORD "STATIC" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_SHA256_PASSWORD "STATIC" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_PARSEC "OFF" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_AUTH_GSSAPI_CLIENT "OFF" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_REMOTE_IO "OFF" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_ZSTD "OFF" CACHE STRING "" FORCE)

if(WIN32)
    add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_subdirectory(submodules/mariadb-connector-c EXCLUDE_FROM_ALL)

# Engine-independent extDB4 core static library (shared by Intercept plugin and test suite)
add_library(extdb4_core STATIC
    src/core/md5.cpp
    src/mariadb/mariadb_pool.cpp
    src/mariadb/mariadb_exec.cpp
    src/protocols/sql_custom.cpp
    src/protocols/protocol_manager.cpp
)

target_include_directories(extdb4_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/submodules/mariadb-connector-c/include"
    "${CMAKE_CURRENT_BINARY_DIR}/submodules/mariadb-connector-c/include"
)

target_link_libraries(extdb4_core PUBLIC mariadbclient)

if(WIN32)
    target_compile_definitions(extdb4_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(extdb4_core PUBLIC ws2_32 secur32 crypt32 bcrypt shlwapi advapi32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(extdb4_core PUBLIC Threads::Threads dl)
endif()

if(MSVC)
    target_compile_options(extdb4_core PRIVATE /EHsc /MP /W3 /wd4100 /wd4244 /wd4267)
else()
    target_compile_options(extdb4_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# Arma 3 Intercept native plugin target (Windows x64 & Linux x64)
if(EXTDB4_BUILD_PLUGIN)
    set(INTERCEPT_CLIENT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/submodules/intercept/src/client")
    if(NOT EXISTS "${INTERCEPT_CLIENT_DIR}/headers/intercept.hpp")
        message(FATAL_ERROR "Missing submodules/intercept — run: git submodule update --init --recursive")
    endif()

    set(INTERCEPT_INCLUDE_DIRS
        "${INTERCEPT_CLIENT_DIR}/headers"
        "${INTERCEPT_CLIENT_DIR}/headers/shared"
        "${INTERCEPT_CLIENT_DIR}/headers/client"
        "${INTERCEPT_CLIENT_DIR}/headers/client/sqf"
    )

    # Compile only the minimal Intercept client runtime + core SQF helpers needed by extDB4
    # (avoids GCC 15 issues in unused upstream multiplayer/inventory/vehicles wrappers and shrinks binary size)
    set(INTERCEPT_CLIENT_SOURCES
        "${INTERCEPT_CLIENT_DIR}/intercept/client/client.cpp"
        "${INTERCEPT_CLIENT_DIR}/intercept/client/eventhandlers.cpp"
        "${INTERCEPT_CLIENT_DIR}/intercept/client/pointers.cpp"
        "${INTERCEPT_CLIENT_DIR}/intercept/client/sqf/common_helpers.cpp"
        "${INTERCEPT_CLIENT_DIR}/intercept/client/sqf/core.cpp"
        "${INTERCEPT_CLIENT_DIR}/intercept/shared/client_types.cpp"
        "${INTERCEPT_CLIENT_DIR}/intercept/shared/containers.cpp"
        "${INTERCEPT_CLIENT_DIR}/intercept/shared/types.cpp"
    )
    set_source_files_properties(
        "${INTERCEPT_CLIENT_DIR}/intercept/client/eventhandlers.cpp"
        PROPERTIES COMPILE_DEFINITIONS INTERCEPT_NO_SQF
    )

    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(EXTDB4_TARGET_NAME "extDB4_x64")
    else()
        set(EXTDB4_TARGET_NAME "extDB4")
    endif()

    add_library(${EXTDB4_TARGET_NAME} SHARED
        src/intercept/sqf_convert.cpp
        src/intercept/plugin_main.cpp
        ${INTERCEPT_CLIENT_SOURCES}
    )

    target_include_directories(${EXTDB4_TARGET_NAME} PRIVATE
        ${INTERCEPT_INCLUDE_DIRS}
    )

    target_compile_definitions(${EXTDB4_TARGET_NAME} PRIVATE
        INTERCEPT_NO_THREAD_SAFETY
    )

    if(EXTDB4_USE_ENGINE_TYPES)
        target_compile_definitions(${EXTDB4_TARGET_NAME} PRIVATE INTERCEPT_SQF_STRTYPE_RSTRING)
    endif()

    target_link_libraries(${EXTDB4_TARGET_NAME} PRIVATE extdb4_core)

    set_target_properties(${EXTDB4_TARGET_NAME} PROPERTIES
        PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin"
    )

    if(MSVC)
        target_compile_options(${EXTDB4_TARGET_NAME} PRIVATE
            /std:c++latest
            /EHsc
            /MP
            /W3
            /wd4100
            /wd4244
            /wd4267
            $<$<CONFIG:Release>:/O2 /Ob2 /DNDEBUG>
        )
        target_link_options(${EXTDB4_TARGET_NAME} PRIVATE
            $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>
        )
    else()
        target_compile_options(${EXTDB4_TARGET_NAME} PRIVATE
            -std=c++17
            -fPIC
            -fpermissive
            -include cstdint
            -Wno-attributes
            -Wno-deprecated-declarations
            $<$<CONFIG:Release>:-O2>
        )
        target_link_options(${EXTDB4_TARGET_NAME} PRIVATE
            -shared
            -static-libgcc
            -static-libstdc++
        )
    endif()
endif()

# Standalone native unit + live MariaDB integration test suite
if(EXTDB4_BUILD_TESTS)
    add_executable(extdb4_tests src/tests/test_extdb4.cpp)
    target_link_libraries(extdb4_tests PRIVATE extdb4_core)
    set_target_properties(extdb4_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin"
    )
    if(MSVC)
        target_compile_options(extdb4_tests PRIVATE /EHsc /MP /W3)
    else()
        target_compile_options(extdb4_tests PRIVATE -std=c++17)
    endif()
endif()
