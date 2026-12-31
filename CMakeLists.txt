cmake_minimum_required(VERSION 3.16)

project(pi
  VERSION 1.12.0
  DESCRIPTION "Pure C implementation of the Pi agent toolkit"
  LANGUAGES C
)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()

include(CTest)
include(CMakePackageConfigHelpers)
find_package(Threads REQUIRED)

if(MSVC)
  set(PI_MATH_LIB "")
else()
  set(PI_MATH_LIB m)
endif()

option(PI_BUILD_TESTS "Build tests" "${BUILD_TESTING}")
option(PI_ENABLE_SANITIZERS "Enable sanitizers in Debug builds" OFF)
option(PI_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)

if(APPLE)
  add_compile_definitions(_DARWIN_C_SOURCE=1)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wundef)
  if(PI_WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
  endif()
  if(PI_ENABLE_SANITIZERS AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(-fsanitize=address,undefined)
    add_link_options(-fsanitize=address,undefined)
  endif()
elseif(MSVC)
  add_compile_options(/W4 /wd4996 /utf-8)
  # The code base targets POSIX; on MSVC a compatibility header supplies the
  # missing interfaces (see include/base/pi_compat.h and include/win32).
  add_compile_options("/FI${CMAKE_CURRENT_SOURCE_DIR}/include/base/pi_compat.h")
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS=1)
  if(PI_WARNINGS_AS_ERRORS)
    add_compile_options(/WX)
  endif()
endif()

add_library(pi_base STATIC
  packages/base/json.c
  packages/base/util.c
  packages/base/process.c
  packages/base/http.c
)
target_include_directories(pi_base PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
if(MSVC)
  # Shim headers (<unistd.h>, <pthread.h>, <poll.h>, <dirent.h>, ...) and the
  # Win32 implementations they rely on.
  target_include_directories(pi_base PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/win32>
  )
  target_sources(pi_base PRIVATE packages/base/pi_win32.c)
  target_link_libraries(pi_base PUBLIC bcrypt)
endif()

add_library(pi_schema STATIC packages/schema/schema.c)
target_link_libraries(pi_schema PUBLIC pi_base ${PI_MATH_LIB})

add_library(pi_telemetry STATIC packages/telemetry/telemetry.c)
target_link_libraries(pi_telemetry PUBLIC pi_base ${PI_MATH_LIB})

add_library(pi_ai STATIC
  packages/ai/models.c
  packages/ai/models_generated.c
  packages/ai/providers.c
)
target_link_libraries(pi_ai PUBLIC pi_base ${PI_MATH_LIB})

add_library(pi_agent STATIC packages/agent/agent.c)
target_link_libraries(pi_agent PUBLIC pi_ai Threads::Threads)

add_library(pi_mcp STATIC packages/mcp/mcp.c)
target_link_libraries(pi_mcp PUBLIC pi_base)

add_library(pi_tui STATIC
  packages/tui/fuzzy.c
  packages/tui/tui.c
)
target_link_libraries(pi_tui PUBLIC pi_base ${PI_MATH_LIB})

add_library(pi_codemode STATIC packages/codemode/codemode.c)
target_link_libraries(pi_codemode PUBLIC pi_base pi_tui ${PI_MATH_LIB})

add_library(pi_durable STATIC packages/durable/durable.c)
target_link_libraries(pi_durable PUBLIC pi_base)

add_library(pi_env STATIC packages/env/env.c)
target_link_libraries(pi_env PUBLIC pi_base)

add_executable(pi-env packages/env/main.c)
target_link_libraries(pi-env PRIVATE pi_env)

add_library(pi_chord STATIC packages/chord/chord.c)
target_link_libraries(pi_chord PUBLIC pi_base)

add_library(pi_evals STATIC packages/evals/evals.c)
target_link_libraries(pi_evals PUBLIC pi_base)

add_library(pi_coding_agent STATIC
  packages/coding-agent/main.c
  packages/coding-agent/session.c
  packages/coding-agent/tools.c
  packages/coding-agent/config.c
  packages/coding-agent/resources.c
  packages/coding-agent/runtime.c
  packages/coding-agent/interactive.c
  packages/coding-agent/commands.c
)
target_link_libraries(pi_coding_agent PUBLIC pi_base pi_ai pi_agent pi_mcp pi_tui pi_codemode pi_durable pi_telemetry pi_schema pi_chord pi_evals Threads::Threads)

add_executable(pi packages/coding-agent/cli_entry.c)
target_link_libraries(pi PRIVATE pi_coding_agent)

add_executable(pith packages/coding-agent/cli_entry.c)
target_link_libraries(pith PRIVATE pi_coding_agent)

if(PI_BUILD_TESTS)
  enable_testing()

  function(pi_add_c_test name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE pi_coding_agent pi_base pi_ai pi_agent pi_mcp pi_tui pi_codemode pi_durable pi_telemetry pi_schema pi_chord pi_evals pi_env)
    target_compile_definitions(${name} PRIVATE
      _DEFAULT_SOURCE _POSIX_C_SOURCE=200809L
      PI_ENV_BINARY="${CMAKE_CURRENT_BINARY_DIR}/pi-env"
      MCP_SERVER_SCRIPT="${CMAKE_CURRENT_SOURCE_DIR}/tests/mcp_mock_server.py"
    )
    target_include_directories(${name} PRIVATE packages/coding-agent)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
  endfunction()

  pi_add_c_test(test_json tests/test_json.c)
  target_link_libraries(test_json PRIVATE pi_base)
  pi_add_c_test(test_schema tests/test_schema.c)
  pi_add_c_test(test_telemetry tests/test_telemetry.c)
  pi_add_c_test(test_fuzzy tests/test_fuzzy.c)
  pi_add_c_test(test_tui tests/test_tui.c)
  pi_add_c_test(test_codemode tests/test_codemode.c)
  pi_add_c_test(test_ai tests/test_ai.c)
  pi_add_c_test(test_agent tests/test_agent.c)
  pi_add_c_test(test_tools tests/test_tools.c)
  pi_add_c_test(test_session tests/test_session.c)
  pi_add_c_test(test_config tests/test_config.c)
  pi_add_c_test(test_durable tests/test_durable.c)
  pi_add_c_test(test_chord tests/test_chord.c)
  pi_add_c_test(test_evals tests/test_evals.c)
  pi_add_c_test(test_env tests/test_env.c)
  pi_add_c_test(test_mcp tests/test_mcp.c)

  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    # The MCP test spawns the mock server with the interpreter that runs the
    # ctest suite ("python3" is not a valid command name on stock Windows).
    target_compile_definitions(test_mcp PRIVATE MCP_PYTHON="${Python3_EXECUTABLE}")
    add_test(NAME cli
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.py" "$<TARGET_FILE:pi>")
    set_tests_properties(cli PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
    add_test(NAME provider-e2e
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_provider_e2e.py" "$<TARGET_FILE:pi>")
    set_tests_properties(provider-e2e PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
    add_test(NAME tui-e2e
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tui_e2e.py" "$<TARGET_FILE:pi>")
    set_tests_properties(tui-e2e PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
  endif()
endif()

set(PI_LIBRARY_TARGETS
  pi_base pi_schema pi_telemetry pi_ai pi_agent pi_mcp pi_tui
  pi_codemode pi_durable pi_env pi_chord pi_evals pi_coding_agent
)

install(TARGETS ${PI_LIBRARY_TARGETS}
  EXPORT piTargets
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin
)
install(TARGETS pi pith pi-env RUNTIME DESTINATION bin)
install(EXPORT piTargets
  FILE pi-targets.cmake
  NAMESPACE pi::
  DESTINATION lib/cmake/pi
)
configure_package_config_file(
  cmake/pi-config.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/pi-config.cmake"
  INSTALL_DESTINATION lib/cmake/pi
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/pi-config.cmake" DESTINATION lib/cmake/pi)
install(DIRECTORY
  include/agent include/ai include/base include/chord include/codemode
  include/coding_agent include/durable include/env include/evals include/mcp
  include/schema include/telemetry include/tui
  DESTINATION include
)

message(STATUS "Building pi ${PROJECT_VERSION} with ${CMAKE_C_COMPILER}")
