# The desktop editor as a package takes it: cmake --install puts it in desktop/ of the folder, with the Qt it was built
# with as separate files that can be replaced (LGPL 3), its licence texts and a notice. packaging/desktop/build.py makes
# the packages from there. Linux: the program alone, for the distribution's Qt (or the qt/ folder a portable archive has).
set(KERFKITE_PACKAGE ${CMAKE_CURRENT_SOURCE_DIR}/desktop/package)
if(WIN32)
  string(REPLACE "." "," KERFKITE_VERSION_COMMAS "${KERFKITE_VERSION},0")
  configure_file(${KERFKITE_PACKAGE}/kerfkite.rc.in ${CMAKE_CURRENT_BINARY_DIR}/generated/kerfkite.rc @ONLY)
  enable_language(RC)
  foreach(program kerfkite-desktop kerfkite_window_selftest)
    target_sources(${program} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated/kerfkite.rc)
    if(MSVC)
      target_sources(${program} PRIVATE ${KERFKITE_PACKAGE}/kerfkite.manifest)
      target_link_options(${program} PRIVATE /MANIFESTUAC:NO)  # that one says it
    else()
      target_compile_definitions(${program} PRIVATE $<$<COMPILE_LANGUAGE:RC>:KERFKITE_MANIFEST>)
    endif()
  endforeach()
  install(TARGETS kerfkite-desktop RUNTIME DESTINATION desktop)
  # Exactly these files of Qt: the four libraries the program uses, how it draws, and the pictures it reads.
  install(IMPORTED_RUNTIME_ARTIFACTS Qt6::Core Qt6::Gui Qt6::Widgets Qt6::PrintSupport RUNTIME DESTINATION desktop)
  foreach(plugin platforms/QWindowsIntegrationPlugin platforms/QOffscreenIntegrationPlugin styles/QWindowsVistaStylePlugin
      styles/QModernWindowsStylePlugin imageformats/QJpegPlugin imageformats/QGifPlugin imageformats/QICOPlugin)
    get_filename_component(kind ${plugin} DIRECTORY)
    get_filename_component(name ${plugin} NAME)
    if(TARGET Qt6::${name})
      install(FILES $<TARGET_FILE:Qt6::${name}> DESTINATION desktop/plugins/${kind})
    elseif(NOT kind STREQUAL "styles")  # one of the two: Qt 6.7 has the later one
      message(FATAL_ERROR "This Qt has no ${name}")
    endif()
  endforeach()
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/generated/qt.conf "[Paths]\nPlugins = plugins\n")
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/generated/qt.conf DESTINATION desktop)
elseif(APPLE)
  set_target_properties(kerfkite-desktop PROPERTIES MACOSX_BUNDLE ON MACOSX_BUNDLE_INFO_PLIST ${KERFKITE_PACKAGE}/Info.plist.in)
  find_program(KERFKITE_MACDEPLOYQT macdeployqt HINTS ${Qt6_DIR}/../../../bin)
  if(KERFKITE_MACDEPLOYQT)
    install(TARGETS kerfkite-desktop BUNDLE DESTINATION desktop)
    # Qt's frameworks and plugins into the bundle, found from there and no longer from where Qt was installed.
    install(CODE "execute_process(COMMAND \"${KERFKITE_MACDEPLOYQT}\" \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/desktop/kerfkite-desktop.app\" -verbose=1
      RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR \"macdeployqt failed (\${result})\")
    endif()")
  else()
    message(WARNING "macdeployqt was not found: cmake --install leaves the desktop editor out")
  endif()
else()
  set_target_properties(kerfkite-desktop PROPERTIES INSTALL_RPATH "$ORIGIN/qt/lib")
  install(TARGETS kerfkite-desktop RUNTIME DESTINATION desktop)
endif()
configure_file(${KERFKITE_PACKAGE}/notices/NOTICE.txt.in ${CMAKE_CURRENT_BINARY_DIR}/generated/NOTICE.txt @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/generated/NOTICE.txt ${KERFKITE_PACKAGE}/notices/LGPL-3.0.txt ${KERFKITE_PACKAGE}/notices/GPL-3.0.txt
  ${KERFKITE_PACKAGE}/notices/QT-THIRD-PARTY.txt desktop/artwork/fonts/CormorantGaramond-OFL.txt desktop/artwork/fonts/Lora-OFL.txt
  desktop/artwork/fonts/Montserrat-OFL.txt DESTINATION desktop/desktop-notices)
