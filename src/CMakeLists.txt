# The ScanForge library: the module `scanforge` and its partitions.
include(GNUInstallDirs)

# LAZ compression (Apache 2.0): its sources are compiled into the library, so that nothing else has to be installed.
CPMAddPackage(
    NAME lazperf
    GITHUB_REPOSITORY hobuinc/laz-perf
    GIT_TAG b7bbe26109dc986f42d4fc80b8de3d2b6ca634ce # 3.4.0
    DOWNLOAD_ONLY YES)
# laz-perf 3.4.0 reads past the end of a damaged chunk, and believes the sizes it finds there: clouds come from the network here.
# The two places are corrected in a copy; a version where they differ stops the configuration.
set(LAZPERF_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/lazperf-checked")
file(COPY "${lazperf_SOURCE_DIR}/cpp/lazperf" DESTINATION "${LAZPERF_DIRECTORY}")
file(READ "${lazperf_SOURCE_DIR}/cpp/lazperf/streams.hpp" LAZPERF_STREAMS)
set(LAZPERF_CHECKED "${LAZPERF_STREAMS}")
string(REPLACE "return buf[idx++];" "return idx < buf.size() ? buf[idx++] : static_cast<unsigned char>(0);" LAZPERF_CHECKED "${LAZPERF_CHECKED}")
string(REPLACE "buf.resize(bytes);" "if (bytes > (size_t(1) << 28)) throw std::runtime_error(\"a LAZ layer of an impossible size\");\n        buf.resize(bytes);"
    LAZPERF_CHECKED "${LAZPERF_CHECKED}")
string(REPLACE "#include <vector>" "#include <vector>\n#include <stdexcept>" LAZPERF_CHECKED "${LAZPERF_CHECKED}")
string(FIND "${LAZPERF_CHECKED}" "idx < buf.size()" LAZPERF_FIRST)
string(FIND "${LAZPERF_CHECKED}" "impossible size" LAZPERF_SECOND)
if(LAZPERF_FIRST EQUAL -1 OR LAZPERF_SECOND EQUAL -1)
    message(FATAL_ERROR "laz-perf changed: check its MemoryStream, then this correction")
endif()
file(CONFIGURE OUTPUT "${LAZPERF_DIRECTORY}/lazperf/streams.hpp" CONTENT "${LAZPERF_CHECKED}" @ONLY)
file(GLOB LAZPERF_SOURCES CONFIGURE_DEPENDS "${LAZPERF_DIRECTORY}/lazperf/*.cpp" "${LAZPERF_DIRECTORY}/lazperf/detail/*.cpp")
# Apart from the library, whose warnings are errors: this code is not ours.
add_library(scanforge_lazperf OBJECT ${LAZPERF_SOURCES})
set_target_properties(scanforge_lazperf PROPERTIES CXX_SCAN_FOR_MODULES OFF POSITION_INDEPENDENT_CODE ON)
target_include_directories(scanforge_lazperf PRIVATE "${LAZPERF_DIRECTORY}")
target_compile_options(scanforge_lazperf PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-fwrapv>)

add_library(scanforge STATIC)
add_library(ScanForge::scanforge ALIAS scanforge)
target_sources(scanforge
    PUBLIC
        FILE_SET CXX_MODULES BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} FILES
            scanforge.cppm
            core/Logger.cppm
            core/PointCloudTypes.cppm
            core/Geometry.cppm
            core/Points.cppm
            core/Json.cppm
            io/Bytes.cppm
            io/Compression.cppm
            formats/LZFCodec.cppm
            formats/PCDProcessor.cppm
            formats/LASProcessor.cppm
            formats/Las.cppm
            sources/Source.cppm
            sources/Octree.cppm
    PRIVATE
        io/Bytes.cpp
        io/Compression.cpp
        formats/Las.cpp
        formats/Flat.cpp
        formats/Writers.cpp
        sources/Crs.cpp
        sources/Copc.cpp
        sources/Ept.cpp
        sources/Tiles3D.cpp
        sources/Potree.cpp
        sources/Octree.cpp
        sources/Open.cpp
        $<TARGET_OBJECTS:scanforge_lazperf>)
set_target_properties(scanforge PROPERTIES CXX_SCAN_FOR_MODULES ON CXX_MODULE_STD ON EXPORT_NAME scanforge)
target_compile_features(scanforge PUBLIC cxx_std_23)
target_include_directories(scanforge SYSTEM PRIVATE "${LAZPERF_DIRECTORY}")
target_link_libraries(scanforge
    PUBLIC Threads::Threads
    PRIVATE $<BUILD_INTERFACE:project_options> $<BUILD_INTERFACE:project_warnings> ${CMAKE_DL_LIBS})

if(MSVC)
    # std::getenv is standard; what MSVC proposes instead is not. The mark is in the compiled std module, out of reach of a macro.
    target_compile_options(scanforge PRIVATE /wd4996)
endif()

install(TARGETS scanforge EXPORT ScanForgeTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    FILE_SET CXX_MODULES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/scanforge)
install(EXPORT ScanForgeTargets FILE ScanForgeTargets.cmake NAMESPACE ScanForge::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ScanForge CXX_MODULES_DIRECTORY modules)

include(CMakePackageConfigHelpers)
configure_package_config_file("${PROJECT_SOURCE_DIR}/cmake/ScanForgeConfig.cmake.in" "${CMAKE_CURRENT_BINARY_DIR}/ScanForgeConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ScanForge)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/ScanForgeConfigVersion.cmake" VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ScanForgeConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/ScanForgeConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ScanForge)
