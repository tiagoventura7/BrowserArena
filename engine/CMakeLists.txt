cmake_minimum_required(VERSION 3.21)

# BrowserArenaEngine: the Chromium (CEF) process that renders web pages for the Browser Arena plugin.
#
#   python3 tools/fetch_cef.py --platform macosarm64 --out third_party/cef
#   cmake -S engine -B build-engine -G Ninja -DCMAKE_BUILD_TYPE=Release -DCEF_ROOT=third_party/cef -DPROJECT_ARCH=arm64
#   cmake --build build-engine
#
# Windows: cmake -S engine -B build-engine -A x64 -DCEF_ROOT=third_party/cef, then --config Release.

project(BrowserArenaEngine LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJCXX)
    # CEF's headers need C++20; CEF only sets the flag for C++ sources, not Objective-C++.
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()

set(BA_VERSION_STRING "1.0.0")
set(CMAKE_CONFIGURATION_TYPES Debug Release)

if(NOT CEF_ROOT)
    set(CEF_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/cef")
endif()
# A relative CEF_ROOT is relative to the repository root.
get_filename_component(CEF_ROOT "${CEF_ROOT}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")
if(NOT EXISTS "${CEF_ROOT}/cmake/FindCEF.cmake")
    message(FATAL_ERROR "CEF binary distribution not found in ${CEF_ROOT}. Run tools/fetch_cef.py first.")
endif()

set(USE_SANDBOX OFF CACHE BOOL "Chromium sandbox (not used)" FORCE)
list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)
add_subdirectory(${CEF_LIBCEF_DLL_WRAPPER_PATH} libcef_dll_wrapper)
PRINT_CEF_CONFIG()
SET_CEF_TARGET_OUT_DIR()
message(STATUS "Engine output: ${CEF_TARGET_OUT_DIR}")

set(BA_ENGINE_SRCS
    src/Engine.cpp
    src/Engine.h
    ../src/common/Platform.cpp
    ../src/common/Platform.h
    ../src/common/Protocol.h
    ../src/common/Url.h
)
set(TARGET_NAME BrowserArenaEngine)

macro(BA_ENGINE_COMMON target)
    target_include_directories(${target} PRIVATE "${CEF_ROOT}" "${CMAKE_CURRENT_SOURCE_DIR}/../src" "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(${target} PRIVATE BA_VERSION="${BA_VERSION_STRING}")
    # CEF builds with warnings-as-errors; keep warnings but do not fail on them.
    if(MSVC)
        target_compile_options(${target} PRIVATE /WX- /utf-8)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    else()
        target_compile_options(${target} PRIVATE -Wno-error -Wno-unused-parameter)
    endif()
endmacro()

if(OS_WINDOWS)
    ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")
    add_executable(${TARGET_NAME} WIN32 ${BA_ENGINE_SRCS} src/main_win.cpp)
    add_dependencies(${TARGET_NAME} libcef_dll_wrapper)
    SET_EXECUTABLE_TARGET_PROPERTIES(${TARGET_NAME})
    BA_ENGINE_COMMON(${TARGET_NAME})
    target_link_libraries(${TARGET_NAME} libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS} shell32 ole32 uuid)
    ADD_WINDOWS_MANIFEST("${CMAKE_CURRENT_SOURCE_DIR}/win" "${TARGET_NAME}" "exe")
    COPY_FILES("${TARGET_NAME}" "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
    COPY_FILES("${TARGET_NAME}" "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")

elseif(OS_LINUX)
    ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")
    add_executable(${TARGET_NAME} ${BA_ENGINE_SRCS} src/main_linux.cpp)
    add_dependencies(${TARGET_NAME} libcef_dll_wrapper)
    SET_EXECUTABLE_TARGET_PROPERTIES(${TARGET_NAME})
    BA_ENGINE_COMMON(${TARGET_NAME})
    target_link_libraries(${TARGET_NAME} libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS} ${CMAKE_DL_LIBS})
    set_target_properties(${TARGET_NAME} PROPERTIES
        INSTALL_RPATH "$ORIGIN"
        BUILD_WITH_INSTALL_RPATH TRUE
        RUNTIME_OUTPUT_DIRECTORY ${CEF_TARGET_OUT_DIR})
    COPY_FILES("${TARGET_NAME}" "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
    COPY_FILES("${TARGET_NAME}" "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")

elseif(OS_MAC)
    set(CEF_HELPER_TARGET "${TARGET_NAME}_Helper")
    set(CEF_HELPER_OUTPUT_NAME "${TARGET_NAME} Helper")
    set(CEF_APP "${CEF_TARGET_OUT_DIR}/${TARGET_NAME}.app")

    add_executable(${TARGET_NAME} MACOSX_BUNDLE ${BA_ENGINE_SRCS} src/main_mac.mm)
    SET_EXECUTABLE_TARGET_PROPERTIES(${TARGET_NAME})
    BA_ENGINE_COMMON(${TARGET_NAME})
    add_dependencies(${TARGET_NAME} libcef_dll_wrapper)
    target_link_libraries(${TARGET_NAME} libcef_dll_wrapper ${CEF_STANDARD_LIBS} "-framework Cocoa")
    set_target_properties(${TARGET_NAME} PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/mac/Info.plist.in
        MACOSX_BUNDLE_GUI_IDENTIFIER com.tiagoventura.browserarena.engine
        MACOSX_BUNDLE_BUNDLE_NAME ${TARGET_NAME}
        MACOSX_BUNDLE_EXECUTABLE_NAME ${TARGET_NAME}
        MACOSX_BUNDLE_BUNDLE_VERSION ${BA_VERSION_STRING}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${BA_VERSION_STRING}
        RUNTIME_OUTPUT_DIRECTORY ${CEF_TARGET_OUT_DIR})

    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CEF_BINARY_DIR}/Chromium Embedded Framework.framework"
                "${CEF_APP}/Contents/Frameworks/Chromium Embedded Framework.framework"
        VERBATIM)

    # One helper app per Chromium process type (the list depends on the CEF version).
    foreach(_suffix_list ${CEF_HELPER_APP_SUFFIXES})
        string(REPLACE ":" ";" _suffix_list ${_suffix_list})
        list(GET _suffix_list 0 _name_suffix)
        list(GET _suffix_list 1 _target_suffix)
        list(GET _suffix_list 2 _plist_suffix)

        set(_helper_target "${CEF_HELPER_TARGET}${_target_suffix}")
        set(_helper_output_name "${CEF_HELPER_OUTPUT_NAME}${_name_suffix}")

        set(_helper_info_plist "${CMAKE_CURRENT_BINARY_DIR}/helper-Info${_target_suffix}.plist")
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/mac/helper-Info.plist.in" _plist_contents)
        string(REPLACE "@EXECUTABLE_NAME@" "${_helper_output_name}" _plist_contents "${_plist_contents}")
        string(REPLACE "@BUNDLE_ID_SUFFIX@" "${_plist_suffix}" _plist_contents "${_plist_contents}")
        string(REPLACE "@VERSION@" "${BA_VERSION_STRING}" _plist_contents "${_plist_contents}")
        file(WRITE ${_helper_info_plist} "${_plist_contents}")

        add_executable(${_helper_target} MACOSX_BUNDLE src/process_helper_mac.cpp)
        SET_EXECUTABLE_TARGET_PROPERTIES(${_helper_target})
        BA_ENGINE_COMMON(${_helper_target})
        add_dependencies(${_helper_target} libcef_dll_wrapper)
        target_link_libraries(${_helper_target} libcef_dll_wrapper ${CEF_STANDARD_LIBS})
        set_target_properties(${_helper_target} PROPERTIES
            MACOSX_BUNDLE_INFO_PLIST ${_helper_info_plist}
            OUTPUT_NAME ${_helper_output_name}
            RUNTIME_OUTPUT_DIRECTORY ${CEF_TARGET_OUT_DIR})

        add_dependencies(${TARGET_NAME} "${_helper_target}")
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${CEF_TARGET_OUT_DIR}/${_helper_output_name}.app"
                    "${CEF_APP}/Contents/Frameworks/${_helper_output_name}.app"
            VERBATIM)
    endforeach()
endif()
