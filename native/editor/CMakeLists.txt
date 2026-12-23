# kerfkite-editor: KerfKite Studio's native editor, Qt 6 Widgets over the core (docs/NATIVE-EDITOR.md). Included by
# native/CMakeLists.txt when Qt 6 is found. Qt is linked as shared libraries, which stay files that can be replaced
# (LGPL 3); the editor's own code is MIT like the rest.
set(CMAKE_AUTOMOC ON)

file(READ ${CMAKE_CURRENT_SOURCE_DIR}/default_settings.json KERFKITE_EDITOR_DEFAULTS_JSON)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/default_settings.json)
configure_file(default_settings.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/default_settings.hpp @ONLY)

# The document and its JSON need no Qt: the tests run them without a display.
add_library(kerfkite_editor_document STATIC doc_json.cpp document.cpp)
target_include_directories(kerfkite_editor_document PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
if(MSVC)
  target_compile_options(kerfkite_editor_document PRIVATE /utf-8 /W3)
else()
  target_compile_options(kerfkite_editor_document PRIVATE -Wall -Wextra)
endif()

add_executable(kerfkite-editor WIN32 MACOSX_BUNDLE main.cpp main_window.cpp canvas.cpp machining.cpp)
target_compile_definitions(kerfkite-editor PRIVATE KERFKITE_VERSION="${KERFKITE_VERSION}")
target_link_libraries(kerfkite-editor PRIVATE kerfkite_editor_document kerfkite_core Qt6::Widgets)
set_target_properties(kerfkite-editor PROPERTIES
  MACOSX_BUNDLE_BUNDLE_NAME "KerfKite Studio"
  MACOSX_BUNDLE_GUI_IDENTIFIER "org.kerfkite.studio.editor"
  MACOSX_BUNDLE_BUNDLE_VERSION "${KERFKITE_VERSION}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${KERFKITE_VERSION}")
# On Windows the editor is a windowed program (Qt's entry point supplies WinMain). Its command-line modes still write
# to standard output and error when they are redirected, as the tests do.

add_executable(kerfkite-editor-tests tests/editor_tests.cpp)
target_link_libraries(kerfkite-editor-tests PRIVATE kerfkite_editor_document)
if(MSVC)
  target_compile_options(kerfkite-editor-tests PRIVATE /utf-8)
endif()
add_test(NAME editor-document COMMAND kerfkite-editor-tests)
add_test(NAME editor-render COMMAND kerfkite-editor --render ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/layers.cncstudio.json
         ${CMAKE_CURRENT_BINARY_DIR}/editor-render.png 1000 700)
set_tests_properties(editor-render PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
if(WIN32 AND DEFINED QT6_INSTALL_PREFIX AND NOT CMAKE_VERSION VERSION_LESS 3.22)
  # Where it was built the editor finds Qt's libraries and its off-screen platform in Qt's own folders.
  set_tests_properties(editor-render PROPERTIES ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS};QT_PLUGIN_PATH=set:${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
endif()
