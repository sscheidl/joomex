# Command line tool used by the export tests (tests/run_export_tests.py). Not part of the shipped package.
qt_add_executable(pdf-ninja-testtool tools/pdfninja_testtool.cpp)
target_link_libraries(pdf-ninja-testtool PRIVATE pdf_ninja_core Qt6::Gui)
if(QT6_IS_SHARED_LIBS_BUILD)
else()
    # Static Qt: the test tool runs headless with the offscreen platform plugin.
    qt_import_plugins(pdf-ninja-testtool INCLUDE Qt::QOffscreenIntegrationPlugin)
endif()

# Unit tests of the core (QtTest).
qt_add_executable(pdf-ninja-coretests core/tst_core.cpp)
target_link_libraries(pdf-ninja-coretests PRIVATE pdf_ninja_core Qt6::Test Qt6::Gui)
if(NOT QT6_IS_SHARED_LIBS_BUILD)
    qt_import_plugins(pdf-ninja-coretests INCLUDE Qt::QOffscreenIntegrationPlugin)
endif()
add_test(NAME core COMMAND pdf-ninja-coretests)
set_tests_properties(core PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
