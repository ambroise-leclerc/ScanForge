# Installs a build of ScanForge, then builds and runs a project that finds the package, with the compiler of that build:
#   cmake -DBUILD=build -P tests/package/Test.cmake
if(NOT DEFINED BUILD)
    message(FATAL_ERROR "Say which build to install: cmake -DBUILD=<directory> -P tests/package/Test.cmake")
endif()
get_filename_component(build "${BUILD}" ABSOLUTE)
set(prefix "${build}/package-test/prefix")
set(consumer "${build}/package-test/consumer")
file(REMOVE_RECURSE "${build}/package-test")

load_cache("${build}" READ_WITH_PREFIX BUILT_ CMAKE_GENERATOR CMAKE_CXX_COMPILER CMAKE_CXX_FLAGS CMAKE_BUILD_TYPE)

function(run)
    execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

set(options "-DCMAKE_CXX_COMPILER=${BUILT_CMAKE_CXX_COMPILER}" "-DCMAKE_BUILD_TYPE=${BUILT_CMAKE_BUILD_TYPE}"
    "-DCMAKE_CXX_FLAGS=${BUILT_CMAKE_CXX_FLAGS}" "-DCMAKE_PREFIX_PATH=${prefix}")
run("${CMAKE_COMMAND}" --install "${build}" --prefix "${prefix}")
run("${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}" -B "${consumer}" -G "${BUILT_CMAKE_GENERATOR}" ${options})
run("${CMAKE_COMMAND}" --build "${consumer}")
run("${CMAKE_CTEST_COMMAND}" --test-dir "${consumer}" --output-on-failure)
