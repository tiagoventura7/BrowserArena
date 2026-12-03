cmake_minimum_required(VERSION 3.20)

# Browser Arena - FFGL plugin (this project) + BrowserArenaEngine (see engine/CMakeLists.txt, built separately
# because the Chromium Embedded Framework imposes its own compiler settings).

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
    endif()
endif()

project(BrowserArena VERSION 1.0.0 LANGUAGES CXX)
set(BA_VERSION_STRING "1.0.0")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    # Static CRT: the plugin DLL does not depend on a VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---------------------------------------------------------------------------
# FFGL SDK (Resolume) - pinned commit
# Override with -DFETCHCONTENT_SOURCE_DIR_FFGL=/path/to/ffgl for offline builds.
# ---------------------------------------------------------------------------
include(FetchContent)
set(FFGL_COMMIT 5b6e07840277df9ec35a228b9eb067636316350f)
FetchContent_Declare(ffgl
    URL https://github.com/resolume/ffgl/archive/${FFGL_COMMIT}.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(ffgl)
if(NOT ffgl_POPULATED)
    FetchContent_Populate(ffgl)
endif()
set(FFGL_LIB ${ffgl_SOURCE_DIR}/source/lib)

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
set(SOURCES
    src/plugin/BrowserArena.cpp
    src/plugin/BrowserArena.h
    src/plugin/EngineLink.cpp
    src/plugin/EngineLink.h
    src/common/Platform.cpp
    src/common/Platform.h
    src/common/Protocol.h
    src/common/Url.h
    ${FFGL_LIB}/FFGLSDK.cpp
)

add_library(BrowserArena MODULE ${SOURCES})

target_compile_definitions(BrowserArena PRIVATE BA_VERSION="${BA_VERSION_STRING}")
target_include_directories(BrowserArena PRIVATE ${FFGL_LIB})

if(WIN32)
    set(GLEW_DIR ${ffgl_SOURCE_DIR}/deps/glew-2.1.0)
    target_include_directories(BrowserArena PRIVATE ${GLEW_DIR}/include)
    target_compile_definitions(BrowserArena PRIVATE GLEW_STATIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
    if(MSVC)
        target_link_libraries(BrowserArena PRIVATE ${GLEW_DIR}/lib/Release/x64/glew32s.lib opengl32 advapi32 shell32 ole32 uuid)
        target_compile_options(BrowserArena PRIVATE /W3 /MP /utf-8)
    else()
        # MinGW (cross) build: compile GLEW from source, link everything statically.
        enable_language(C)
        FetchContent_Declare(glewsrc
            URL https://github.com/nigels-com/glew/releases/download/glew-2.1.0/glew-2.1.0.tgz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_GetProperties(glewsrc)
        if(NOT glewsrc_POPULATED)
            FetchContent_Populate(glewsrc)
        endif()
        target_sources(BrowserArena PRIVATE ${glewsrc_SOURCE_DIR}/src/glew.c)
        if(CMAKE_HOST_UNIX)
            # The FFGL SDK includes <Windows.h>; MinGW headers on case-sensitive file systems are lowercase.
            file(WRITE ${CMAKE_BINARY_DIR}/compat/Windows.h "#include <windows.h>\n")
            target_include_directories(BrowserArena PRIVATE ${CMAKE_BINARY_DIR}/compat)
        endif()
        target_link_libraries(BrowserArena PRIVATE opengl32 advapi32 shell32 ole32 uuid)
        target_link_options(BrowserArena PRIVATE -static -static-libgcc -static-libstdc++ -s)
    endif()
    set_target_properties(BrowserArena PROPERTIES PREFIX "" SUFFIX ".dll")

elseif(APPLE)
    find_library(OPENGL_FRAMEWORK OpenGL REQUIRED)
    find_library(COCOA_FRAMEWORK Cocoa REQUIRED)
    target_link_libraries(BrowserArena PRIVATE ${OPENGL_FRAMEWORK} ${COCOA_FRAMEWORK})
    target_compile_definitions(BrowserArena PRIVATE GL_SILENCE_DEPRECATION)
    set_target_properties(BrowserArena PROPERTIES
        BUNDLE TRUE
        BUNDLE_EXTENSION bundle
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in
        MACOSX_BUNDLE_GUI_IDENTIFIER com.tiagoventura.browserarena
        MACOSX_BUNDLE_BUNDLE_NAME BrowserArena
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    )

else()
    # Linux: only used for compile checks and the offscreen test host; Resolume does not run on Linux.
    find_package(OpenGL REQUIRED)
    find_package(GLEW REQUIRED)
    target_link_libraries(BrowserArena PRIVATE GLEW::GLEW OpenGL::GL ${CMAKE_DL_LIBS} rt)
    set_target_properties(BrowserArena PROPERTIES PREFIX "")
endif()

# ---------------------------------------------------------------------------
# Tests: unit tests, a fake engine (draws test patterns, no Chromium) and an offscreen FFGL host.
# ---------------------------------------------------------------------------
option(BA_BUILD_TESTS "Build tests, the fake engine and the offscreen FFGL test host" OFF)
if(BA_BUILD_TESTS)
    add_executable(unit_tests tests/unit_tests.cpp src/common/Platform.cpp)
    target_include_directories(unit_tests PRIVATE src)
    add_executable(fake_engine tests/fake_engine.cpp src/common/Platform.cpp)
    target_include_directories(fake_engine PRIVATE src)
    add_executable(engine_probe tests/engine_probe.cpp src/plugin/EngineLink.cpp src/common/Platform.cpp)
    target_include_directories(engine_probe PRIVATE src)
    if(WIN32)
        target_compile_definitions(unit_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
        target_compile_definitions(fake_engine PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(unit_tests PRIVATE shell32 ole32 uuid)
        target_link_libraries(fake_engine PRIVATE shell32 ole32 uuid)
        target_compile_definitions(engine_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(engine_probe PRIVATE shell32 ole32 uuid)
    elseif(NOT APPLE)
        target_link_libraries(unit_tests PRIVATE ${CMAKE_DL_LIBS} rt pthread)
        target_link_libraries(fake_engine PRIVATE ${CMAKE_DL_LIBS} rt pthread)
        target_link_libraries(engine_probe PRIVATE ${CMAKE_DL_LIBS} rt pthread)
    endif()
    if(NOT WIN32)
        add_executable(test_host tests/test_host.cpp)
        if(APPLE)
            target_link_libraries(test_host PRIVATE ${OPENGL_FRAMEWORK})
        else()
            find_package(OpenGL REQUIRED COMPONENTS OpenGL EGL)
            target_link_libraries(test_host PRIVATE GLEW::GLEW OpenGL::OpenGL OpenGL::EGL ${CMAKE_DL_LIBS})
        endif()
    endif()
endif()
