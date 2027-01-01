# The tests and the test tool run headless with the offscreen platform plugin. A static Qt only contains it when
# qtbase was built with FreeType (vcpkg feature "freetype"); without it qt_import_plugins() would silently do nothing
# and every test would stop at start-up ("no Qt platform plugin").
if(NOT QT6_IS_SHARED_LIBS_BUILD AND NOT TARGET Qt6::QOffscreenIntegrationPlugin)
    message(FATAL_ERROR "The static Qt has no offscreen platform plugin (build qtbase with the feature freetype).")
endif()
# Qt writes its messages to stderr also when the process has no console (CI); otherwise they go to the debugger
# output and a fatal error opens a message box that nobody closes.
set(_test_env "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1;QTEST_FUNCTION_TIMEOUT=120000")

# Command line tool used by the export tests (tests/run_export_tests.py). Not part of the shipped package.
qt_add_executable(pdf-ninja-testtool tools/pdfninja_testtool.cpp tools/editroundtrip.cpp)
target_link_libraries(pdf-ninja-testtool PRIVATE pdf_ninja_core Qt6::Gui)
if(QT6_IS_SHARED_LIBS_BUILD)
else()
    # Static Qt: the test tool runs headless with the offscreen platform plugin. "fallback-fonts" measures the fonts
    # of the system as the application sees them, so it needs the platform plugin of the application as well.
    if(WIN32 AND TARGET Qt6::QWindowsIntegrationPlugin)
        qt_import_plugins(pdf-ninja-testtool INCLUDE Qt::QOffscreenIntegrationPlugin Qt::QWindowsIntegrationPlugin)
    else()
        qt_import_plugins(pdf-ninja-testtool INCLUDE Qt::QOffscreenIntegrationPlugin)
    endif()
endif()

# Unit tests of the core (QtTest).
qt_add_executable(pdf-ninja-coretests core/tst_core.cpp)
target_link_libraries(pdf-ninja-coretests PRIVATE pdf_ninja_core Qt6::Test Qt6::Gui)
if(NOT QT6_IS_SHARED_LIBS_BUILD)
    qt_import_plugins(pdf-ninja-coretests INCLUDE Qt::QOffscreenIntegrationPlugin)
endif()
add_test(NAME core COMMAND pdf-ninja-coretests)
set_tests_properties(core PROPERTIES TIMEOUT 120 ENVIRONMENT "${_test_env}")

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
    set_tests_properties(gui PROPERTIES TIMEOUT 300 FIXTURES_REQUIRED pdfs ENVIRONMENT "${_test_env};PDF_NINJA_FIXTURES=${_fixtures}")
    set_tests_properties(gui-hidpi PROPERTIES TIMEOUT 300 FIXTURES_REQUIRED pdfs ENVIRONMENT "${_test_env};QT_SCALE_FACTOR=2;PDF_NINJA_FIXTURES=${_fixtures}")
endif()
# Every interface text has a German translation (src/app/i18n/de.json) and every translation belongs to a text.
if(Python3_Interpreter_FOUND)
    add_test(NAME translations COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/check_translations.py")
endif()
