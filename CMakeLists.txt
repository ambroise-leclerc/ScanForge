cmake_minimum_required(VERSION 4.0)

# `import std;` is behind an experimental gate whose key depends on the version of CMake, to be set before project().
if(NOT DEFINED CMAKE_EXPERIMENTAL_CXX_IMPORT_STD)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.4")
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")
    elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "4.3")
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "451f2fe2-a8a2-47c3-bc32-94786d8fc91b")
    else()
        set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "d0edc3af-4c50-42ea-a356-e2862fe7a444")
    endif()
endif()
# The std module is built with the dialect in force here.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

project(
    ScanForge
    VERSION 2.0.0
    DESCRIPTION "Point clouds in modern C++: formats, streaming and a Vulkan viewer with a WebFront interface"
    LANGUAGES CXX
)

# CMake 4.5 no longer lists the dialects that have `import std;`: it records where the standard library describes its modules.
if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.5")
    if(CMAKE_GENERATOR MATCHES "Ninja" AND EXISTS "${CMAKE_CXX_STDLIB_MODULES_JSON}")
        set(SCANFORGE_HAS_IMPORT_STD TRUE)
    endif()
elseif(23 IN_LIST CMAKE_CXX_COMPILER_IMPORT_STD)
    set(SCANFORGE_HAS_IMPORT_STD TRUE)
endif()
if(NOT SCANFORGE_HAS_IMPORT_STD)
    message(FATAL_ERROR
        "ScanForge is written with C++ modules and `import std;`, which this configuration does not provide "
        "(compiler ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}, CMake ${CMAKE_VERSION}, generator ${CMAKE_GENERATOR}). "
        "It needs GCC 16.1 and the Ninja generator.")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(StandardProjectSettings)
include(PreventInSourceBuilds)
include(Cache)
include(Sanitizers)
include(StaticAnalyzers)
include(CompilerWarnings)
include(CPM)

add_library(project_options INTERFACE)
target_compile_features(project_options INTERFACE cxx_std_23)
add_library(project_warnings INTERFACE)
set_project_warnings(project_warnings)
enable_sanitizers(project_options)

option(SCANFORGE_BUILD_VIEWER "Build the interactive viewer: a Vulkan engine under a WebFront interface" ON)

# Set output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

find_package(Threads REQUIRED)

add_subdirectory(src)
if(SCANFORGE_BUILD_VIEWER)
    add_subdirectory(viewer)
endif()
add_subdirectory(app)

include(CTest)
add_subdirectory(tests)

include(DisplayStatus)
display_status()
