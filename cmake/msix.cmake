cmake_minimum_required(VERSION 3.16)
file(READ "${CMAKE_CURRENT_LIST_DIR}/../VERSION" PROJECT_VERSION)
string(STRIP "${PROJECT_VERSION}" PROJECT_VERSION)

set(OUTPUT_DIR "${CMAKE_CURRENT_LIST_DIR}/../build/out")
set(STAGING_DIR "${CMAKE_CURRENT_LIST_DIR}/../build/msix")
set(MSIX_DIR "${CMAKE_CURRENT_LIST_DIR}/../msix")

file(GLOB ZIP_PATH "${OUTPUT_DIR}/jsonschema-${PROJECT_VERSION}-*windows-x86_64.zip")
list(LENGTH ZIP_PATH ZIP_COUNT)
if(NOT ZIP_COUNT EQUAL 1)
  message(FATAL_ERROR "Expected exactly one Windows ZIP in ${OUTPUT_DIR}")
endif()
get_filename_component(PACKAGE_NAME "${ZIP_PATH}" NAME_WLE)

set(PROGRAM_FILES_X86 "ProgramFiles(x86)")
file(GLOB MAKEAPPX_CANDIDATES
  "$ENV{${PROGRAM_FILES_X86}}/Windows Kits/10/bin/*/x64/makeappx.exe")
if(NOT MAKEAPPX_CANDIDATES)
  message(FATAL_ERROR "Could not find makeappx.exe in the Windows SDK")
endif()
list(SORT MAKEAPPX_CANDIDATES COMPARE NATURAL ORDER DESCENDING)
list(GET MAKEAPPX_CANDIDATES 0 MAKEAPPX_BIN)
message(STATUS "Using ${MAKEAPPX_BIN}")

file(REMOVE_RECURSE "${STAGING_DIR}")
file(MAKE_DIRECTORY "${STAGING_DIR}")
file(ARCHIVE_EXTRACT INPUT "${ZIP_PATH}" DESTINATION "${STAGING_DIR}")
file(RENAME
  "${STAGING_DIR}/${PACKAGE_NAME}/bin/jsonschema.exe"
  "${STAGING_DIR}/jsonschema.exe")
file(REMOVE_RECURSE "${STAGING_DIR}/${PACKAGE_NAME}")

configure_file("${MSIX_DIR}/AppxManifest.xml.in"
  "${STAGING_DIR}/AppxManifest.xml" @ONLY)
file(COPY
  "${MSIX_DIR}/Square150x150Logo.png"
  "${MSIX_DIR}/Square44x44Logo.png"
  "${MSIX_DIR}/StoreLogo.png"
  DESTINATION "${STAGING_DIR}")

execute_process(
  COMMAND "${MAKEAPPX_BIN}" pack /o /d "${STAGING_DIR}"
    /p "${OUTPUT_DIR}/${PACKAGE_NAME}.msix"
  COMMAND_ERROR_IS_FATAL ANY)

message(STATUS "Package in: ${OUTPUT_DIR}/${PACKAGE_NAME}.msix")
