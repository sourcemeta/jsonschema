function(sourcemeta_clang_tidy_attempt_install)
  cmake_parse_arguments(SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_INSTALL "" "OUTPUT_DIRECTORY" "" ${ARGN})
  if(NOT SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_INSTALL_OUTPUT_DIRECTORY)
    message(FATAL_ERROR "You must pass the output directory in the OUTPUT_DIRECTORY option")
  endif()

  # See https://pypi.org/project/clang-tidy/
  set(CLANG_TIDY_BINARY_VERSION "23.1.6")
  set(CLANG_TIDY_BINARY_Windows_AMD64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_TIDY_BINARY_MSYS_x86_64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-win_amd64.whl")
  set(CLANG_TIDY_BINARY_Darwin_arm64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-macosx_11_0_arm64.whl")
  set(CLANG_TIDY_BINARY_Darwin_x86_64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-macosx_10_9_x86_64.whl")
  set(CLANG_TIDY_BINARY_Linux_aarch64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-manylinux_2_26_aarch64.manylinux_2_28_aarch64.whl")
  set(CLANG_TIDY_BINARY_Linux_x86_64 "clang_tidy-${CLANG_TIDY_BINARY_VERSION}-py2.py3-none-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl")
  set(CLANG_TIDY_BINARY_CHECKSUM_Windows_AMD64 "d8/37/dd83c3e26e6ea9a10f1060d598fa12803d7e4263af94da49cf8c3d785d6c")
  set(CLANG_TIDY_BINARY_CHECKSUM_MSYS_x86_64 "d8/37/dd83c3e26e6ea9a10f1060d598fa12803d7e4263af94da49cf8c3d785d6c")
  set(CLANG_TIDY_BINARY_CHECKSUM_Darwin_arm64 "cb/ea/08f29f3c067d8383d7476ea1f9aa8cfac688db6fcc221db691c51d0097e2")
  set(CLANG_TIDY_BINARY_CHECKSUM_Darwin_x86_64 "62/00/87f457e4baaeeb66996682c4b1f0176f97f6fb95f1347427c635c15f0ad5")
  set(CLANG_TIDY_BINARY_CHECKSUM_Linux_aarch64 "96/b9/2e07223c7e220f4e086edf95fd1abbb4efa865eb10ae72a102e45f9c80ed")
  set(CLANG_TIDY_BINARY_CHECKSUM_Linux_x86_64 "d1/d9/83dc1968924a0b4034baa46cdca85fa7a3bff6bcd0b273c5b99897691138")
  # What the download is compared against once it arrives
  set(CLANG_TIDY_BINARY_SHA256_Windows_AMD64 "2fdc2d8cac90edfde0b6fbd74237d5d26117ddc94fa214b41dda38a03a19cff7")
  set(CLANG_TIDY_BINARY_SHA256_MSYS_x86_64 "2fdc2d8cac90edfde0b6fbd74237d5d26117ddc94fa214b41dda38a03a19cff7")
  set(CLANG_TIDY_BINARY_SHA256_Darwin_arm64 "6ca7a3dea2825724aa321106aee412c880a1ec9c433557eefba1c5baa9e378d2")
  set(CLANG_TIDY_BINARY_SHA256_Darwin_x86_64 "4b965953155b255b6ca06fc0bdfc716e147843290b354026284914f38eea2c11")
  set(CLANG_TIDY_BINARY_SHA256_Linux_aarch64 "25d5cb0deaab77b428b6bd0ed62c0427f4dcc48b5d1dfe8e1591302d782ca900")
  set(CLANG_TIDY_BINARY_SHA256_Linux_x86_64 "d1e5374190dec5976901dde4881eba7a11ce38f3c65b84c5364ac59f26ff042d")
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

  # TODO: Support Windows too
  #
  # A shared build compiles the same sources as a static one, differing only in
  # linkage, so analysing both finds the same things twice at full price
  if(SOURCEMETA_COMPILER_LLVM AND NOT BUILD_SHARED_LIBS)
    message(STATUS "Enabling ClangTidy alongside compilation for target ${SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_ENABLE_TARGET}")
  else()
    return()
  endif()

  set(CLANG_TIDY_CONFIG "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/clang-tidy.yaml")

  # The cached setup names the configuration file, so a build directory
  # configured before that file was renamed holds a path that is no longer
  # there, and every analysed target fails on it until the entry is recomputed
  if(SOURCEMETA_CXX_CLANG_TIDY)
    string(FIND "${SOURCEMETA_CXX_CLANG_TIDY}" "${CLANG_TIDY_CONFIG}"
        CLANG_TIDY_CONFIG_POSITION)
    if(CLANG_TIDY_CONFIG_POSITION EQUAL -1)
      unset(SOURCEMETA_CXX_CLANG_TIDY CACHE)
      unset(CLANG_TIDY_BIN CACHE)
    endif()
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

    set(CLANG_TIDY_INVOCATION
        "${CLANG_TIDY_BIN};--config-file=${CLANG_TIDY_CONFIG};-header-filter=${PROJECT_SOURCE_DIR}/src/*")

    # Everywhere else the tool finds the platform headers the same way the
    # compiler does, while here they sit behind a path only the developer
    # tools know, and without it every standard header goes missing
    if(APPLE)
      execute_process(COMMAND xcrun --show-sdk-path
          OUTPUT_VARIABLE MACOSX_SDK_PATH OUTPUT_STRIP_TRAILING_WHITESPACE)
      list(APPEND CLANG_TIDY_INVOCATION
          "--extra-arg=-isysroot" "--extra-arg=${MACOSX_SDK_PATH}")
    endif()

    set(SOURCEMETA_CXX_CLANG_TIDY "${CLANG_TIDY_INVOCATION}"
        CACHE STRING "CXX_CLANG_TIDY")
  endif()

  # This sits outside the cache guard above so that every target composes its
  # own arguments rather than freezing the first target's into the cache
  set(TARGET_CLANG_TIDY "${SOURCEMETA_CXX_CLANG_TIDY}")

  # This tool bundles a newer compiler than the ones this project builds with,
  # and reports a counter macro that third-party headers have long relied on as
  # a feature of a language revision that is yet to be released
  list(APPEND TARGET_CLANG_TIDY "--extra-arg=-Wno-c2y-extensions")

  # The rules this project states in its configuration file are matched out of
  # that file rather than compiled into the tool, which is still an opt-in.
  # This sits alongside the arguments above rather than in the cache, so that
  # an already configured build directory picks it up without being reset
  list(APPEND TARGET_CLANG_TIDY "--experimental-custom-checks")

  set_target_properties("${SOURCEMETA_TARGET_CLANG_TIDY_ATTEMPT_ENABLE_TARGET}"
    PROPERTIES CXX_CLANG_TIDY "${TARGET_CLANG_TIDY}")
endfunction()
