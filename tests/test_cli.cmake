# End-to-end checks for the CLI's option and tool-selection contracts.
# Invoke with: cmake -DPITH_BINARY=/path/to/pith -P tests/test_cli.cmake

if(NOT DEFINED PITH_BINARY)
  message(FATAL_ERROR "PITH_BINARY is required")
endif()

set(test_dir "${CMAKE_CURRENT_BINARY_DIR}/cli-test-data")
file(REMOVE_RECURSE "${test_dir}")
file(MAKE_DIRECTORY "${test_dir}")
set(input_file "${test_dir}/input.txt")
set(config_file "${test_dir}/config.json")
file(WRITE "${input_file}" "alpha\n")

function(check_case name expected_status expected_text)
  execute_process(
    COMMAND "${PITH_BINARY}" ${ARGN}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
  )
  if(NOT "${result}" STREQUAL "${expected_status}")
    message(FATAL_ERROR "${name}: expected status ${expected_status}, got ${result}\n${output}${error}")
  endif()
  string(CONCAT combined "${output}" "${error}")
  string(FIND "${combined}" "${expected_text}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${name}: missing '${expected_text}' in '${combined}'")
  endif()
endfunction()

check_case("direct read" 0 "alpha" tool read "${input_file}")
check_case("long debug" 0 "alpha" --debug tool read "${input_file}")
check_case("short debug" 0 "alpha" -d tool read "${input_file}")
check_case("empty tool list" 1 "Tool is disabled: read" --tools= tool read "${input_file}")
check_case("signed unknown tool" 0 "alpha" --tools "+unknown" tool read "${input_file}")
check_case("mixed CLI list" 1 "Invalid tool selection list" --tools "read,+grep" tool read "${input_file}")
check_case("no tools alias" 1 "Tool is disabled: read" -nt tool read "${input_file}")
check_case("no builtin tools alias" 1 "Tool is disabled: read" -nbt tool read "${input_file}")
check_case("exclude tools alias" 1 "Tool is disabled: read" -xt read tool read "${input_file}")
check_case("text mode" 0 "alpha" --mode text tool read "${input_file}")
check_case("invalid mode" 1 "Invalid mode" --mode yaml tool read "${input_file}")
check_case("rpc mode" 1 "RPC mode" --mode rpc tool read "${input_file}")
check_case("fork conflict" 1 "--fork cannot be combined with --continue" --fork source --continue tool read "${input_file}")
check_case("session id conflict" 1 "--session-id cannot be combined with --session" --session-id valid_id --session source tool read "${input_file}")
check_case("invalid session id" 1 "Session id must be non-empty" --session-id bad/id tool read "${input_file}")

# A non-array settings value is an empty default selection.
file(WRITE "${config_file}" "{\"defaultTools\":\"read\"}\n")
check_case("non-array defaultTools" 1 "Tool is disabled: read" -C "${config_file}" tool read "${input_file}")
# Non-string entries are ignored; a plain string enables read.
file(WRITE "${config_file}" "{\"defaultTools\":[1,\"read\"]}\n")
check_case("mixed defaultTools" 0 "alpha" -C "${config_file}" tool read "${input_file}")
# Settings names are exact, not CLI wildcards.
file(WRITE "${config_file}" "{\"defaultTools\":[\"r*\"]}\n")
check_case("exact defaultTools name" 1 "Tool is disabled: read" -C "${config_file}" tool read "${input_file}")
file(WRITE "${config_file}" "{\"defaultTools\":[\"+r*\"]}\n")
check_case("signed wildcard defaultTools" 0 "alpha" -C "${config_file}" tool read "${input_file}")
file(WRITE "${config_file}" "{\"defaultTools\":[]}\n")
check_case("empty defaultTools" 1 "Tool is disabled: read" -C "${config_file}" tool read "${input_file}")
file(WRITE "${config_file}" "{\"defaultTools\":[\"read\",\"+grep\"]}\n")
check_case("plain and signed defaultTools" 0 "alpha" -C "${config_file}" tool read "${input_file}")

file(REMOVE_RECURSE "${test_dir}")
