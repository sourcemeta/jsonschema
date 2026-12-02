# Installs a pinned pre-built tool out of an archive, into a layout a later
# configuration can recognise. The caller settles which archive it wants and
# where the files inside it go, while everything about fetching it, proving it
# is the pinned one, and telling an earlier install apart from it, is here
function(sourcemeta_external_binary)
  cmake_parse_arguments(SOURCEMETA_EXTERNAL_BINARY ""
    "NAME;URL;SHA256;OUTPUT_DIRECTORY;BINARY;ARCHIVE_BINARY;DIRECTORY_DESTINATION"
    "ARCHIVE_DIRECTORIES" ${ARGN})

  foreach(OPTION IN ITEMS NAME URL SHA256 OUTPUT_DIRECTORY BINARY ARCHIVE_BINARY)
    if(NOT SOURCEMETA_EXTERNAL_BINARY_${OPTION})
      message(FATAL_ERROR "You must pass the ${OPTION} option")
    endif()
  endforeach()
  if(SOURCEMETA_EXTERNAL_BINARY_ARCHIVE_DIRECTORIES
      AND NOT SOURCEMETA_EXTERNAL_BINARY_DIRECTORY_DESTINATION)
    message(FATAL_ERROR "You must pass the DIRECTORY_DESTINATION option")
  endif()

  set(OUTPUT
    "${SOURCEMETA_EXTERNAL_BINARY_OUTPUT_DIRECTORY}/${SOURCEMETA_EXTERNAL_BINARY_BINARY}")

  # The archive a release sits in is named after it, so taking the two
  # together stands for the release without reading anything out of the
  # install, and tells apart a pin whose address moved from one whose
  # contents did
  set(STAMP "${OUTPUT}.sha256")
  set(PIN "${SOURCEMETA_EXTERNAL_BINARY_URL} ${SOURCEMETA_EXTERNAL_BINARY_SHA256}")

  # An install left behind by an earlier pin sits exactly where this one goes,
  # so finding something here says nothing on its own about which release it
  # came out of, which is what the stamp written at the end of this is for
  set(COMPLETE TRUE)
  foreach(DIRECTORY IN LISTS SOURCEMETA_EXTERNAL_BINARY_ARCHIVE_DIRECTORIES)
    get_filename_component(INSTALLED_DIRECTORY "${DIRECTORY}" NAME)
    if(NOT IS_DIRECTORY
        "${SOURCEMETA_EXTERNAL_BINARY_DIRECTORY_DESTINATION}/${INSTALLED_DIRECTORY}")
      set(COMPLETE FALSE)
    endif()
  endforeach()

  if(EXISTS "${OUTPUT}" AND EXISTS "${STAMP}" AND COMPLETE)
    file(READ "${STAMP}" INSTALLED)
    string(STRIP "${INSTALLED}" INSTALLED)
    if(INSTALLED STREQUAL PIN)
      message(STATUS
        "Found existing `${SOURCEMETA_EXTERNAL_BINARY_NAME}` pre-built binary at ${OUTPUT}")
      return()
    endif()

    message(STATUS
      "Replacing the `${SOURCEMETA_EXTERNAL_BINARY_NAME}` pre-built binary, which came out of a different release")
    file(REMOVE "${STAMP}")
  endif()

  set(DOWNLOAD_DIRECTORY
    "${CMAKE_CURRENT_BINARY_DIR}/${SOURCEMETA_EXTERNAL_BINARY_NAME}")
  file(REMOVE_RECURSE "${DOWNLOAD_DIRECTORY}")
  file(MAKE_DIRECTORY "${DOWNLOAD_DIRECTORY}")
  get_filename_component(ARCHIVE_NAME "${SOURCEMETA_EXTERNAL_BINARY_URL}" NAME)
  set(ARCHIVE "${DOWNLOAD_DIRECTORY}/${ARCHIVE_NAME}")
  message(STATUS
    "Downloading `${SOURCEMETA_EXTERNAL_BINARY_NAME}` pre-built binary from ${SOURCEMETA_EXTERNAL_BINARY_URL}")

  # Nothing in the transfer itself retries, while a refusal from the service a
  # release is fetched from is as often a moment of throttling as a lasting
  # failure, so it is asked more than once before the configuration gives up.
  # Waiting longer each time is what gives a limit the room to lift
  set(ATTEMPT_LIMIT 3)
  foreach(ATTEMPT RANGE 1 ${ATTEMPT_LIMIT})
    # A transfer that stalls would otherwise hold the configuration open for
    # as long as the other end cares to keep it, leaving the attempts here
    # with nothing to advance to. Going quiet is what says it has stalled,
    # while the ceiling on the whole transfer has to stay clear of a large
    # archive crossing a slow line, as the widest of these runs to tens of
    # megabytes
    file(DOWNLOAD "${SOURCEMETA_EXTERNAL_BINARY_URL}" "${ARCHIVE}"
      INACTIVITY_TIMEOUT 30 TIMEOUT 600
      STATUS DOWNLOAD_STATUS SHOW_PROGRESS TLS_VERIFY ON
      LOG DOWNLOAD_LOG)
    list(GET DOWNLOAD_STATUS 0 DOWNLOAD_CODE)
    if(DOWNLOAD_CODE EQUAL 0)
      break()
    endif()

    list(GET DOWNLOAD_STATUS 1 DOWNLOAD_REASON)
    message(STATUS
      "Attempt ${ATTEMPT} of ${ATTEMPT_LIMIT} at the `${SOURCEMETA_EXTERNAL_BINARY_NAME}` pre-built binary: ${DOWNLOAD_REASON}")
    if(ATTEMPT LESS ATTEMPT_LIMIT)
      math(EXPR DOWNLOAD_WAIT "${ATTEMPT} * 5")
      execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep "${DOWNLOAD_WAIT}")
    endif()
  endforeach()

  # An archive that never arrives stops the configuration rather than leaving
  # the build to go on without the tool it was set up to use, which would
  # otherwise only be noticed once a later step reached for it
  if(NOT DOWNLOAD_CODE EQUAL 0)
    file(REMOVE_RECURSE "${DOWNLOAD_DIRECTORY}")
    message(FATAL_ERROR
      "Failed to download the `${SOURCEMETA_EXTERNAL_BINARY_NAME}` pre-built binary\n"
      "  from: ${SOURCEMETA_EXTERNAL_BINARY_URL}\n"
      "  ${DOWNLOAD_LOG}")
  endif()

  # Compared here rather than asked of the transfer above, which reads a
  # request that never arrived as a hash it cannot compute and stops on the
  # first refusal, leaving the attempts above nothing to be good for. An
  # archive that arrives as something other than what was pinned is not a
  # transfer to try again, so that stops here instead
  file(SHA256 "${ARCHIVE}" ARCHIVE_CHECKSUM)
  string(TOLOWER "${SOURCEMETA_EXTERNAL_BINARY_SHA256}" ARCHIVE_CHECKSUM_EXPECTED)
  if(NOT ARCHIVE_CHECKSUM STREQUAL ARCHIVE_CHECKSUM_EXPECTED)
    file(REMOVE_RECURSE "${DOWNLOAD_DIRECTORY}")
    message(FATAL_ERROR
      "The `${SOURCEMETA_EXTERNAL_BINARY_NAME}` pre-built binary does not match its pinned checksum\n"
      "  expected: ${ARCHIVE_CHECKSUM_EXPECTED}\n"
      "  actual: ${ARCHIVE_CHECKSUM}")
  endif()

  set(EXTRACT_DIRECTORY "${DOWNLOAD_DIRECTORY}/extracted")
  file(MAKE_DIRECTORY "${EXTRACT_DIRECTORY}")
  file(ARCHIVE_EXTRACT INPUT "${ARCHIVE}" DESTINATION "${EXTRACT_DIRECTORY}")

  file(MAKE_DIRECTORY "${SOURCEMETA_EXTERNAL_BINARY_OUTPUT_DIRECTORY}")

  # Copied to the exact name it is asked to go by, and unconditionally, as the
  # copy that takes a destination directory both names the file after the
  # archive and stands aside for one already there carrying the same timestamp,
  # which two releases built to be reproducible are free to share
  file(COPY_FILE
       "${EXTRACT_DIRECTORY}/${SOURCEMETA_EXTERNAL_BINARY_ARCHIVE_BINARY}"
       "${OUTPUT}")
  file(CHMOD "${OUTPUT}" PERMISSIONS
       OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
  # Taken down before being laid out again, both so that what an earlier
  # release left behind does not outlive it and because the copy below stands
  # aside for a file already there carrying the same timestamp
  foreach(DIRECTORY IN LISTS SOURCEMETA_EXTERNAL_BINARY_ARCHIVE_DIRECTORIES)
    get_filename_component(INSTALLED_DIRECTORY "${DIRECTORY}" NAME)
    file(REMOVE_RECURSE
      "${SOURCEMETA_EXTERNAL_BINARY_DIRECTORY_DESTINATION}/${INSTALLED_DIRECTORY}")
    file(COPY "${EXTRACT_DIRECTORY}/${DIRECTORY}"
         DESTINATION "${SOURCEMETA_EXTERNAL_BINARY_DIRECTORY_DESTINATION}")
  endforeach()
  file(REMOVE_RECURSE "${DOWNLOAD_DIRECTORY}")

  # Written last, so that an install interrupted anywhere above is told apart
  # from a finished one rather than passing for the pinned release
  file(WRITE "${STAMP}" "${PIN}")
  message(STATUS
    "Installed `${SOURCEMETA_EXTERNAL_BINARY_NAME}` pre-built binary to ${OUTPUT}")
endfunction()
