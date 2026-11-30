cmake_minimum_required(VERSION 3.21)
project(HtmlSchoolEditorWin VERSION 1.0.0 LANGUAGES CXX)

# The full version with its pre-release label; every exe that leaves the repository has its own.
set(HSE_VERSION "${PROJECT_VERSION}-beta.6")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # no VC++ runtime needed on school computers

option(HSE_TEST_HOOKS "Test build: DevTools and the debugging port from HSE_DEBUG_PORT (never for pupils)" OFF)

# ---------------------------------------------------------------- portable core and its tests

add_library(hse_core STATIC src/core/json.cpp src/core/paths.cpp)
target_include_directories(hse_core PUBLIC src/core)
if(MSVC)
  target_compile_options(hse_core PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(hse_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()
add_executable(core_tests tests/core/core_tests.cpp)
target_link_libraries(core_tests PRIVATE hse_core)
if(MSVC)
  target_compile_options(core_tests PRIVATE /W4 /permissive- /utf-8)
endif()
add_test(NAME core_tests COMMAND core_tests)

# ---------------------------------------------------------------- resource boundary (1.0.0-beta.6, issue #40)
# Markup Ninja builds, tests and runs on its own. On every platform, before anything is generated: every source in
# ui/resources.json exists and lies inside this folder, by its written path and by its real path (links followed).
# tools/check-resources.mjs checks more (imports, files the interface names, paths into the frozen editor); it runs
# as the test resource_boundary when Node is found.
file(REAL_PATH "${CMAKE_CURRENT_SOURCE_DIR}" HSE_REAL_ROOT)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/ui/resources.json" HSE_MANIFEST)
string(JSON HSE_MANIFEST_FILES GET "${HSE_MANIFEST}" files)
string(JSON HSE_MANIFEST_COUNT LENGTH "${HSE_MANIFEST_FILES}")
math(EXPR HSE_MANIFEST_LAST "${HSE_MANIFEST_COUNT} - 1")
foreach(I RANGE ${HSE_MANIFEST_LAST})
  string(JSON KEY MEMBER "${HSE_MANIFEST_FILES}" ${I})
  string(JSON SRC GET "${HSE_MANIFEST_FILES}" "${KEY}")
  if(IS_ABSOLUTE "${SRC}")
    message(FATAL_ERROR "ui/resources.json: ${KEY} has an absolute source: ${SRC}")
  endif()
  get_filename_component(ABS "${SRC}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
  file(RELATIVE_PATH REL "${CMAKE_CURRENT_SOURCE_DIR}" "${ABS}")
  if(REL MATCHES "^\\.\\./" OR REL STREQUAL "..")
    message(FATAL_ERROR "ui/resources.json: ${KEY} lies outside Markup Ninja: ${SRC}")
  endif()
  if(NOT EXISTS "${ABS}" OR IS_DIRECTORY "${ABS}")
    message(FATAL_ERROR "ui/resources.json names a missing file: ${SRC}")
  endif()
  file(REAL_PATH "${ABS}" REAL)
  file(RELATIVE_PATH REL "${HSE_REAL_ROOT}" "${REAL}")
  if(REL MATCHES "^\\.\\./" OR REL STREQUAL "..")
    message(FATAL_ERROR "ui/resources.json: ${KEY} leads outside Markup Ninja: ${SRC} -> ${REAL}")
  endif()
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ui/resources.json")
find_program(HSE_NODE node)
if(HSE_NODE)
  add_test(NAME resource_boundary COMMAND "${HSE_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check-resources.mjs" --root "${CMAKE_CURRENT_SOURCE_DIR}")
else()
  message(STATUS "Node not found: the test resource_boundary (tools/check-resources.mjs) is not registered; run it by hand.")
endif()

if(NOT WIN32)
  message(STATUS "Not Windows: only the portable core and its tests are built.")
  return()
endif()

# ---------------------------------------------------------------- WebView2 SDK (tools/fetch-webview2.ps1)

set(WEBVIEW2_DIR "${CMAKE_SOURCE_DIR}/third_party/webview2" CACHE PATH "Unpacked Microsoft.Web.WebView2 NuGet package")
if(NOT EXISTS "${WEBVIEW2_DIR}/build/native/include/WebView2.h")
  message(FATAL_ERROR "WebView2 SDK not found in ${WEBVIEW2_DIR}. Run: powershell -ExecutionPolicy Bypass -File tools\\fetch-webview2.ps1")
endif()
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(WEBVIEW2_ARCH x64)
else()
  set(WEBVIEW2_ARCH x86)
endif()

# ---------------------------------------------------------------- user interface as resources (ui/resources.json)

set(GEN "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GEN}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/ui/resources.json")
file(READ "${CMAKE_SOURCE_DIR}/ui/resources.json" UI_JSON)
string(JSON UI_FILES GET "${UI_JSON}" files)
string(JSON UI_COUNT LENGTH "${UI_FILES}")
math(EXPR UI_LAST "${UI_COUNT} - 1")
set(UI_RC "#pragma code_page(65001)\n")
set(UI_INC "")
set(UI_DEPS "")
foreach(I RANGE ${UI_LAST})
  string(JSON KEY MEMBER "${UI_FILES}" ${I})
  string(JSON SRC GET "${UI_FILES}" "${KEY}")
  get_filename_component(ABS "${SRC}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
  if(NOT EXISTS "${ABS}")
    message(FATAL_ERROR "ui/resources.json names a missing file: ${SRC}")
  endif()
  file(TO_NATIVE_PATH "${ABS}" NATIVE)
  string(REPLACE "\\" "\\\\" NATIVE "${NATIVE}")
  get_filename_component(EXT "${ABS}" LAST_EXT)
  if(EXT STREQUAL ".html")
    set(CT "text/html; charset=utf-8")
  elseif(EXT STREQUAL ".css")
    set(CT "text/css; charset=utf-8")
  elseif(EXT STREQUAL ".js")
    set(CT "text/javascript; charset=utf-8")
  elseif(EXT STREQUAL ".svg")
    set(CT "image/svg+xml")
  elseif(EXT STREQUAL ".webp")
    set(CT "image/webp")
  elseif(EXT STREQUAL ".png")
    set(CT "image/png")
  else()
    set(CT "application/octet-stream")
  endif()
  string(APPEND UI_RC "UI_RES_${I} RCDATA \"${NATIVE}\"\n")
  string(APPEND UI_INC "{L\"${KEY}\", L\"UI_RES_${I}\", \"${CT}\"},\n")
  list(APPEND UI_DEPS "${ABS}")
endforeach()
file(WRITE "${GEN}/ui_resources.rc" "${UI_RC}")
file(WRITE "${GEN}/ui_resources.inc" "${UI_INC}")
set_source_files_properties("${GEN}/ui_resources.rc" PROPERTIES OBJECT_DEPENDS "${UI_DEPS}")
# The native icon (branding, branding-assets.json): an absolute path in the generated resource script, and a rebuild
# of the resources when only the icon changes.
set(HSE_ICON "${CMAKE_SOURCE_DIR}/src/win/markup-ninja.ico")
file(TO_NATIVE_PATH "${HSE_ICON}" HSE_ICON_RC_PATH)
string(REPLACE "\\" "\\\\" HSE_ICON_RC_PATH "${HSE_ICON_RC_PATH}")
configure_file(src/win/app.rc.in "${GEN}/app.rc" @ONLY)
set_source_files_properties("${GEN}/app.rc" PROPERTIES OBJECT_DEPENDS "${HSE_ICON}")

# ---------------------------------------------------------------- the program

add_executable(HtmlSchulEditor WIN32
  src/win/main.cpp
  src/win/app.cpp
  src/win/winutil.cpp
  src/win/project.cpp
  src/win/app.manifest
  "${GEN}/app.rc"
  "${GEN}/ui_resources.rc")
# The file pupils and teachers see is MarkupNinja.exe (owner, 2026-11-28); the target keeps its old name inside the
# build, and the registry key, the data folder in %LOCALAPPDATA% and the window class stay "HtmlSchoolEditor", so
# remembered settings and rescue copies stay where they are.
set_target_properties(HtmlSchulEditor PROPERTIES OUTPUT_NAME "MarkupNinja")
target_include_directories(HtmlSchulEditor PRIVATE "${GEN}" "${WEBVIEW2_DIR}/build/native/include")
target_compile_definitions(HtmlSchulEditor PRIVATE UNICODE _UNICODE NOMINMAX HSE_VERSION="${HSE_VERSION}"
  $<$<BOOL:${HSE_TEST_HOOKS}>:HSE_TEST_HOOKS>)
target_compile_options(HtmlSchulEditor PRIVATE /W4 /permissive- /utf-8 /EHsc)
target_link_libraries(HtmlSchulEditor PRIVATE hse_core
  "${WEBVIEW2_DIR}/build/native/${WEBVIEW2_ARCH}/WebView2LoaderStatic.lib"
  shlwapi shell32 ole32 advapi32 user32 version)
