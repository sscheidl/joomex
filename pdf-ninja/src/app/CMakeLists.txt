# The application: one executable, PDF-Ninja.exe on Windows.
set(PDF_NINJA_RESOURCE_ROOT "${CMAKE_CURRENT_BINARY_DIR}/resources")
file(MAKE_DIRECTORY "${PDF_NINJA_RESOURCE_ROOT}/licenses")
configure_file("${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${PDF_NINJA_RESOURCE_ROOT}/THIRD_PARTY_NOTICES.md" COPYONLY)
configure_file("${PROJECT_SOURCE_DIR}/LICENSE" "${PDF_NINJA_RESOURCE_ROOT}/licenses/PDF-Ninja-LICENSE.txt" COPYONLY)
configure_file("${PDF_NINJA_PDF4QT_SOURCE_DIR}/LICENSE" "${PDF_NINJA_RESOURCE_ROOT}/licenses/PDF4QT-LICENSE.txt" COPYONLY)
configure_file("${PDF_NINJA_PDF4QT_SOURCE_DIR}/Pdf4QtLibCore/cmaps/LICENSE.txt" "${PDF_NINJA_RESOURCE_ROOT}/licenses/Adobe-CMap-resources-LICENSE.txt" COPYONLY)
configure_file("${PDF_NINJA_PDF4QT_SOURCE_DIR}/Pdf4QtLibCore/liberation-fonts-ttf/LICENSE" "${PDF_NINJA_RESOURCE_ROOT}/licenses/Liberation-fonts-LICENSE.txt" COPYONLY)
set(_pdf_ninja_resources THIRD_PARTY_NOTICES.md licenses/PDF-Ninja-LICENSE.txt licenses/PDF4QT-LICENSE.txt
    licenses/Adobe-CMap-resources-LICENSE.txt licenses/Liberation-fonts-LICENSE.txt licenses/tessdata-fast-LICENSE.txt
    licenses/tessdata-best-LICENSE.txt licenses/science-ocr-model-NOTICE.txt)
configure_file("${PDF_NINJA_OCR_MODELS_DIR}/LICENSE" "${PDF_NINJA_RESOURCE_ROOT}/licenses/tessdata-fast-LICENSE.txt" COPYONLY)
configure_file("${PDF_NINJA_OCR_MODELS_DIR}/tessdata-best-LICENSE" "${PDF_NINJA_RESOURCE_ROOT}/licenses/tessdata-best-LICENSE.txt" COPYONLY)
configure_file("${PROJECT_SOURCE_DIR}/licenses/science-ocr-model-NOTICE.txt" "${PDF_NINJA_RESOURCE_ROOT}/licenses/science-ocr-model-NOTICE.txt" COPYONLY)
# Qt under the LGPL-3.0: license texts, Qt's internal third-party notices and where to get the source (licenses/).
foreach(_file IN ITEMS LGPL-3.0.txt GPL-3.0.txt Qt-third-party-attributions.md SOURCE.txt)
    configure_file("${PROJECT_SOURCE_DIR}/licenses/${_file}" "${PDF_NINJA_RESOURCE_ROOT}/licenses/${_file}" COPYONLY)
    list(APPEND _pdf_ninja_resources "licenses/${_file}")
endforeach()

# License texts of the linked third-party components (collected by the build script from vcpkg, one file each).
set(PDF_NINJA_LICENSE_DIR "" CACHE PATH "Folder with license texts of the linked dependencies, embedded into the executable")
if(PDF_NINJA_LICENSE_DIR)
    file(GLOB _licenses RELATIVE "${PDF_NINJA_LICENSE_DIR}" "${PDF_NINJA_LICENSE_DIR}/*.txt")
    foreach(_license IN LISTS _licenses)
        configure_file("${PDF_NINJA_LICENSE_DIR}/${_license}" "${PDF_NINJA_RESOURCE_ROOT}/licenses/${_license}" COPYONLY)
        list(APPEND _pdf_ninja_resources "licenses/${_license}")
    endforeach()
endif()

# Without an explicit folder: the copyright files of the vcpkg packages that the build installed.
if(NOT PDF_NINJA_LICENSE_DIR AND DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    file(GLOB _copyrights "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*/copyright")
    foreach(_copyright IN LISTS _copyrights)
        get_filename_component(_port_dir "${_copyright}" DIRECTORY)
        get_filename_component(_port "${_port_dir}" NAME)
        configure_file("${_copyright}" "${PDF_NINJA_RESOURCE_ROOT}/licenses/vcpkg-${_port}.txt" COPYONLY)
        list(APPEND _pdf_ninja_resources "licenses/vcpkg-${_port}.txt")
    endforeach()
endif()

# Interface classes as a library, so the GUI tests can use them without main().
add_library(pdf_ninja_ui STATIC
    mainwindow.h mainwindow.cpp
    pageview.h pageview.cpp
    newtextdialog.h newtextdialog.cpp
    thumbnails.h thumbnails.cpp
    renderservice.h renderservice.cpp
    language.h language.cpp
    icons.h icons.cpp
)
# German interface texts (JSON table, see language.cpp and tests/check_translations.py).
qt_add_resources(pdf_ninja_ui pdf_ninja_i18n
    PREFIX "/pdf-ninja/i18n"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/i18n"
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/i18n/de.json")
target_include_directories(pdf_ninja_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(pdf_ninja_ui PUBLIC pdf_ninja_core Qt6::Widgets Qt6::Concurrent)
if(MSVC)
    target_compile_options(pdf_ninja_ui PRIVATE /W4)
endif()

# Branding (window icon, About picture, Windows icon of the EXE): embedded when the approved first-party graphics are
# in pdf-ninja/assets/ (listed in pdf-ninja/branding-assets.json); without them the program builds with Qt's defaults.
set(PDF_NINJA_ASSETS "${PROJECT_SOURCE_DIR}/assets")
set(_pdf_ninja_branding_files pdf-ninja-hero.png pdf-ninja-icon-16.png pdf-ninja-icon-24.png pdf-ninja-icon-32.png
    pdf-ninja-icon-48.png pdf-ninja-icon-64.png pdf-ninja-icon-128.png pdf-ninja-icon-256.png)
set(PDF_NINJA_HAS_BRANDING ON)
foreach(_file IN LISTS _pdf_ninja_branding_files ITEMS pdf-ninja.ico)
    if(NOT EXISTS "${PDF_NINJA_ASSETS}/${_file}")
        set(PDF_NINJA_HAS_BRANDING OFF)
    endif()
endforeach()
if(PDF_NINJA_HAS_BRANDING)
    file(MAKE_DIRECTORY "${PDF_NINJA_RESOURCE_ROOT}/branding")
    foreach(_file IN LISTS _pdf_ninja_branding_files)
        configure_file("${PDF_NINJA_ASSETS}/${_file}" "${PDF_NINJA_RESOURCE_ROOT}/branding/${_file}" COPYONLY)
        list(APPEND _pdf_ninja_resources "branding/${_file}")
    endforeach()
    message(STATUS "PDF Ninja: branding graphics embedded")
else()
    message(STATUS "PDF Ninja: no branding graphics in ${PDF_NINJA_ASSETS} - building without them")
endif()

set(_pdf_ninja_windows_resources)
if(WIN32)
    # Version information (Explorer → Properties → Details) and, with branding, the icon of the EXE.
    string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" _ "${PROJECT_VERSION}")
    set(PDF_NINJA_RC_VERSION "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")
    set(PDF_NINJA_RC_VERSION_TEXT "${PDF_NINJA_VERSION_STRING}")
    if(PDF_NINJA_HAS_BRANDING)
        file(TO_CMAKE_PATH "${PDF_NINJA_ASSETS}/pdf-ninja.ico" _ico)
        set(PDF_NINJA_RC_ICON "IDI_APPICON ICON \"${_ico}\"")
    else()
        set(PDF_NINJA_RC_ICON "")
    endif()
    configure_file(pdf-ninja.rc.in "${CMAKE_CURRENT_BINARY_DIR}/pdf-ninja.rc" @ONLY)
    set(_pdf_ninja_windows_resources "${CMAKE_CURRENT_BINARY_DIR}/pdf-ninja.rc")
endif()

qt_add_executable(PDF-Ninja WIN32 main.cpp ${_pdf_ninja_windows_resources})
if(PDF_NINJA_HAS_BRANDING)
    target_compile_definitions(PDF-Ninja PRIVATE PDF_NINJA_HAS_BRANDING)
    target_compile_definitions(pdf_ninja_ui PRIVATE PDF_NINJA_HAS_BRANDING)
endif()
list(TRANSFORM _pdf_ninja_resources PREPEND "${PDF_NINJA_RESOURCE_ROOT}/")
qt_add_resources(PDF-Ninja pdf_ninja_resources
    PREFIX "/pdf-ninja"
    BASE "${PDF_NINJA_RESOURCE_ROOT}"
    FILES ${_pdf_ninja_resources})
target_link_libraries(PDF-Ninja PRIVATE pdf_ninja_ui)
if(WIN32)
    target_link_libraries(PDF-Ninja PRIVATE Psapi)
    set_target_properties(PDF-Ninja PROPERTIES OUTPUT_NAME "PDF-Ninja")
endif()
if(MSVC)
    target_compile_options(PDF-Ninja PRIVATE /W4)
    # Smaller executable: remove unreferenced functions and data, fold identical code.
    target_link_options(PDF-Ninja PRIVATE /OPT:REF /OPT:ICF)
endif()
