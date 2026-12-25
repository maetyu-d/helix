set(CMAKE_AUTOMOC ON)
add_library(helix_editor_ui STATIC engine.cpp engine.hpp document.cpp document.hpp canvas.cpp canvas.hpp mainwindow.cpp mainwindow.hpp reference.cpp reference.hpp completer.cpp completer.hpp theme.cpp theme.hpp sourceedit.cpp sourceedit.hpp)
target_include_directories(helix_editor_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(helix_editor_ui PUBLIC helix_sc Qt6::Widgets PRIVATE helix_options)
target_compile_definitions(helix_editor_ui PUBLIC QT_NO_KEYWORDS PRIVATE HELIX_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples/live")
add_executable(helix_editor WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(helix_editor PRIVATE helix_editor_ui helix_options)
set_target_properties(helix_editor PROPERTIES
  MACOSX_BUNDLE_GUI_IDENTIFIER org.helix.editor
  MACOSX_BUNDLE_BUNDLE_NAME "HELIX"
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
install(TARGETS helix_editor BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(APPLE)
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/examples/live/ DESTINATION helix_editor.app/Contents/Resources/examples)
else()
  install(DIRECTORY ${PROJECT_SOURCE_DIR}/examples/live/ DESTINATION share/helix/examples)
endif()
set(deploy_options)
if(APPLE)
  set_target_properties(helix_editor PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
  if(Qt6_VERSION VERSION_GREATER_EQUAL 6.7)
    set(deploy_options DEPLOY_TOOL_OPTIONS -codesign=-)  # ad hoc, enough to run locally
  endif()
endif()
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.5)  # older Qt cannot write this script
  qt_generate_deploy_app_script(TARGET helix_editor OUTPUT_SCRIPT deploy_script NO_UNSUPPORTED_PLATFORM_ERROR ${deploy_options})
  install(SCRIPT ${deploy_script})
endif()
