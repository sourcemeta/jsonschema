function(sourcemeta_clang_tidy_attempt_install)
  cmake_parse_arguments(SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_INSTALL "" "OUTPUT_DIRECTORY" "" ${ARGN})
  if(NOT SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_INSTALL_OUTPUT_DIRECTORY)
    message(FATAL_ERROR "You must pass the output directory in the OUTPUT_DIRECTORY option")
  endif()

  # See https://pypi.org/project/clang-tidy/
  set(CLANG_TIDY_BINARY_VERSION "22.1.7")
  set(CLANG_TIDY_BINARY_Windows_AMD64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_TIDY_BINARY_MSYS_x86_64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_TIDY_BINARY_Darwin_arm64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-macosx_11_0_arm64.whl")
  set(CLANG_TIDY_BINARY_Darwin_x86_64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-macosx_10_9_x86_64.whl")
  set(CLANG_TIDY_BINARY_Linux_aarch64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-manylinux_2_26_aarch64.manylinux_2_28_aarch64.whl")
  set(CLANG_TIDY_BINARY_Linux_x86_64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl")
  set(CLANG_TIDY_BINARY_CHECKSUM_Windows_AMD64 "51/9b/755d77e51e8aebd03e287dc19727d5c4ca286fd419ff4cf5bd904f7b0366")
  set(CLANG_TIDY_BINARY_CHECKSUM_MSYS_x86_64 "51/9b/755d77e51e8aebd03e287dc19727d5c4ca286fd419ff4cf5bd904f7b0366")
  set(CLANG_TIDY_BINARY_CHECKSUM_Darwin_arm64 "e2/eb/bd4179187eb12348350d9de3a3124fb1466f0fd5ff33619ed45575752683")
  set(CLANG_TIDY_BINARY_CHECKSUM_Darwin_x86_64 "bc/4e/de59bc2bda314fa0622b967d0542e16c78e156038827422740fc9749a3b0")
  set(CLANG_TIDY_BINARY_CHECKSUM_Linux_aarch64 "27/8d/f21976010dfd1746d5eac80bccaa364f56df61ab968c6d9279513e21f945")
  set(CLANG_TIDY_BINARY_CHECKSUM_Linux_x86_64 "43/69/3be98747ee4e8aedcfc4525a8e0c1576118bcd4de9a560d84a2a398158ce")
  # What the download is compared against once it arrives
  set(CLANG_TIDY_BINARY_SHA256_Windows_AMD64 "3c135de4bde262938d9b66d578b42bebfa253503d5f8736a8338bfd316895b6a")
  set(CLANG_TIDY_BINARY_SHA256_MSYS_x86_64 "3c135de4bde262938d9b66d578b42bebfa253503d5f8736a8338bfd316895b6a")
  set(CLANG_TIDY_BINARY_SHA256_Darwin_arm64 "bfa4279c8f3c790c3f4d7b8ba250fd08d8b42442cb01eb7b3655d3921ad4f047")
  set(CLANG_TIDY_BINARY_SHA256_Darwin_x86_64 "37094b7f8606b6d9eeff4d9b4ff5423791e891ffdffb57c60218da4231dea0d1")
  set(CLANG_TIDY_BINARY_SHA256_Linux_aarch64 "ccefb0832dbac7ee3cf17677f429d1b868c49542879a020991139ecd980e0727")
  set(CLANG_TIDY_BINARY_SHA256_Linux_x86_64 "cff22f68ae7a3d8bf1b99ed77b9b81f8027f093c3e7b02f1d31dab76e0761433")
  set(CLANG_TIDY_BINARY_NAME_Windows_AMD64 "clang-tidy.exe")
  set(CLANG_TIDY_BINARY_NAME_MSYS_x86_64 "clang-tidy.exe")
  set(CLANG_TIDY_BINARY_NAME_Darwin_arm64 "clang-tidy")
  set(CLANG_TIDY_BINARY_NAME_Darwin_x86_64 "clang-tidy")
  set(CLANG_TIDY_BINARY_NAME_Linux_aarch64 "clang-tidy")
  set(CLANG_TIDY_BINARY_NAME_Linux_x86_64 "clang-tidy")

  # Determine the pre-built binary URL
  string(REPLACE "." "_" CLANG_TIDY_BINARY_SYSTEM "${CMAKE_SYSTEM_NAME}")
  string(REPLACE "." "_" CLANG_TIDY_BINARY_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
  set(CLANG_TIDY_BINARY_URL_VAR "CLANG_TIDY_BINARY_${CLANG_TIDY_BINARY_SYSTEM}_${CLANG_TIDY_BINARY_ARCH}")
  set(CLANG_TIDY_BINARY_CHECKSUM_VAR "CLANG_TIDY_BINARY_CHECKSUM_${CLANG_TIDY_BINARY_SYSTEM}_${CLANG_TIDY_BINARY_ARCH}")
  set(CLANG_TIDY_BINARY_SHA256_VAR "CLANG_TIDY_BINARY_SHA256_${CLANG_TIDY_BINARY_SYSTEM}_${CLANG_TIDY_BINARY_ARCH}")
  set(CLANG_TIDY_BINARY_NAME_VAR "CLANG_TIDY_BINARY_NAME_${CLANG_TIDY_BINARY_SYSTEM}_${CLANG_TIDY_BINARY_ARCH}")
  if(NOT DEFINED ${CLANG_TIDY_BINARY_URL_VAR} OR "${${CLANG_TIDY_BINARY_URL_VAR}}" STREQUAL "")
    message(WARNING "Skipping `clang-tidy` download. No known pre-build binary URL")
    return()
  elseif(NOT DEFINED ${CLANG_TIDY_BINARY_CHECKSUM_VAR} OR "${${CLANG_TIDY_BINARY_CHECKSUM_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `clang-tidy` pre-build binary checksum")
  elseif(NOT DEFINED ${CLANG_TIDY_BINARY_SHA256_VAR} OR "${${CLANG_TIDY_BINARY_SHA256_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `clang-tidy` pre-build binary digest")
  elseif(NOT DEFINED ${CLANG_TIDY_BINARY_NAME_VAR} OR "${${CLANG_TIDY_BINARY_NAME_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `clang-tidy` pre-build binary name")
  endif()
  set(CLANG_TIDY_BINARY_URL "https://files.pythonhosted.org/packages/${${CLANG_TIDY_BINARY_CHECKSUM_VAR}}/${${CLANG_TIDY_BINARY_URL_VAR}}")

  # The resource directory that ships in the wheel is installed alongside the
  # binary, replicating the upstream layout so that the tool discovers its own
  # matching built-in headers. Otherwise it falls back to the system compiler
  # resource directory, which breaks whenever that compiler is newer than the
  # tool's own front-end
  get_filename_component(CLANG_TIDY_BINARY_ROOT
      "${SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_INSTALL_OUTPUT_DIRECTORY}" DIRECTORY)

  sourcemeta_external_binary(
    NAME "clang-tidy"
    URL "${CLANG_TIDY_BINARY_URL}"
    SHA256 "${${CLANG_TIDY_BINARY_SHA256_VAR}}"
    OUTPUT_DIRECTORY "${SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_INSTALL_OUTPUT_DIRECTORY}"
    BINARY "${${CLANG_TIDY_BINARY_NAME_VAR}}"
    ARCHIVE_BINARY "clang_tidy/data/bin/${${CLANG_TIDY_BINARY_NAME_VAR}}"
    ARCHIVE_DIRECTORIES "clang_tidy/data/lib"
    DIRECTORY_DESTINATION "${CLANG_TIDY_BINARY_ROOT}")
endfunction()

function(sourcemeta_clang_tidy_attempt_enable)
  cmake_parse_arguments(SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_ENABLE "" "TARGET" "" ${ARGN})
  if(NOT SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_ENABLE_TARGET)
    message(FATAL_ERROR "You must pass the target name using the TARGET option")
  endif()

  # Whether to analyse at all is the caller's to decide, while whether this
  # project can is decided here. A project that vendors this without declaring
  # the option keeps the behaviour it had before the option existed, so only an
  # explicit refusal turns the tool off
  if(DEFINED SOURCEMETA_CORE_CLANG_TIDY AND NOT SOURCEMETA_CORE_CLANG_TIDY)
    return()
  endif()

  # TODO: Support other platforms too, like Linux
  #
  # A shared build compiles the same sources as a static one, differing only in
  # linkage, so analysing both finds the same things twice at full price
  if(APPLE AND SOURCEMETA_COMPILER_LLVM AND NOT BUILD_SHARED_LIBS)
    message(STATUS "Enabling ClangTidy alongside compilation for target ${SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_ENABLE_TARGET}")
  else()
    return()
  endif()

  # We rely on this cache variable to not pre-compute the ClangTidy
  # setup over and over again for every single target
  if(NOT SOURCEMETA_CXX_CLANG_TIDY)
    sourcemeta_clang_tidy_attempt_install(
      OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
    find_program(CLANG_TIDY_BIN NAMES clang-tidy
        NO_DEFAULT_PATH
        PATHS "${PROJECT_BINARY_DIR}/bin"
        REQUIRED)

    set(CLANG_TIDY_CONFIG "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/clang-tidy.json")
    execute_process(COMMAND xcrun --show-sdk-path
        OUTPUT_VARIABLE MACOSX_SDK_PATH OUTPUT_STRIP_TRAILING_WHITESPACE)

    set(SOURCEMETA_CXX_CLANG_TIDY
        "${CLANG_TIDY_BIN};--config-file=${CLANG_TIDY_CONFIG};-header-filter=${PROJECT_SOURCE_DIR}/src/*"
        "--extra-arg=-isysroot"
        "--extra-arg=${MACOSX_SDK_PATH}"
        CACHE STRING "CXX_CLANG_TIDY")
  endif()

  # This sits outside the cache guard above so that every target composes its
  # own arguments rather than freezing the first target's into the cache
  set(TARGET_CLANG_TIDY "${SOURCEMETA_CXX_CLANG_TIDY}")

  # This tool bundles a newer compiler than the ones this project builds with,
  # and reports a counter macro that third-party headers have long relied on as
  # a feature of a language revision that is yet to be released
  list(APPEND TARGET_CLANG_TIDY "--extra-arg=-Wno-c2y-extensions")

  set_target_properties("${SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_ENABLE_TARGET}"
    PROPERTIES CXX_CLANG_TIDY "${TARGET_CLANG_TIDY}")
endfunction()
