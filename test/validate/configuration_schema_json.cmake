cmake_minimum_required(VERSION 3.19)

foreach(name IN ITEMS CLI SCHEMA TEST_WORKDIR)
  if(NOT DEFINED ${name})
    message(FATAL_ERROR "Missing test argument: ${name}")
  endif()
endforeach()

file(MAKE_DIRECTORY "${TEST_WORKDIR}")

# Check both the JSON envelope and the specific schema error for each fixture.
set(cases
  [=[extension|{"extension": [42]}|/extension/0|/properties/extension/oneOf/1/items/type]=]
  [=[rule|{"lint": {"rules": [{"topLevel": true}]}}|/lint/rules/0|/properties/lint/properties/rules/items/oneOf/1/required]=]
  [=[resolve|{"resolve": {"https://example.com/schema": 42}}|/resolve/https:~1~1example.com~1schema|/properties/resolve/additionalProperties/type]=]
  [=[ignore|{"ignore": "drafts"}|/ignore|/properties/ignore/type]=]
)

foreach(case IN LISTS cases)
  string(REPLACE "|" ";" fields "${case}")
  list(GET fields 0 name)
  list(GET fields 1 input_json)
  list(GET fields 2 expected_instance)
  list(GET fields 3 expected_keyword)
  set(input "${TEST_WORKDIR}/${name}.json")
  file(WRITE "${input}" "${input_json}\n")

  execute_process(
    COMMAND "${CLI}" validate "${SCHEMA}" "${input}" --json
    WORKING_DIRECTORY "${TEST_WORKDIR}"
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE output
    ERROR_VARIABLE stderr)

  if(NOT "${exit_code}" STREQUAL "2")
    message(FATAL_ERROR "${name}: expected exit 2, got ${exit_code}\n${output}\n${stderr}")
  endif()

  string(JSON valid ERROR_VARIABLE json_error GET "${output}" valid)
  if(json_error OR NOT valid STREQUAL "OFF")
    message(FATAL_ERROR "${name}: expected JSON valid=false\n${output}")
  endif()

  string(JSON count ERROR_VARIABLE json_error LENGTH "${output}" errors)
  if(json_error OR count LESS 1)
    message(FATAL_ERROR "${name}: missing JSON errors\n${output}")
  endif()

  set(found FALSE)
  math(EXPR last "${count} - 1")
  foreach(index RANGE 0 ${last})
    string(JSON location ERROR_VARIABLE location_error GET "${output}" errors ${index} instanceLocation)
    string(JSON keyword ERROR_VARIABLE keyword_error GET "${output}" errors ${index} keywordLocation)
    if(NOT location_error AND NOT keyword_error AND
       location STREQUAL expected_instance AND keyword STREQUAL expected_keyword)
      set(found TRUE)
    endif()
  endforeach()

  if(NOT found)
    message(FATAL_ERROR "${name}: missing JSON error ${expected_instance} / ${expected_keyword}\n${output}")
  endif()
endforeach()
