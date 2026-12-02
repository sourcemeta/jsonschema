function(sourcemeta_target_clang_format_attempt_install)
  cmake_parse_arguments(SOURCEMETA_TARGET_CLANG_FORMAT_ATTEMPT_INSTALL "" "OUTPUT_DIRECTORY" "" ${ARGN})
  if(NOT SOURCEMETA_TARGET_CLANG_FORMAT_ATTEMPT_INSTALL_OUTPUT_DIRECTORY)
    message(FATAL_ERROR "You must pass the output directory in the OUTPUT_DIRECTORY option")
  endif()

  # See https://pypi.org/project/clang-format/
  set(CLANG_FORMAT_BINARY_VERSION "20.1.6")
  set(CLANG_FORMAT_BINARY_Windows_AMD64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_FORMAT_BINARY_MSYS_x86_64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_FORMAT_BINARY_Darwin_arm64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-macosx_11_0_arm64.whl")
  set(CLANG_FORMAT_BINARY_Darwin_x86_64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-macosx_10_9_x86_64.whl")
  set(CLANG_FORMAT_BINARY_Linux_aarch64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-manylinux_2_17_aarch64.manylinux2014_aarch64.whl")
  set(CLANG_FORMAT_BINARY_Linux_x86_64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-manylinux_2_17_x86_64.manylinux2014_x86_64.whl")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Windows_AMD64 "76/d0/2781f7699ce9ff1f5f9035d30cdb4c46f40b6acf191e0100543c289f46be")
  set(CLANG_FORMAT_BINARY_CHECKSUM_MSYS_x86_64 "76/d0/2781f7699ce9ff1f5f9035d30cdb4c46f40b6acf191e0100543c289f46be")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Darwin_arm64 "fd/27/171dcef3288369bc0f7034307cebc6ea5d9a2b03d44e5cfa5a218f0e4f53")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Darwin_x86_64 "ac/f7/01502ff0869985df8b47ae62cdace425f02dfcd61b463a046f873ad5d2e2")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Linux_aarch64 "b1/51/2a0f401f5a5e27f97b8ebfed6ca9c4ccc2809cabafa2f97c7ac8e5b0d882")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Linux_x86_64 "b9/5e/7713e11945fa8018589e37a60052a1b1a2485be2292fcf382d154231eab6")
  # What the download is compared against once it arrives
  set(CLANG_FORMAT_BINARY_SHA256_Windows_AMD64 "11530ff352c64176ba4297ad398452d9fcd442b4a8bb2a804cc7915bc94b96e1")
  set(CLANG_FORMAT_BINARY_SHA256_MSYS_x86_64 "11530ff352c64176ba4297ad398452d9fcd442b4a8bb2a804cc7915bc94b96e1")
  set(CLANG_FORMAT_BINARY_SHA256_Darwin_arm64 "bfc4a9922ee1f7c0ec5a8250cb72e755a1ddc73e5d50866efe00561be6fc69eb")
  set(CLANG_FORMAT_BINARY_SHA256_Darwin_x86_64 "8ce12618431d8955026c30a2d19a3ae9ddc6d918ad24a4e00a10f8f130454469")
  set(CLANG_FORMAT_BINARY_SHA256_Linux_aarch64 "8ce920b103447d21ff44d41a7ad412794bde1b737426a126c8ab141f00bbfba8")
  set(CLANG_FORMAT_BINARY_SHA256_Linux_x86_64 "0ea008a20951527d35a1e2b8febdca3c47c6f8e9a1bd174601c891e20053ef2e")
  set(CLANG_FORMAT_BINARY_NAME_Windows_AMD64 "clang-format.exe")
  set(CLANG_FORMAT_BINARY_NAME_MSYS_x86_64 "clang-format.exe")
  set(CLANG_FORMAT_BINARY_NAME_Darwin_arm64 "clang-format")
  set(CLANG_FORMAT_BINARY_NAME_Darwin_x86_64 "clang-format")
  set(CLANG_FORMAT_BINARY_NAME_Linux_aarch64 "clang-format")
  set(CLANG_FORMAT_BINARY_NAME_Linux_x86_64 "clang-format")

  # Determine the pre-built binary URL
  string(REPLACE "." "_" CLANG_FORMAT_BINARY_SYSTEM "${CMAKE_SYSTEM_NAME}")
  string(REPLACE "." "_" CLANG_FORMAT_BINARY_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
  set(CLANG_FORMAT_BINARY_URL_VAR "CLANG_FORMAT_BINARY_${CLANG_FORMAT_BINARY_SYSTEM}_${CLANG_FORMAT_BINARY_ARCH}")
  set(CLANG_FORMAT_BINARY_CHECKSUM_VAR "CLANG_FORMAT_BINARY_CHECKSUM_${CLANG_FORMAT_BINARY_SYSTEM}_${CLANG_FORMAT_BINARY_ARCH}")
  set(CLANG_FORMAT_BINARY_SHA256_VAR "CLANG_FORMAT_BINARY_SHA256_${CLANG_FORMAT_BINARY_SYSTEM}_${CLANG_FORMAT_BINARY_ARCH}")
  set(CLANG_FORMAT_BINARY_NAME_VAR "CLANG_FORMAT_BINARY_NAME_${CLANG_FORMAT_BINARY_SYSTEM}_${CLANG_FORMAT_BINARY_ARCH}")
  if(NOT DEFINED ${CLANG_FORMAT_BINARY_URL_VAR} OR "${${CLANG_FORMAT_BINARY_URL_VAR}}" STREQUAL "")
    message(WARNING "Skipping `clang-format` download. No known pre-build binary URL")
    return()
  elseif(NOT DEFINED ${CLANG_FORMAT_BINARY_CHECKSUM_VAR} OR "${${CLANG_FORMAT_BINARY_CHECKSUM_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `clang-format` pre-build binary checksum")
  elseif(NOT DEFINED ${CLANG_FORMAT_BINARY_SHA256_VAR} OR "${${CLANG_FORMAT_BINARY_SHA256_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `clang-format` pre-build binary digest")
  elseif(NOT DEFINED ${CLANG_FORMAT_BINARY_NAME_VAR} OR "${${CLANG_FORMAT_BINARY_NAME_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `clang-format` pre-build binary name")
  endif()
  set(CLANG_FORMAT_BINARY_URL "https://files.pythonhosted.org/packages/${${CLANG_FORMAT_BINARY_CHECKSUM_VAR}}/${${CLANG_FORMAT_BINARY_URL_VAR}}")

  sourcemeta_external_binary(
    NAME "clang-format"
    URL "${CLANG_FORMAT_BINARY_URL}"
    SHA256 "${${CLANG_FORMAT_BINARY_SHA256_VAR}}"
    OUTPUT_DIRECTORY "${SOURCEMETA_TARGET_CLANG_FORMAT_ATTEMPT_INSTALL_OUTPUT_DIRECTORY}"
    BINARY "${${CLANG_FORMAT_BINARY_NAME_VAR}}"
    ARCHIVE_BINARY "clang_format/data/bin/${${CLANG_FORMAT_BINARY_NAME_VAR}}")
endfunction()

function(sourcemeta_target_clang_format)
  cmake_parse_arguments(SOURCEMETA_TARGET_CLANG_FORMAT "REQUIRED" "" "SOURCES" ${ARGN})
  sourcemeta_target_clang_format_attempt_install(OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")

  # Only the binary installed above counts, so that every machine formats with
  # the same version rather than with whatever happens to sit on the path
  if(SOURCEMETA_TARGET_CLANG_FORMAT_REQUIRED)
    find_program(CLANG_FORMAT_BIN NAMES clang-format NO_DEFAULT_PATH
      PATHS "${CMAKE_CURRENT_BINARY_DIR}/bin" REQUIRED)
  else()
    find_program(CLANG_FORMAT_BIN NAMES clang-format NO_DEFAULT_PATH
      PATHS "${CMAKE_CURRENT_BINARY_DIR}/bin")
  endif()

  # This covers the empty list too
  if(NOT SOURCEMETA_TARGET_CLANG_FORMAT_SOURCES)
    message(FATAL_ERROR "You must pass file globs to format in the SOURCES option")
  endif()
  file(GLOB_RECURSE SOURCEMETA_TARGET_CLANG_FORMAT_FILES
    ${SOURCEMETA_TARGET_CLANG_FORMAT_SOURCES})

  # Fail fast rather than silently skipping formatting, since batching an empty
  # file list would otherwise produce targets that do nothing but succeed
  if(NOT SOURCEMETA_TARGET_CLANG_FORMAT_FILES)
    message(FATAL_ERROR "The ClangFormat file globs did not match any files")
  endif()

  set(CLANG_FORMAT_CONFIG "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/clang-format.json")
  if(CMAKE_SYSTEM_NAME STREQUAL "MSYS")
    # Because `clang-format` is typically a Windows `.exe`, transform the path accordingly
    execute_process(COMMAND cygpath -w "${CLANG_FORMAT_CONFIG}"
      OUTPUT_VARIABLE CLANG_FORMAT_CONFIG OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()

  if(CLANG_FORMAT_BIN)
    message(STATUS "Using `clang-format` from ${CLANG_FORMAT_BIN}")

    # Invoke `clang-format` over the files in batches whose combined argument
    # length is bounded well below the operating system command-line length
    # limit (notably the Windows `CreateProcess` limit of around 32767
    # characters), so the command stays runnable however many sources exist and
    # however long their paths are
    set(SOURCEMETA_CLANG_FORMAT_BATCH_LIMIT 8000)
    set(SOURCEMETA_CLANG_FORMAT_COMMANDS)
    set(SOURCEMETA_CLANG_FORMAT_TEST_COMMANDS)
    set(SOURCEMETA_CLANG_FORMAT_BATCH)
    set(SOURCEMETA_CLANG_FORMAT_BATCH_LENGTH 0)
    foreach(SOURCEMETA_CLANG_FORMAT_FILE IN LISTS
        SOURCEMETA_TARGET_CLANG_FORMAT_FILES)
      string(LENGTH "${SOURCEMETA_CLANG_FORMAT_FILE}"
        SOURCEMETA_CLANG_FORMAT_FILE_LENGTH)
      math(EXPR SOURCEMETA_CLANG_FORMAT_NEXT_LENGTH
        "${SOURCEMETA_CLANG_FORMAT_BATCH_LENGTH} + ${SOURCEMETA_CLANG_FORMAT_FILE_LENGTH} + 1")
      # Flush the current batch before it would cross the bound, keeping at
      # least one file per batch so an unusually long path still makes progress
      if(SOURCEMETA_CLANG_FORMAT_BATCH AND SOURCEMETA_CLANG_FORMAT_NEXT_LENGTH
          GREATER SOURCEMETA_CLANG_FORMAT_BATCH_LIMIT)
        list(APPEND SOURCEMETA_CLANG_FORMAT_COMMANDS
          COMMAND "${CLANG_FORMAT_BIN}" "--style=file:${CLANG_FORMAT_CONFIG}"
            -i ${SOURCEMETA_CLANG_FORMAT_BATCH})
        list(APPEND SOURCEMETA_CLANG_FORMAT_TEST_COMMANDS
          COMMAND "${CLANG_FORMAT_BIN}" "--style=file:${CLANG_FORMAT_CONFIG}"
            --dry-run -Werror -i ${SOURCEMETA_CLANG_FORMAT_BATCH})
        set(SOURCEMETA_CLANG_FORMAT_BATCH)
        set(SOURCEMETA_CLANG_FORMAT_BATCH_LENGTH 0)
      endif()
      list(APPEND SOURCEMETA_CLANG_FORMAT_BATCH "${SOURCEMETA_CLANG_FORMAT_FILE}")
      math(EXPR SOURCEMETA_CLANG_FORMAT_BATCH_LENGTH
        "${SOURCEMETA_CLANG_FORMAT_BATCH_LENGTH} + ${SOURCEMETA_CLANG_FORMAT_FILE_LENGTH} + 1")
    endforeach()
    if(SOURCEMETA_CLANG_FORMAT_BATCH)
      list(APPEND SOURCEMETA_CLANG_FORMAT_COMMANDS
        COMMAND "${CLANG_FORMAT_BIN}" "--style=file:${CLANG_FORMAT_CONFIG}"
          -i ${SOURCEMETA_CLANG_FORMAT_BATCH})
      list(APPEND SOURCEMETA_CLANG_FORMAT_TEST_COMMANDS
        COMMAND "${CLANG_FORMAT_BIN}" "--style=file:${CLANG_FORMAT_CONFIG}"
          --dry-run -Werror -i ${SOURCEMETA_CLANG_FORMAT_BATCH})
    endif()

    add_custom_target(clang_format
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
      VERBATIM
      ${SOURCEMETA_CLANG_FORMAT_COMMANDS}
      COMMENT "Formatting sources using ClangFormat")
    add_custom_target(clang_format_test
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
      VERBATIM
      ${SOURCEMETA_CLANG_FORMAT_TEST_COMMANDS}
      COMMENT "Checking for ClangFormat compliance")
  else()
    add_custom_target(clang_format
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
      VERBATIM
      COMMAND "${CMAKE_COMMAND}" -E echo "Could not locate ClangFormat"
      COMMAND "${CMAKE_COMMAND}" -E false)
    add_custom_target(clang_format_test
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
      VERBATIM
      COMMAND "${CMAKE_COMMAND}" -E echo "Could not locate ClangFormat"
      COMMAND "${CMAKE_COMMAND}" -E false)
  endif()

  set_target_properties(clang_format clang_format_test PROPERTIES FOLDER "Formatting")
endfunction()
