# Writes the build id header: #define OT_GIT_REV "<git describe>[-dirty]" (e.g. "alpha-0", "alpha-0-3-g1a2b3c4d5e6f-dirty").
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
set(text "#pragma once\n#define OT_GIT_REV \"${rev}\"\n")
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
  file(WRITE "${OUT}" "${text}")
endif()
