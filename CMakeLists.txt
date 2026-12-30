cmake_minimum_required(VERSION 3.16)

project(cpi
  VERSION 1.0.0
  DESCRIPTION "Ordered JSON library and Pith-C agent harness"
  LANGUAGES C
)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Default to Release for a consistent standalone build.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS
    "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()

include(CTest)

option(CPI_BUILD_PITH_C "Build the Pith-C agent harness" ON)
option(PITH_BUILD_TESTS "Build tests" "${BUILD_TESTING}")
option(PITH_BUILD_EXAMPLES "Build examples" OFF)
option(PITH_ENABLE_SANITIZERS "Enable sanitizers in Debug builds" OFF)
option(PITH_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wcast-align
    -Wunused
    -Wconversion
    -Wsign-conversion
  )
  if(PITH_WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
  endif()
  if(PITH_ENABLE_SANITIZERS)
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
      add_compile_options(-fsanitize=address,undefined)
      add_link_options(-fsanitize=address,undefined)
    else()
      message(WARNING "PITH_ENABLE_SANITIZERS is only applied to Debug builds")
    endif()
  endif()
elseif(MSVC)
  add_compile_options(/W4 /wd4996)
  if(PITH_WARNINGS_AS_ERRORS)
    add_compile_options(/WX)
  endif()
endif()

if(WIN32)
  add_compile_definitions(_WIN32_WINNT=0x0604 WINVER=0x0604 UNICODE _UNICODE)
endif()

# Optional HTTP/TLS dependencies used by the Pith-C modules.
find_package(PkgConfig)
find_library(CURL_LIB curl)
find_path(CURL_INCLUDE_DIR curl/curl.h)
find_library(OPENSSL_LIB ssl crypto)
find_path(OPENSSL_INCLUDE_DIR openssl/ssl.h)

if(NOT CURL_LIB OR NOT CURL_INCLUDE_DIR)
  message(WARNING "libcurl not found, building without HTTP support")
endif()
if(NOT OPENSSL_LIB OR NOT OPENSSL_INCLUDE_DIR)
  message(WARNING "OpenSSL not found, building without TLS support")
endif()

# Ordered JSON component.
add_library(pith_base_json
  src/base/json.c
)
target_include_directories(pith_base_json
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

# Pith-C core library and CLI. All paths are relative to the flattened root.
if(CPI_BUILD_PITH_C)
  add_library(pith-core STATIC
    src/lib/pith.c
    src/lib/pith_session.c
    src/lib/pith_agent.c
    src/lib/pith_tool.c
    src/lib/pith_config.c
    src/lib/pith_platform.c
    src/lib/pith_mcp.c
    src/lib/pith_plugin.c
    src/lib/pith_provider.c
    src/lib/pith_util.c
    src/lib/pith_fuzzy.c
  )
  target_include_directories(pith-core
    PUBLIC
      $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
      $<INSTALL_INTERFACE:include>
  )
  # Tool argument parsing uses the ordered JSON component explicitly.
  target_link_libraries(pith-core PUBLIC pith_base_json)
  if(NOT WIN32)
    # Numeric tool arguments use floor(); keep the math dependency explicit.
    target_link_libraries(pith-core PUBLIC m)
  endif()

  if(CURL_LIB AND CURL_INCLUDE_DIR)
    target_include_directories(pith-core PRIVATE ${CURL_INCLUDE_DIR})
    target_link_libraries(pith-core PRIVATE ${CURL_LIB})
  endif()
  if(OPENSSL_LIB AND OPENSSL_INCLUDE_DIR)
    target_include_directories(pith-core PRIVATE ${OPENSSL_INCLUDE_DIR})
    target_link_libraries(pith-core PRIVATE ${OPENSSL_LIB})
  endif()

  add_executable(pith
    src/main.c
    src/cli/main.c
  )
  # The CLI also uses pi_json for correctly escaped --print-json output.
  target_link_libraries(pith PRIVATE pith-core pith_base_json)
endif()

if(BUILD_TESTING AND PITH_BUILD_TESTS)
  enable_testing()

  add_executable(test_json tests/test_json.c)
  target_link_libraries(test_json PRIVATE pith_base_json)
  add_test(NAME json COMMAND test_json)

  if(CPI_BUILD_PITH_C)
    add_executable(test-session tests/test_session.c)
    target_link_libraries(test-session PRIVATE pith-core)
    add_test(NAME session COMMAND test-session)

    add_executable(test-agent tests/test_agent.c)
    target_link_libraries(test-agent PRIVATE pith-core)
    add_test(NAME agent COMMAND test-agent)

    add_executable(test-tool tests/test_tool.c)
    target_link_libraries(test-tool PRIVATE pith-core)
    add_test(NAME tool COMMAND test-tool)

    add_executable(test-fuzzy tests/test_fuzzy.c)
    target_link_libraries(test-fuzzy PRIVATE pith-core)
    add_test(NAME fuzzy COMMAND test-fuzzy)

    add_executable(test-mcp tests/test_mcp.c)
    target_link_libraries(test-mcp PRIVATE pith-core)
    add_test(NAME mcp COMMAND test-mcp)

    add_executable(test-config tests/test_config.c)
    target_link_libraries(test-config PRIVATE pith-core)
    add_test(NAME config COMMAND test-config)

    add_executable(test-provider tests/test_provider.c)
    target_link_libraries(test-provider PRIVATE pith-core)
    add_test(NAME provider COMMAND test-provider)

    # End-to-end provider test against a local mock HTTP server (no external
    # network access required). Skipped when Python 3 is unavailable.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
      add_test(NAME provider-e2e
        COMMAND "${Python3_EXECUTABLE}"
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_provider_e2e.py"
          "$<TARGET_FILE:pith>")
    endif()

    add_test(NAME cli
      COMMAND "${CMAKE_COMMAND}"
        "-DPITH_BINARY=$<TARGET_FILE:pith>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.cmake"
    )
  endif()
endif()

install(TARGETS pith_base_json
  RUNTIME DESTINATION bin
  LIBRARY DESTINATION lib
  ARCHIVE DESTINATION lib
)
if(CPI_BUILD_PITH_C)
  install(TARGETS pith-core pith
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
  )
endif()
install(DIRECTORY include/pith
  DESTINATION include
)

message(STATUS "Building cpi version ${PROJECT_VERSION}")
message(STATUS "C compiler: ${CMAKE_C_COMPILER}")
message(STATUS "C standard: ${CMAKE_C_STANDARD}")
message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")
