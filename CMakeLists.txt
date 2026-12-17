cmake_minimum_required(VERSION 3.24)
project(Quicksave LANGUAGES CXX)

# Release version from the environment (the release workflow passes the git
# tag); falls back to the dev version baked into the source.
if(DEFINED ENV{QUICKSAVE_VERSION} AND NOT "$ENV{QUICKSAVE_VERSION}" STREQUAL "")
    add_compile_definitions(QUICKSAVE_VERSION="$ENV{QUICKSAVE_VERSION}")
endif()

add_library(quicksave MODULE
    src/Main.cpp
    src/Common.cpp
    src/Save.cpp
    src/Load.cpp
    src/Hook.cpp
    src/NativeToast.cpp
)
target_compile_features(quicksave PRIVATE cxx_std_20)
set_target_properties(quicksave PROPERTIES
    PREFIX ""
    SUFFIX ".dll"
)

enable_testing()
add_executable(quicksave_smoke tests/Smoke.cpp)
add_test(NAME smoke COMMAND quicksave_smoke $<TARGET_FILE:quicksave>)
