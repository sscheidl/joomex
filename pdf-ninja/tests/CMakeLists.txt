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
set_tests_properties(core PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=120000")

# Interface tests with generated fixtures; run also with a device pixel ratio of 2 (High-DPI).
find_package(Python3 COMPONENTS Interpreter)
if(TARGET pdf_ninja_ui AND Python3_Interpreter_FOUND)
    qt_add_executable(pdf-ninja-guitests gui/tst_gui.cpp)
    target_link_libraries(pdf-ninja-guitests PRIVATE pdf_ninja_ui Qt6::Test)
    if(NOT QT6_IS_SHARED_LIBS_BUILD)
        qt_import_plugins(pdf-ninja-guitests INCLUDE Qt::QOffscreenIntegrationPlugin)
    endif()
    set(_fixtures "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
    add_test(NAME fixtures COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/make_fixtures.py" "${_fixtures}")
    set_tests_properties(fixtures PROPERTIES FIXTURES_SETUP pdfs)
    add_test(NAME gui COMMAND pdf-ninja-guitests)
    add_test(NAME gui-hidpi COMMAND pdf-ninja-guitests)
    set_tests_properties(gui PROPERTIES TIMEOUT 300 FIXTURES_REQUIRED pdfs ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=120000;PDF_NINJA_FIXTURES=${_fixtures}")
    set_tests_properties(gui-hidpi PROPERTIES TIMEOUT 300 FIXTURES_REQUIRED pdfs ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=120000;QT_SCALE_FACTOR=2;PDF_NINJA_FIXTURES=${_fixtures}")
endif()
