function(sourcemeta_target_clang_format_attempt_install)
  cmake_parse_arguments(SOURCEMETA_TARGET_CLANG_FORMAT_ATTEMPT_INSTALL "" "OUTPUT_DIRECTORY" "" ${ARGN})
  if(NOT SOURCEMETA_TARGET_CLANG_FORMAT_ATTEMPT_INSTALL_OUTPUT_DIRECTORY)
    message(FATAL_ERROR "You must pass the output directory in the OUTPUT_DIRECTORY option")
  endif()

  # See https://pypi.org/project/clang-format/
  set(CLANG_FORMAT_BINARY_VERSION "23.1.5")
  set(CLANG_FORMAT_BINARY_Windows_AMD64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_FORMAT_BINARY_MSYS_x86_64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_FORMAT_BINARY_Darwin_arm64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-macosx_11_0_arm64.whl")
  set(CLANG_FORMAT_BINARY_Darwin_x86_64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-macosx_10_9_x86_64.whl")
  set(CLANG_FORMAT_BINARY_Linux_aarch64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-manylinux_2_26_aarch64.manylinux_2_28_aarch64.whl")
  set(CLANG_FORMAT_BINARY_Linux_x86_64 "clang_format-${CLANG_FORMAT_BINARY_VERSION}-py2.py3-none-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Windows_AMD64 "7b/67/b91fb3483ca5cdb468fa5e72d836736de5ec29154cc3f58718de6192bc12")
  set(CLANG_FORMAT_BINARY_CHECKSUM_MSYS_x86_64 "7b/67/b91fb3483ca5cdb468fa5e72d836736de5ec29154cc3f58718de6192bc12")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Darwin_arm64 "0a/a9/3a17b3eac861ae4d67dd1bed59672028ac66007da056691553ab6cfa1be5")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Darwin_x86_64 "61/b0/a1d8cd44d504469b4e11d39bb56b7201f8680cbf611d22c8aa3b29cc57fd")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Linux_aarch64 "24/6c/ecb0739fb3f1798098f4b63c0e22aa0fd5a1d639f3ae4235f8155935a1ef")
  set(CLANG_FORMAT_BINARY_CHECKSUM_Linux_x86_64 "0e/cc/06adcfb7dfaea4d2c1929202021d4afcdc26915dc75fc0c72d63855da553")
  # What the download is compared against once it arrives
  set(CLANG_FORMAT_BINARY_SHA256_Windows_AMD64 "18a4a1a698dd52ed4e288c97d99e93910f8f9d0128b266f65021ecf39c85d034")
  set(CLANG_FORMAT_BINARY_SHA256_MSYS_x86_64 "18a4a1a698dd52ed4e288c97d99e93910f8f9d0128b266f65021ecf39c85d034")
  set(CLANG_FORMAT_BINARY_SHA256_Darwin_arm64 "3fb740335d939dd02252cd5075050fc8858466b16cf9c1efa2f52da3baa816a7")
  set(CLANG_FORMAT_BINARY_SHA256_Darwin_x86_64 "32ec7498f9f1672dff2e65624cf317a1fd64e48a4f582d6c172d440c511bff00")
  set(CLANG_FORMAT_BINARY_SHA256_Linux_aarch64 "e8037e12eae19a9779e01ca6719b8d7f6a939ade8869b061912551c9748a27ad")
  set(CLANG_FORMAT_BINARY_SHA256_Linux_x86_64 "d97ce49911ba8c89ef3f3c0735a9c7818e4780ab4812c67d1c5fcd829d16ae52")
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
