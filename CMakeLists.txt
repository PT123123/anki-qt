cmake_minimum_required(VERSION 3.24)
project(anki_qt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Test)

set(ANKI_DESKTOP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../anki-desktop")
file(TO_CMAKE_PATH "${ANKI_DESKTOP_ROOT}" ANKI_DESKTOP_ROOT)

# The Rust side is built by cargo (justfile recipe `backend`); this project only
# loads it at runtime, so no import library is needed.
set(ANKI_CXX_DLL "" CACHE FILEPATH "Absolute path to anki_cxx.dll produced by cargo")
if(NOT ANKI_CXX_DLL)
    set(ANKI_CXX_DLL "${ANKI_DESKTOP_ROOT}/out/rust/debug/anki_cxx.dll")
endif()
file(TO_CMAKE_PATH "${ANKI_CXX_DLL}" ANKI_CXX_DLL)

get_filename_component(QT_BIN_DIR "${Qt6_DIR}/../../../bin" ABSOLUTE)

# WebView2 SDK is vendored from the NuGet package (build/native/<arch>/WebView2Loader.dll.lib),
# so the card pane costs no extra runtime download and no QtWebEngine.
set(WEBVIEW2_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2-sdk/build/native")
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(WEBVIEW2_ARCH_DIR "${WEBVIEW2_ROOT}/x64")
else()
    set(WEBVIEW2_ARCH_DIR "${WEBVIEW2_ROOT}/x86")
endif()
if(NOT EXISTS "${WEBVIEW2_ARCH_DIR}/WebView2Loader.dll.lib")
    message(FATAL_ERROR "WebView2 loader import library missing under ${WEBVIEW2_ARCH_DIR}")
endif()
configure_file("${WEBVIEW2_ARCH_DIR}/WebView2Loader.dll" "${CMAKE_BINARY_DIR}/WebView2Loader.dll" COPYONLY)

macro(anki_test name)
    add_test(NAME ${name} COMMAND ${ARGN})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR}")
endmacro()

add_library(anki_core STATIC
    src/proto_wire.cpp
    src/deck_codec.cpp
    src/sched_codec.cpp
    src/deckoptions.cpp
    src/anki_backend.cpp
    src/card_host.cpp
)
target_include_directories(anki_core PUBLIC src "${WEBVIEW2_ROOT}/include")
target_link_libraries(anki_core PUBLIC Qt6::Core Qt6::Widgets "${WEBVIEW2_ARCH_DIR}/WebView2Loader.dll.lib" ole32)

add_executable(anki-qt WIN32 src/main.cpp src/reviewer.cpp src/browser.cpp src/editor.cpp)
target_link_libraries(anki-qt PRIVATE anki_core Qt6::Widgets)
target_compile_definitions(anki-qt PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")

enable_testing()

add_executable(tst_proto_wire tests/tst_proto_wire.cpp)
target_link_libraries(tst_proto_wire PRIVATE anki_core Qt6::Test)
anki_test(proto_wire tst_proto_wire)
set_tests_properties(proto_wire PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(tst_backend tests/tst_backend.cpp)
target_link_libraries(tst_backend PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_backend PRIVATE
    ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}"
    ANKI_DESKTOP_ROOT="${ANKI_DESKTOP_ROOT}")
anki_test(backend tst_backend)
set_tests_properties(backend PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/probe-collection"
)

add_executable(tst_api_index tests/tst_api_index.cpp)
target_link_libraries(tst_api_index PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_api_index PRIVATE
    ANKI_DESKTOP_ROOT="${ANKI_DESKTOP_ROOT}"
    ANKI_API_RS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/backend/src/api.rs")
anki_test(api_index tst_api_index)
set_tests_properties(api_index PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# WebView2 needs a real HWND, so this one does not run offscreen; it asserts the
# DOM that the render process actually produced, read back through ExecuteScript.
add_executable(tst_card_host tests/tst_card_host.cpp)
target_link_libraries(tst_card_host PRIVATE anki_core Qt6::Test)
add_test(NAME card_host COMMAND tst_card_host)
set_tests_properties(card_host PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR};PATH=path_list_prepend:${CMAKE_BINARY_DIR}"
    ENVIRONMENT "ANKI_QT_DATA_DIR=${CMAKE_BINARY_DIR}/card-host-profile"
    TIMEOUT 180
)

# Packaged-artifact check (docs/anki-qt/PACKAGING.md). Deliberately has no
# ANKI_CXX_DLL_DEFAULT: it only loads the dll sitting next to itself, so it
# passes only when the dist folder is actually complete.
add_executable(anki-qt-smoke tools/smoke_main.cpp)
target_link_libraries(anki-qt-smoke PRIVATE anki_core)

# B4/B6 shell drive inside a real window: QTest injects the clicks and the keys,
# the card assertions read the DOM back through the WebView2 host, so this one
# cannot run offscreen either. reviewer.cpp / browser.cpp are compiled straight
# into the test binary (they live outside anki_core), which keeps the shipped
# target's source list untouched.
add_executable(tst_window_e2e tests/tst_window_e2e.cpp src/reviewer.cpp src/browser.cpp)
target_link_libraries(tst_window_e2e PRIVATE anki_core Qt6::Test)
target_compile_definitions(tst_window_e2e PRIVATE ANKI_CXX_DLL_DEFAULT="${ANKI_CXX_DLL}")
add_test(NAME window_e2e COMMAND tst_window_e2e)
set_tests_properties(window_e2e PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_BIN_DIR};PATH=path_list_prepend:${CMAKE_BINARY_DIR}"
    ENVIRONMENT "ANKI_QT_DATA_DIR=${CMAKE_BINARY_DIR}/window-e2e-profile;ANKI_QT_COL_DIR=${CMAKE_BINARY_DIR}/window-e2e-collection"
    TIMEOUT 420
)
