# The viewer: a Vulkan engine written in modules, under an interface made with WebFront.
set(SCANFORGE_VIEWER_READY OFF PARENT_SCOPE)
# The Vulkan SDK sets VULKAN_SDK; Homebrew and the distributions install in the usual places.
find_program(GLSLC glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
find_path(VULKAN_HEADERS vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/Include" "$ENV{VULKAN_SDK}/include")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WEBKITGTK QUIET webkitgtk-6.0)
    endif()
    if(NOT WEBKITGTK_FOUND OR NOT GLSLC OR NOT VULKAN_HEADERS)
        message(STATUS "Viewer: not built. On Ubuntu or Debian: apt install libwebkitgtk-6.0-dev libvulkan-dev glslc")
        return()
    endif()
    set(SCANFORGE_WEBFRONT_ENGINE WEBFRONT_EMBED_WEBKITGTK)
elseif(APPLE)
    # WebFront drives AppKit with blocks, which GCC does not have; the engine reaches Metal through MoltenVK, found when the program starts.
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR NOT GLSLC OR NOT VULKAN_HEADERS)
        message(STATUS "Viewer: not built. It needs Clang, and: brew install molten-vk vulkan-headers shaderc")
        return()
    endif()
    enable_language(OBJCXX)
    set(SCANFORGE_WEBFRONT_ENGINE WEBFRONT_EMBED_WKWEBVIEW)
elseif(WIN32)
    if(NOT GLSLC OR NOT VULKAN_HEADERS)
        message(STATUS "Viewer: not built. To build it: install the Vulkan SDK")
        return()
    endif()
    set(SCANFORGE_WEBFRONT_ENGINE WEBFRONT_EMBED_WEBVIEW2)
else()
    message(STATUS "Viewer: the window is implemented on Linux, macOS and Windows; building the command line without it")
    return()
endif()

# WebFront 1.6.0 (the commit of its tag v1.6.0): its native rendering surfaces lend the engine the window, and draw the page over it.
# -DCPM_WebFront_SOURCE=/path/to/WebFront builds against a local checkout.
set(SCANFORGE_WEBFRONT_TAG 72307edb105d738b7b140540cc377a91ad8122a4 CACHE STRING "Commit or tag of WebFront")
CPMAddPackage(
    NAME WebFront
    GITHUB_REPOSITORY BareNative/WebFront
    GIT_TAG ${SCANFORGE_WEBFRONT_TAG}
    OPTIONS "${SCANFORGE_WEBFRONT_ENGINE} ON" "WEBFRONT_BUILD_EXAMPLES OFF")
CPMAddPackage(NAME stb GITHUB_REPOSITORY nothings/stb GIT_TAG 31c1ad37456438565541f4919958214b6e762fb4 DOWNLOAD_ONLY YES)

# The shaders, compiled to SPIR-V and put in the program as arrays of words: MSVC has no #embed.
set(SHADERS points resolve accumulate blur compose)
set(SHADER_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_DIRECTORY})
set(SHADER_HEADER "#pragma once\n#include <cstdint>\nnamespace scanforge::viewer::shaders {\n")
set(SPIRV "")
foreach(shader IN LISTS SHADERS)
    add_custom_command(
        OUTPUT ${SHADER_DIRECTORY}/${shader}.spv
        COMMAND ${GLSLC} --target-env=vulkan1.3 -O -mfmt=num -o ${SHADER_DIRECTORY}/${shader}.spv ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.comp
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.comp ${CMAKE_CURRENT_SOURCE_DIR}/shaders/frame.glsl
        COMMENT "Compiling ${shader}.comp" VERBATIM)
    list(APPEND SPIRV ${SHADER_DIRECTORY}/${shader}.spv)
    string(APPEND SHADER_HEADER "inline constexpr std::uint32_t ${shader}[] = {\n#include \"${SHADER_DIRECTORY}/${shader}.spv\"\n};\n")
endforeach()
file(CONFIGURE OUTPUT ${SHADER_DIRECTORY}/Shaders.hpp CONTENT "${SHADER_HEADER}}\n" @ONLY)
add_custom_target(scanforge_shaders DEPENDS ${SPIRV})

# The engine: modules only.
add_library(scanforge_engine STATIC)
target_sources(scanforge_engine
    PUBLIC
        FILE_SET CXX_MODULES BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src FILES
            src/Viewer.cppm
            src/Camera.cppm
            src/Scene.cppm
            src/Engine.cppm
            src/Catalogue.cppm
    PRIVATE src/Scene.cpp src/Ortho.cpp src/Engine.cpp src/Catalogue.cpp src/Backend.cpp src/Create.cpp src/Images.cpp)
set_target_properties(scanforge_engine PROPERTIES CXX_SCAN_FOR_MODULES ON CXX_MODULE_STD ON)
set_source_files_properties(src/Images.cpp PROPERTIES CXX_SCAN_FOR_MODULES OFF COMPILE_OPTIONS "-w")
# The included words are among the dependencies only once they exist.
set_source_files_properties(src/Engine.cpp PROPERTIES OBJECT_DEPENDS "${SPIRV}")
add_dependencies(scanforge_engine scanforge_shaders)
target_include_directories(scanforge_engine PUBLIC src PRIVATE ${SHADER_DIRECTORY})
target_include_directories(scanforge_engine SYSTEM PRIVATE ${stb_SOURCE_DIR} ${VULKAN_HEADERS})
target_link_libraries(scanforge_engine PUBLIC ScanForge::scanforge PRIVATE project_options project_warnings ${CMAKE_DL_LIBS})

# The window and the interface: the only unit that includes WebFront, compiled without the modules. GCC 16 stops with an internal
# error on WebFront's senders when -fmodules is given. DeskGtk.hpp, DeskCocoa.hpp or DeskWin32.hpp is what it knows of the system.
add_library(scanforge_viewer STATIC src/Host.cpp)
set_target_properties(scanforge_viewer PROPERTIES CXX_SCAN_FOR_MODULES OFF)
target_include_directories(scanforge_viewer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(scanforge_viewer PUBLIC SCANFORGE_VIEWER)
if(MSVC)
    # getenv and sscanf are standard C++; MSVC reports them as unsafe. The warning is turned off rather than its macro defined:
    # the declarations come from the `std` module, which is built without it.
    target_compile_options(scanforge_engine PRIVATE /wd4996)
    target_compile_options(scanforge_viewer PRIVATE /wd4996)
endif()
webfront_embed_directory(scanforge_viewer ${CMAKE_CURRENT_SOURCE_DIR}/assets CLASS ViewerAssets NAMESPACE scanforge::viewer)
target_link_libraries(scanforge_viewer PRIVATE WebFront::WebFront scanforge_engine ${CMAKE_DL_LIBS})
if(APPLE)
    target_sources(scanforge_viewer PRIVATE src/Cocoa.mm)
    set_source_files_properties(src/Cocoa.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(scanforge_viewer PRIVATE "-framework Cocoa" "-framework Metal" "-framework QuartzCore")
endif()
set(SCANFORGE_VIEWER_READY ON PARENT_SCOPE)
