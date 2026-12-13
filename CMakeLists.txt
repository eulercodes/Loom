cmake_minimum_required(VERSION 3.21)
project(Loom VERSION 0.3.0 DESCRIPTION "Weave machine learning pipelines from any Python package" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(LOOM_BUILD_TESTS "Build unit tests" ON)
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Network)
if(LOOM_BUILD_TESTS)
  find_package(Qt6 6.2 QUIET COMPONENTS Test)
endif()

add_library(loom_core STATIC
  src/core/Resources.cpp
  src/core/History.cpp
  src/core/Brick.cpp
  src/core/Graph.cpp
  src/core/BrickLibrary.cpp
  src/core/VenvManager.cpp
  src/core/Introspector.cpp
  src/core/RunSession.cpp
  src/core/Analyzer.cpp
  src/core/LlmClient.cpp
  resources/loom.qrc
)
target_include_directories(loom_core PUBLIC src)
target_link_libraries(loom_core PUBLIC Qt6::Core Qt6::Network)
set_target_properties(loom_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(loom_ui STATIC
  src/ui/Theme.cpp
  src/ui/Canvas.cpp
  src/ui/Panels.cpp
  src/ui/DataWidgets.cpp
  src/ui/CodePanel.cpp
  src/ui/SettingsDialog.cpp
  src/ui/MainWindow.cpp
)
target_include_directories(loom_ui PUBLIC src)
target_link_libraries(loom_ui PUBLIC loom_core Qt6::Widgets)
target_compile_definitions(loom_ui PUBLIC LOOM_VERSION="${PROJECT_VERSION}")
set_target_properties(loom_ui PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
  target_compile_options(loom_ui PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(loom_ui PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

set(LOOM_SOURCES src/main.cpp)

set(LOOM_PLATFORM_FILES "")
if(WIN32)
  list(APPEND LOOM_PLATFORM_FILES packaging/windows/loom.rc)
elseif(APPLE)
  set(LOOM_ICNS ${CMAKE_SOURCE_DIR}/packaging/macos/loom.icns)
  set_source_files_properties(${LOOM_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  list(APPEND LOOM_PLATFORM_FILES ${LOOM_ICNS})
endif()

add_executable(loom WIN32 MACOSX_BUNDLE ${LOOM_SOURCES} ${LOOM_PLATFORM_FILES})
target_include_directories(loom PRIVATE src)
target_link_libraries(loom PRIVATE loom_ui Qt6::Widgets Qt6::Network)
if(MSVC)
  target_compile_options(loom PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(loom PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(APPLE)
  set_target_properties(loom PROPERTIES
    OUTPUT_NAME "Loom"
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/packaging/macos/Info.plist.in
    MACOSX_BUNDLE_BUNDLE_NAME "Loom"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.eulercodes.loom"
    MACOSX_BUNDLE_ICON_FILE "loom.icns"
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
endif()

if(LOOM_BUILD_TESTS AND Qt6Test_FOUND)
  enable_testing()
  add_executable(loom_tests tests/test_core.cpp)
  target_link_libraries(loom_tests PRIVATE loom_core Qt6::Test)
  target_compile_definitions(loom_tests PRIVATE LOOM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME core COMMAND loom_tests)

  # Integration tests: a real MainWindow, offscreen.
  add_executable(loom_gui_tests tests/test_gui.cpp)
  target_link_libraries(loom_gui_tests PRIVATE loom_ui Qt6::Test)
  target_compile_definitions(loom_gui_tests PRIVATE LOOM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME gui COMMAND loom_gui_tests)
  set_tests_properties(gui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# ── Install (Linux gets desktop integration, others get the plain binary/bundle)
include(GNUInstallDirs)
if(APPLE)
  install(TARGETS loom BUNDLE DESTINATION .)
else()
  install(TARGETS loom RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
if(UNIX AND NOT APPLE)
  install(FILES packaging/linux/loom.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES packaging/linux/io.github.eulercodes.loom.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
  install(DIRECTORY packaging/linux/icons/hicolor DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
endif()

# ── Packaging via CPack (zip/tar everywhere; installers are produced in release.yml)
set(CPACK_PACKAGE_NAME "Loom")
set(CPACK_PACKAGE_VENDOR "Ehsan Asgharzadeh")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_SOURCE_DIR}/LICENSE)
set(CPACK_GENERATOR "TGZ;ZIP")
include(CPack)
