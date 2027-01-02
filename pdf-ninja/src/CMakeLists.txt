# Core: document model, engine adapter, export. No Qt Widgets, testable without a window.
add_library(pdf_ninja_core STATIC
    core/pagegeometry.h core/pagegeometry.cpp
    core/documentmodel.h core/documentmodel.cpp
    core/pdfengine.h core/pdfengine.cpp
    core/pagescan.h core/pagescan.cpp
    core/contentedit.h core/contentedit.cpp
    core/textedit.h core/textedit.cpp
    core/rasterpage.h core/rasterpage.cpp
    core/ocrengine.h core/ocrengine.cpp
    core/ocrlayer.h core/ocrlayer.cpp
    core/exporter.h core/exporter.cpp
    core/safefile.h core/safefile.cpp
)
target_include_directories(pdf_ninja_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/core")
target_link_libraries(pdf_ninja_core PUBLIC pdf4qt_core Qt6::Core Qt6::Gui ZLIB::ZLIB
    PRIVATE ${PDF_NINJA_TESSERACT_TARGET} Freetype::Freetype $<$<PLATFORM_ID:Windows>:gdi32>)
qt_add_resources(pdf_ninja_core pdf_ninja_ocr_models
    PREFIX "/pdf-ninja/ocr"
    BASE "${PDF_NINJA_OCR_MODELS_DIR}"
    FILES "${PDF_NINJA_OCR_MODELS_DIR}/deu.traineddata" "${PDF_NINJA_OCR_MODELS_DIR}/eng.traineddata"
          "${PDF_NINJA_OCR_MODELS_DIR}/sci.traineddata")
target_compile_definitions(pdf_ninja_core PUBLIC
    PDF_NINJA_VERSION="${PDF_NINJA_VERSION_STRING}"
    PDF_NINJA_PDF4QT_VERSION="${PDF_NINJA_PDF4QT_VERSION}"
    PDF_NINJA_PDF4QT_COMMIT="${PDF_NINJA_PDF4QT_COMMIT}"
    QT_NO_EMIT)
if(MSVC)
    target_compile_options(pdf_ninja_core PRIVATE /W4)
else()
    target_compile_options(pdf_ninja_core PRIVATE -Wall -Wextra)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/app/CMakeLists.txt")
    add_subdirectory(app)
endif()
