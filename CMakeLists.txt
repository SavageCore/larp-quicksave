cmake_minimum_required(VERSION 3.24)
project(QuicksaveVise LANGUAGES CXX)

find_package(VISE CONFIG REQUIRED)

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
)
target_link_libraries(quicksave PRIVATE vise::sdk_cpp)
target_compile_features(quicksave PRIVATE cxx_std_20)
set_target_properties(quicksave PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
)
