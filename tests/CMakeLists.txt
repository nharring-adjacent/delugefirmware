cmake_minimum_required(VERSION 3.24)

# On macOS, prefer homebrew LLVM when available. Apple's libc++ has been moving in ways that
# conflict with libraries that define `_` as a macro (e.g. cppspec, see object_pool_spec.cpp),
# and the newer LLVM optimiser is more representative of how this code will be optimised in a
# non-Apple deployment. Firmware build is unaffected — it uses arm-none-eabi-gcc from
# toolchain/v22/ regardless of what host compiler the test build picks.
#
# Skipped if the user has already specified a compiler (via env CC/CXX or -DCMAKE_*_COMPILER),
# or if they explicitly opt out with -DDELUGE_TESTS_NO_BREW_LLVM=ON.
if(APPLE
   AND NOT DEFINED ENV{CC}
   AND NOT DEFINED ENV{CXX}
   AND NOT DEFINED CMAKE_C_COMPILER
   AND NOT DEFINED CMAKE_CXX_COMPILER
   AND NOT DELUGE_TESTS_NO_BREW_LLVM)
    find_program(_DELUGE_BREW_CLANG   NAMES clang   HINTS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin NO_DEFAULT_PATH)
    find_program(_DELUGE_BREW_CLANGXX NAMES clang++ HINTS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin NO_DEFAULT_PATH)
    if(_DELUGE_BREW_CLANG AND _DELUGE_BREW_CLANGXX)
        set(CMAKE_C_COMPILER   "${_DELUGE_BREW_CLANG}"   CACHE FILEPATH "DelugeTests host C compiler"   FORCE)
        set(CMAKE_CXX_COMPILER "${_DELUGE_BREW_CLANGXX}" CACHE FILEPATH "DelugeTests host C++ compiler" FORCE)
        message(STATUS "DelugeTests: using homebrew LLVM at ${_DELUGE_BREW_CLANG}")
    endif()
endif()

project(DelugeTests)

if (WIN32 AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Gcc")
    # CPPUTEST_PLATFORM defaults to Gcc, which causes the test binaries to
    # segfault on Windows/Clang builds, since they use the stdlib from MSVC.
    set(CPPUTEST_PLATFORM VisualCpp)
endif ()

set(DELUGE_C_STANDARD 23)
set(DELUGE_CXX_STANDARD 23)

enable_testing()
#needs to support -m32 since the memory tests assume a 32 bit architecture
if (UNIX AND NOT APPLE)
    add_compile_options(-m32 -Og -ggdb3)
    add_link_options(-m32)
    add_subdirectory(32bit_unit_tests)
endif ()
add_subdirectory(spec)
add_subdirectory(unit)

