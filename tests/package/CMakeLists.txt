# A project of its own that uses the installed ScanForge, as docs/MODULES.md says to. Run through Test.cmake.
cmake_minimum_required(VERSION 4.2)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/ImportStd.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/StdModule.cmake")
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
project(ScanForgeConsumer LANGUAGES CXX)

find_package(ScanForge REQUIRED)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE ScanForge::scanforge)
set_target_properties(consumer PROPERTIES CXX_SCAN_FOR_MODULES ON CXX_MODULE_STD ON)

enable_testing()
add_test(NAME installed-package COMMAND consumer "${CMAKE_CURRENT_LIST_DIR}/../data/sample.pcd")
