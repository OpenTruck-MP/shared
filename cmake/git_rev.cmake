# Writes the build id header: #define OT_GIT_REV "<git describe>[-dirty]" (e.g. "alpha-0", "alpha-0-3-g1a2b3c4d5e6f-dirty")
# and OT_BUILD_SERIAL, the commit's Unix time (0 = unknown). The client refuses update manifests signed before it.
# Run by the client and server builds on every build: cmake -DREPO=<repo root> -DOUT=<header> -P shared/cmake/git_rev.cmake
# The file is rewritten only when the id changes, so an unchanged id doesn't recompile anything.
# "-dirty" means uncommitted changes in the code that goes into the binaries (the paths below, in either repo); notes and
# tools don't count.
execute_process(COMMAND git describe --tags --always --abbrev=12 WORKING_DIRECTORY "${REPO}"
                OUTPUT_VARIABLE rev OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc ERROR_QUIET)
if(NOT rc EQUAL 0 OR rev STREQUAL "")
  set(rev "unknown")
else()
  execute_process(COMMAND git diff --quiet HEAD -- CMakeLists.txt src setup update_pubkey.txt data shared WORKING_DIRECTORY "${REPO}" RESULT_VARIABLE dirty ERROR_QUIET)
  if(NOT dirty EQUAL 0)
    string(APPEND rev "-dirty")
  endif()
endif()
execute_process(COMMAND git show -s --format=%ct HEAD WORKING_DIRECTORY "${REPO}"
                OUTPUT_VARIABLE serial OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc ERROR_QUIET)
if(NOT rc EQUAL 0 OR NOT serial MATCHES "^[0-9]+$")
  set(serial 0)
endif()
set(text "#pragma once\n#define OT_GIT_REV \"${rev}\"\n#define OT_BUILD_SERIAL ${serial}ull\n")
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
  file(WRITE "${OUT}" "${text}")
endif()
