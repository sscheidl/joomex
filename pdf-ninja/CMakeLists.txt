cmake_minimum_required(VERSION 3.24)

project(PDFNinja VERSION 1.2.0 LANGUAGES CXX)
set(PDF_NINJA_VERSION_STRING "1.2.0-rc.2")

# Pinned upstream engine (see docs/UPSTREAM.md). Tag and commit must change together.
set(PDF_NINJA_PDF4QT_VERSION "1.7.1.0")
set(PDF_NINJA_PDF4QT_TAG "v1.7.1.0")
set(PDF_NINJA_PDF4QT_COMMIT "ad154731d1a92c4c0c626ec813b7fa8d69d09e7c")

option(PDF_NINJA_BUILD_TESTS "Build the tests and the test command line tool" ON)
set(PDF_NINJA_PDF4QT_SOURCE_DIR "" CACHE PATH "Checkout of PDF4QT at the pinned commit (fetched when empty)")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # One executable without the Visual C++ redistributable: static C/C++ runtime everywhere.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8 /permissive- /Zc:__cplusplus)
    # Debug information in separate PDB files for stack traces in CI (not shipped). /Z7 does not change the generated
    # code; only the PDB file name is embedded in the executable, no build path.
    add_compile_options(/Z7)
    add_link_options(/DEBUG /INCREMENTAL:NO /PDBALTPATH:%_PDB%)
endif()

if(NOT PDF_NINJA_PDF4QT_SOURCE_DIR)
    include(FetchContent)
    FetchContent_Declare(pdf4qt
        GIT_REPOSITORY https://github.com/JakubMelka/PDF4QT.git
        GIT_TAG ${PDF_NINJA_PDF4QT_COMMIT}
        GIT_SHALLOW FALSE
        SOURCE_SUBDIR do-not-add-upstream-project)
    FetchContent_MakeAvailable(pdf4qt)
    set(PDF_NINJA_PDF4QT_SOURCE_DIR "${pdf4qt_SOURCE_DIR}" CACHE PATH "" FORCE)
endif()

# The checkout must be exactly the pinned commit, when it is a git checkout.
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${PDF_NINJA_PDF4QT_SOURCE_DIR}/.git")
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${PDF_NINJA_PDF4QT_SOURCE_DIR}" rev-parse HEAD
                    OUTPUT_VARIABLE _pdf4qt_head OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _pdf4qt_rc)
    if(NOT _pdf4qt_rc EQUAL 0 OR NOT _pdf4qt_head STREQUAL PDF_NINJA_PDF4QT_COMMIT)
        message(FATAL_ERROR "PDF4QT checkout is at '${_pdf4qt_head}', expected ${PDF_NINJA_PDF4QT_COMMIT}.")
    endif()
endif()

find_package(Qt6 6.9 REQUIRED COMPONENTS Core Gui Widgets Svg Xml Network Concurrent)
if(PDF_NINJA_BUILD_TESTS)
    find_package(Qt6 6.9 REQUIRED COMPONENTS Test)
endif()

find_package(Tesseract CONFIG QUIET)
if(TARGET Tesseract::libtesseract)
    set(PDF_NINJA_TESSERACT_TARGET Tesseract::libtesseract)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(TESSERACT REQUIRED IMPORTED_TARGET tesseract>=5)
    set(PDF_NINJA_TESSERACT_TARGET PkgConfig::TESSERACT)
endif()
include(cmake/OcrModels.cmake)

find_package(OpenSSL 3.0 REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Freetype REQUIRED)
find_package(OpenJPEG CONFIG REQUIRED)
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_package(blend2d CONFIG REQUIRED)
find_package(Clipper2 CONFIG REQUIRED)
find_package(lcms2 CONFIG QUIET)
if(TARGET lcms2::lcms2)
    set(LCMS2_LIBRARIES lcms2::lcms2)
else()
    find_library(LCMS2_LIBRARIES NAMES lcms2 REQUIRED)
endif()

set(CMAKE_AUTOMOC ON)
include(cmake/Pdf4QtCore.cmake)

add_subdirectory(src)

if(PDF_NINJA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
