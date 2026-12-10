function(sourcemeta_ccache_attempt_install)
  cmake_parse_arguments(SOURCEMETA_CCACHE_ATTEMPT_INSTALL "" "OUTPUT_DIRECTORY" "" ${ARGN})
  if(NOT SOURCEMETA_CCACHE_ATTEMPT_INSTALL_OUTPUT_DIRECTORY)
    message(FATAL_ERROR "You must pass the output directory in the OUTPUT_DIRECTORY option")
  endif()

  # See https://github.com/ccache/ccache/releases
  set(CCACHE_BINARY_VERSION "4.14.4")
  set(CCACHE_BINARY_Windows_AMD64 "ccache-${CCACHE_BINARY_VERSION}-windows-x86_64.zip")
  set(CCACHE_BINARY_MSYS_x86_64 "ccache-${CCACHE_BINARY_VERSION}-windows-x86_64.zip")
  set(CCACHE_BINARY_Darwin_arm64 "ccache-${CCACHE_BINARY_VERSION}-darwin.tar.gz")
  set(CCACHE_BINARY_Darwin_x86_64 "ccache-${CCACHE_BINARY_VERSION}-darwin.tar.gz")
  set(CCACHE_BINARY_Linux_aarch64 "ccache-${CCACHE_BINARY_VERSION}-linux-aarch64-musl-static.tar.gz")
  set(CCACHE_BINARY_Linux_x86_64 "ccache-${CCACHE_BINARY_VERSION}-linux-x86_64-musl-static.tar.gz")
  set(CCACHE_BINARY_CHECKSUM_Windows_AMD64 "e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e")
  set(CCACHE_BINARY_CHECKSUM_MSYS_x86_64 "e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e")
  set(CCACHE_BINARY_CHECKSUM_Darwin_arm64 "de1429cbcd37d761c5b01153aa99f6f7df7b9a6796d0bd6661bea72782954c72")
  set(CCACHE_BINARY_CHECKSUM_Darwin_x86_64 "de1429cbcd37d761c5b01153aa99f6f7df7b9a6796d0bd6661bea72782954c72")
  set(CCACHE_BINARY_CHECKSUM_Linux_aarch64 "9d0232495e07dc10ba498b33a3650db339b8970ed022f254af6d8270250be490")
  set(CCACHE_BINARY_CHECKSUM_Linux_x86_64 "0bc8e7d2f7f23a9c31d824955d51e6b61eb4ffbe32ae2615696769d87c3a07a2")
  set(CCACHE_BINARY_NAME_Windows_AMD64 "ccache.exe")
  set(CCACHE_BINARY_NAME_MSYS_x86_64 "ccache.exe")
  set(CCACHE_BINARY_NAME_Darwin_arm64 "ccache")
  set(CCACHE_BINARY_NAME_Darwin_x86_64 "ccache")
  set(CCACHE_BINARY_NAME_Linux_aarch64 "ccache")
  set(CCACHE_BINARY_NAME_Linux_x86_64 "ccache")

  # Determine the pre-built binary URL
  string(REPLACE "." "_" CCACHE_BINARY_SYSTEM "${CMAKE_SYSTEM_NAME}")
  string(REPLACE "." "_" CCACHE_BINARY_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
  set(CCACHE_BINARY_ARCHIVE_VAR "CCACHE_BINARY_${CCACHE_BINARY_SYSTEM}_${CCACHE_BINARY_ARCH}")
  set(CCACHE_BINARY_CHECKSUM_VAR "CCACHE_BINARY_CHECKSUM_${CCACHE_BINARY_SYSTEM}_${CCACHE_BINARY_ARCH}")
  set(CCACHE_BINARY_NAME_VAR "CCACHE_BINARY_NAME_${CCACHE_BINARY_SYSTEM}_${CCACHE_BINARY_ARCH}")
  if(NOT DEFINED ${CCACHE_BINARY_ARCHIVE_VAR} OR "${${CCACHE_BINARY_ARCHIVE_VAR}}" STREQUAL "")
    message(WARNING "Skipping `ccache` download. No known pre-build binary URL")
    return()
  elseif(NOT DEFINED ${CCACHE_BINARY_CHECKSUM_VAR} OR "${${CCACHE_BINARY_CHECKSUM_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `ccache` pre-build binary checksum")
  elseif(NOT DEFINED ${CCACHE_BINARY_NAME_VAR} OR "${${CCACHE_BINARY_NAME_VAR}}" STREQUAL "")
    message(FATAL_ERROR "No known `ccache` pre-build binary name")
  endif()
  set(CCACHE_BINARY_ARCHIVE "${${CCACHE_BINARY_ARCHIVE_VAR}}")
  set(CCACHE_BINARY_URL
    "https://github.com/ccache/ccache/releases/download/v${CCACHE_BINARY_VERSION}/${CCACHE_BINARY_ARCHIVE}")

  # Every release archive holds the binary inside a single directory named
  # after the archive itself, alongside documentation that we have no use for
  string(REGEX REPLACE "\\.(tar\\.gz|zip)$" "" CCACHE_BINARY_ARCHIVE_ROOT "${CCACHE_BINARY_ARCHIVE}")

  sourcemeta_external_binary(
    NAME "ccache"
    URL "${CCACHE_BINARY_URL}"
    SHA256 "${${CCACHE_BINARY_CHECKSUM_VAR}}"
    OUTPUT_DIRECTORY "${SOURCEMETA_CCACHE_ATTEMPT_INSTALL_OUTPUT_DIRECTORY}"
    BINARY "${${CCACHE_BINARY_NAME_VAR}}"
    ARCHIVE_BINARY "${CCACHE_BINARY_ARCHIVE_ROOT}/${${CCACHE_BINARY_NAME_VAR}}")
endfunction()

function(sourcemeta_ccache_attempt_enable)
  cmake_parse_arguments(SOURCEMETA_CCACHE_ATTEMPT_ENABLE "" "DIRECTORY" "" ${ARGN})
  if(NOT SOURCEMETA_CCACHE_ATTEMPT_ENABLE_DIRECTORY)
    message(FATAL_ERROR "You must pass the cache directory in the DIRECTORY option")
  endif()

  # Stay out of the way of a consumer that already brought its own launcher
  if(CMAKE_C_COMPILER_LAUNCHER OR CMAKE_CXX_COMPILER_LAUNCHER)
    return()
  endif()

  sourcemeta_ccache_attempt_install(OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")

  # Only the binary installed above counts, so that every machine caches with
  # the same version rather than with whatever happens to sit on the path
  find_program(CCACHE_BIN NAMES ccache NO_DEFAULT_PATH
    PATHS "${PROJECT_BINARY_DIR}/bin" REQUIRED)

  message(STATUS "Using `ccache` from ${CCACHE_BIN}")

  set(CCACHE_DIRECTORY "${SOURCEMETA_CCACHE_ATTEMPT_ENABLE_DIRECTORY}")
  if(CMAKE_SYSTEM_NAME STREQUAL "MSYS")
    # Because `ccache` is a Windows `.exe` that does not understand the paths
    # this platform hands out, transform the path accordingly
    execute_process(COMMAND cygpath -w "${CCACHE_DIRECTORY}"
      OUTPUT_VARIABLE CCACHE_DIRECTORY OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()

  add_custom_target(ccache_stats
    VERBATIM
    COMMAND "${CMAKE_COMMAND}" -E env "CCACHE_DIR=${CCACHE_DIRECTORY}"
      "${CCACHE_BIN}" --show-stats
    COMMENT "Reporting compiler cache statistics")
  add_custom_target(ccache_stats_zero
    VERBATIM
    COMMAND "${CMAKE_COMMAND}" -E env "CCACHE_DIR=${CCACHE_DIRECTORY}"
      "${CCACHE_BIN}" --zero-stats
    COMMENT "Zeroing compiler cache statistics")
  set_target_properties(ccache_stats ccache_stats_zero PROPERTIES FOLDER "Compiler cache")

  if(CMAKE_GENERATOR MATCHES "Visual Studio")
    # This generator ignores the compiler launchers, so `ccache` takes the place
    # of the compiler under a matching name and the build system is pointed at
    # it. Batching several translation units into a single compiler invocation
    # is the default here, and nothing can be cached that way. Note this route
    # cannot carry the cache location, which such a build only reads from the
    # environment
    set(CCACHE_MASQUERADE_DIRECTORY "${PROJECT_BINARY_DIR}/ccache-cl")
    file(MAKE_DIRECTORY "${CCACHE_MASQUERADE_DIRECTORY}")
    file(COPY_FILE "${CCACHE_BIN}" "${CCACHE_MASQUERADE_DIRECTORY}/cl.exe" ONLY_IF_DIFFERENT)
    set(CMAKE_VS_GLOBALS
      "CLToolExe=cl.exe"
      "CLToolPath=${CCACHE_MASQUERADE_DIRECTORY}"
      "UseMultiToolTask=true"
      PARENT_SCOPE)
    return()
  endif()

  # Pinning the cache location here keeps it identical across platforms and
  # shells without asking anyone to export anything, which matters because
  # `ccache` expands neither a leading tilde nor the shell
  set(CCACHE_LAUNCHER "${CMAKE_COMMAND}" -E env "CCACHE_DIR=${CCACHE_DIRECTORY}" "${CCACHE_BIN}")
  foreach(CCACHE_LANGUAGE IN LISTS SOURCEMETA_LANGUAGES)
    if(NOT CCACHE_LANGUAGE STREQUAL "ASM_MASM")
      set("CMAKE_${CCACHE_LANGUAGE}_COMPILER_LAUNCHER" "${CCACHE_LAUNCHER}" PARENT_SCOPE)
    endif()
  endforeach()
endfunction()
