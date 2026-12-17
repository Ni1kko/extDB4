# extDB4 C++ Native Extension & Verification Suite

set(EXTDB4_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
set(EXTDB4_SUBMODULES_DIR "${EXTDB4_ROOT_DIR}/submodules")

# Engine-independent extDB4 core static library (shared by Intercept plugin and test suite)
add_library(extdb4_core STATIC
    "${EXTDB4_SRC_DIR}/core/md5.cpp"
    "${EXTDB4_SRC_DIR}/mariadb/mariadb_pool.cpp"
    "${EXTDB4_SRC_DIR}/mariadb/mariadb_exec.cpp"
    "${EXTDB4_SRC_DIR}/protocols/sql_custom.cpp"
    "${EXTDB4_SRC_DIR}/protocols/protocol_manager.cpp"
)

target_include_directories(extdb4_core PUBLIC
    "${EXTDB4_SRC_DIR}"
    "${EXTDB4_SUBMODULES_DIR}/mariadb-connector-c/include"
    "${CMAKE_BINARY_DIR}/submodules/mariadb-connector-c/include"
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
    set(INTERCEPT_CLIENT_DIR "${EXTDB4_SUBMODULES_DIR}/intercept/src/client")
    if(NOT EXISTS "${INTERCEPT_CLIENT_DIR}/headers/intercept.hpp")
        message(FATAL_ERROR "Missing submodules/intercept — run: git submodule update --init --recursive")
    endif()

    set(INTERCEPT_INCLUDE_DIRS
        "${INTERCEPT_CLIENT_DIR}/headers"
        "${INTERCEPT_CLIENT_DIR}/headers/shared"
        "${INTERCEPT_CLIENT_DIR}/headers/client"
        "${INTERCEPT_CLIENT_DIR}/headers/client/sqf"
    )

    # Minimal Intercept client runtime + core SQF helpers needed by extDB4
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
        "${EXTDB4_SRC_DIR}/intercept/sqf_convert.cpp"
        "${EXTDB4_SRC_DIR}/intercept/plugin_main.cpp"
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
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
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
    add_executable(extdb4_tests "${EXTDB4_SRC_DIR}/tests/test_extdb4.cpp")
    target_link_libraries(extdb4_tests PRIVATE extdb4_core)
    set_target_properties(extdb4_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )
    if(MSVC)
        target_compile_options(extdb4_tests PRIVATE /EHsc /MP /W3)
    else()
        target_compile_options(extdb4_tests PRIVATE -std=c++17)
    endif()
endif()
