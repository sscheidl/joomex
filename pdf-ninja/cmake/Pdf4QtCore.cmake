# Builds the PDF engine of the pinned PDF4QT release (Pdf4QtLibCore) as a STATIC library for PDF Ninja.
#
# Upstream declares the core library as SHARED and builds every application with it. PDF Ninja needs one
# self-contained executable, so the same source list is compiled here into a static library. Nothing in the
# upstream tree is changed: the source list is read from the upstream CMakeLists.txt of the pinned commit,
# and only two generated headers (export macros, config.h) are provided by this file.
#
# Corrections of PDF Ninja to the engine are patch files in patches/pdf4qt/*.diff (listed in docs/UPSTREAM.md).
# They are applied to COPIES in the build directory, and the copies are compiled in place of the originals.
#
# Input:  PDF_NINJA_PDF4QT_SOURCE_DIR - checkout of PDF4QT at the commit pinned in docs/UPSTREAM.md
# Output: target pdf4qt_core (STATIC) with the upstream include directory as PUBLIC include path

set(_pdf4qt_core_dir "${PDF_NINJA_PDF4QT_SOURCE_DIR}/Pdf4QtLibCore")
if(NOT EXISTS "${_pdf4qt_core_dir}/CMakeLists.txt")
    message(FATAL_ERROR "PDF4QT core sources not found in '${_pdf4qt_core_dir}'.")
endif()

file(READ "${_pdf4qt_core_dir}/CMakeLists.txt" _pdf4qt_core_cmake)
string(REGEX MATCH "add_library\\(Pdf4QtLibCore SHARED([^)]*)\\)" _pdf4qt_match "${_pdf4qt_core_cmake}")
if(NOT _pdf4qt_match)
    message(FATAL_ERROR "The source list of Pdf4QtLibCore was not found. Is the pinned upstream commit checked out?")
endif()
string(REGEX REPLACE "[ \t\r\n]+" ";" _pdf4qt_entries "${CMAKE_MATCH_1}")

set(_pdf4qt_sources "")
foreach(_entry IN LISTS _pdf4qt_entries)
    if(_entry STREQUAL "")
        continue()
    endif()
    # The Adobe Approved Trust List is used only to verify digital signatures, which PDF Ninja does not do.
    # The upstream OCR catalog refers to model downloads; PDF Ninja bundles its own OCR models.
    if(_entry STREQUAL "aatl.qrc" OR _entry STREQUAL "ocr.qrc")
        continue()
    endif()
    list(APPEND _pdf4qt_sources "${_pdf4qt_core_dir}/${_entry}")
endforeach()

# Patches of PDF Ninja. Every file a patch names is copied to the build directory, the patches are applied to the
# copies in the order of their names, and each copy replaces its original in the source list. Copy and patch go
# through the same conversion of line ends (CRLF to LF on reading, the line end of the system on writing): the
# upstream .gitattributes checks text out with CRLF on every system, while the patches are stored with LF. Only .cpp files of Pdf4QtLibCore/sources can
# be patched this way: a copied header would not shadow the original for the other sources.
file(GLOB _pdf4qt_patches CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/../patches/pdf4qt/*.diff")
list(SORT _pdf4qt_patches)
set(PDF_NINJA_PDF4QT_PATCHES "")
if(_pdf4qt_patches)
    find_package(Git REQUIRED)
    set(_pdf4qt_patch_work "${CMAKE_BINARY_DIR}/pdf4qt_patched/work")
    set(_pdf4qt_patch_out "${CMAKE_BINARY_DIR}/pdf4qt_patched/sources")
    file(REMOVE_RECURSE "${_pdf4qt_patch_work}")
    file(MAKE_DIRECTORY "${_pdf4qt_patch_work}")
    set(_pdf4qt_patched_files "")
    foreach(_patch IN LISTS _pdf4qt_patches)
        get_filename_component(_patch_name "${_patch}" NAME)
        list(APPEND PDF_NINJA_PDF4QT_PATCHES "${_patch_name}")
        # The glob above notices a patch that is added or removed; this notices a patch whose content changes, so an
        # existing build directory never keeps the engine of an earlier version of a patch (review of 2027-01-01,
        # A6-M1).
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_patch}")
        file(READ "${_patch}" _patch_text)
        string(REPLACE "\r\n" "\n" _patch_text "${_patch_text}")
        file(WRITE "${_pdf4qt_patch_work}/${_patch_name}" "${_patch_text}")
        string(REGEX MATCHALL "\n\\+\\+\\+ b/[^\n]+" _patch_targets "${_patch_text}")
        if(NOT _patch_targets)
            message(FATAL_ERROR "Patch ${_patch_name} names no file.")
        endif()
        foreach(_target IN LISTS _patch_targets)
            string(REGEX REPLACE "^\n\\+\\+\\+ b/" "" _target "${_target}")
            if(NOT _target MATCHES "^Pdf4QtLibCore/sources/[A-Za-z0-9_]+\\.cpp$")
                message(FATAL_ERROR "Patch ${_patch_name} changes '${_target}'. Only .cpp files in Pdf4QtLibCore/sources can be patched.")
            endif()
            if(NOT _target IN_LIST _pdf4qt_patched_files)
                list(FIND _pdf4qt_sources "${PDF_NINJA_PDF4QT_SOURCE_DIR}/${_target}" _index)
                if(_index EQUAL -1)
                    message(FATAL_ERROR "Patch ${_patch_name} changes '${_target}', which is not in the source list of Pdf4QtLibCore.")
                endif()
                list(APPEND _pdf4qt_patched_files "${_target}")
                file(READ "${PDF_NINJA_PDF4QT_SOURCE_DIR}/${_target}" _original)
                string(REPLACE "\r\n" "\n" _original "${_original}")
                file(WRITE "${_pdf4qt_patch_work}/${_target}" "${_original}")
                file(WRITE "${_pdf4qt_patch_work}/original/${_target}" "${_original}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PDF_NINJA_PDF4QT_SOURCE_DIR}/${_target}")
            endif()
        endforeach()
        # GIT_CEILING_DIRECTORIES: the build directory may lie inside a repository; git would then take the paths of
        # the patch relative to that repository and skip them without an error.
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${CMAKE_BINARY_DIR}/pdf4qt_patched"
                                "${GIT_EXECUTABLE}" apply --verbose "${_pdf4qt_patch_work}/${_patch_name}"
                        WORKING_DIRECTORY "${_pdf4qt_patch_work}"
                        RESULT_VARIABLE _patch_result OUTPUT_VARIABLE _patch_output ERROR_VARIABLE _patch_output)
        if(NOT _patch_result EQUAL 0)
            message(FATAL_ERROR "Patch ${_patch_name} does not apply to the PDF4QT sources (is the pinned commit checked out?):\n${_patch_output}")
        endif()
    endforeach()
    foreach(_target IN LISTS _pdf4qt_patched_files)
        file(SHA256 "${_pdf4qt_patch_work}/${_target}" _hash_patched)
        file(SHA256 "${_pdf4qt_patch_work}/original/${_target}" _hash_original)
        if(_hash_patched STREQUAL _hash_original)
            message(FATAL_ERROR "'${_target}' is unchanged after the patches: they were not applied.")
        endif()
        # configure_file writes only when the content differs, so a new configuration does not recompile the engine.
        configure_file("${_pdf4qt_patch_work}/${_target}" "${_pdf4qt_patch_out}/${_target}" COPYONLY)
        list(FIND _pdf4qt_sources "${PDF_NINJA_PDF4QT_SOURCE_DIR}/${_target}" _index)
        list(REMOVE_AT _pdf4qt_sources ${_index})
        list(INSERT _pdf4qt_sources ${_index} "${_pdf4qt_patch_out}/${_target}")
    endforeach()
    list(LENGTH _pdf4qt_patched_files _pdf4qt_patched_count)
    list(JOIN PDF_NINJA_PDF4QT_PATCHES ", " _pdf4qt_patch_names)
    message(STATUS "PDF Ninja: ${_pdf4qt_patched_count} engine sources patched (${_pdf4qt_patch_names})")
endif()
list(LENGTH _pdf4qt_sources _pdf4qt_count)
message(STATUS "PDF Ninja: ${_pdf4qt_count} source entries of Pdf4QtLibCore compiled statically")

# Generated headers. Static linking: the export macro is empty.
set(_pdf4qt_gen "${CMAKE_BINARY_DIR}/pdf4qt_generated")
file(WRITE "${_pdf4qt_gen}/pdf4qtlibcore_export.h.in"
"#ifndef PDF4QTLIBCORE_EXPORT_H\n#define PDF4QTLIBCORE_EXPORT_H\n/* Generated by PDF Ninja: static build of Pdf4QtLibCore, no symbol export. */\n#define PDF4QTLIBCORESHARED_EXPORT\n#endif\n")
configure_file("${_pdf4qt_gen}/pdf4qtlibcore_export.h.in" "${_pdf4qt_gen}/pdf4qtlibcore_export.h" COPYONLY)

# config.h of upstream: relative directories of plugins, translations and OCR data. PDF Ninja loads none of them;
# the values point to directories that are never created next to the executable.
set(PDF4QT_PLUGINS_RELATIVE_PATH "pdfplugins-unused")
set(PDF4QT_TRANSLATIONS_RELATIVE_PATH "translations-unused")
set(PDF4QT_OCR_DATA_RELATIVE_PATH "ocr-unused")
configure_file("${PDF_NINJA_PDF4QT_SOURCE_DIR}/config.h.cmake" "${_pdf4qt_gen}/config.h")

add_library(pdf4qt_core STATIC ${_pdf4qt_sources})
set_target_properties(pdf4qt_core PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)
set_property(TARGET pdf4qt_core PROPERTY AUTORCC_OPTIONS "--threshold;0;--compress;9")
target_compile_definitions(pdf4qt_core PRIVATE PDF4QTLIBCORE_LIBRARY QT_NO_EMIT PDF4QT_PROJECT_VERSION="${PDF_NINJA_PDF4QT_VERSION}")
target_include_directories(pdf4qt_core PUBLIC "${_pdf4qt_core_dir}/sources" "${_pdf4qt_gen}")
target_link_libraries(pdf4qt_core PUBLIC Qt6::Core Qt6::Gui Qt6::Xml Qt6::Svg Qt6::Network)
target_link_libraries(pdf4qt_core PUBLIC ${LCMS2_LIBRARIES} OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB Freetype::Freetype
                      openjp2 JPEG::JPEG PNG::PNG blend2d::blend2d Clipper2::Clipper2)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND UNIX)
    find_package(TBB REQUIRED)
    target_link_libraries(pdf4qt_core PUBLIC TBB::tbb)
endif()
if(UNIX AND NOT APPLE)
    # pdffont.cpp uses fontconfig for system font substitution on Linux (Windows uses GDI instead).
    find_package(Fontconfig REQUIRED)
    target_link_libraries(pdf4qt_core PUBLIC Fontconfig::Fontconfig)
endif()
if(MSVC)
    target_compile_options(pdf4qt_core PRIVATE /bigobj /W3 /wd4127 /wd4702 /wd5054)
    target_link_libraries(pdf4qt_core PUBLIC Mscms Gdi32 User32 Crypt32 Secur32 Ws2_32 Advapi32)
elseif(MINGW)
    target_compile_options(pdf4qt_core PRIVATE "-Wa,-mbig-obj")
endif()
