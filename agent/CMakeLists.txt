cmake_minimum_required(VERSION 3.22)
project(Earshot VERSION 0.2.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Widgets Test)
include(cmake/DropAgl.cmake)

if(MSVC)
  add_compile_options(/W4 /utf-8 /permissive-)
  add_compile_definitions(NOMINMAX)
else()
  add_compile_options(-Wall -Wextra)
endif()

# Everything except main(), so tests can use it.
add_library(earshot_core STATIC
  src/core/agent.cpp src/core/agent.h
  src/core/apps.cpp src/core/apps.h
  src/core/artwork.cpp src/core/artwork.h
  src/core/media.h
  src/core/pairing.cpp src/core/pairing.h
  src/core/reporter.cpp src/core/reporter.h
  src/core/server_creator.cpp src/core/server_creator.h
  src/core/settings.cpp src/core/settings.h
  src/core/source.h
  src/core/tracker.cpp src/core/tracker.h
  src/platform/autostart.h
  src/platform/simulated_source.cpp src/platform/simulated_source.h)
target_include_directories(earshot_core PUBLIC src)
target_link_libraries(earshot_core PUBLIC Qt6::Core Qt6::Gui Qt6::Network)
target_compile_definitions(earshot_core PUBLIC QT_NO_CAST_FROM_BYTEARRAY)

# The app carries the server, so that it can create one for its user.
set(EARSHOT_SERVER ${CMAKE_CURRENT_SOURCE_DIR}/../server/dist)
foreach(FILE index.js metadata.json widget.js)
  if(NOT EXISTS ${EARSHOT_SERVER}/${FILE})
    message(FATAL_ERROR "server/dist/${FILE} is missing. Run this first: cd server && npm ci && npm run bundle")
  endif()
  list(APPEND EARSHOT_SERVER_FILES ${EARSHOT_SERVER}/${FILE})
endforeach()
qt_add_resources(earshot_core server PREFIX /server BASE ${EARSHOT_SERVER} FILES ${EARSHOT_SERVER_FILES})

if(APPLE)
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 20)
  target_sources(earshot_core PRIVATE
    src/platform/mac/mac_source.mm src/platform/mac/mac_source.h
    src/platform/mac/autostart_mac.cpp)
  set_source_files_properties(src/platform/mac/mac_source.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(earshot_core PUBLIC "-framework AppKit" "-framework ImageIO")
elseif(WIN32)
  target_sources(earshot_core PRIVATE
    src/platform/win/win_source.cpp src/platform/win/win_source.h
    src/platform/win/autostart_win.cpp)
  target_link_libraries(earshot_core PUBLIC windowsapp)
else()
  find_package(Qt6 6.8 REQUIRED COMPONENTS DBus)
  target_sources(earshot_core PRIVATE
    src/platform/linux/mpris_source.cpp src/platform/linux/mpris_source.h
    src/platform/linux/create_source.cpp
    src/platform/linux/autostart_linux.cpp)
  target_link_libraries(earshot_core PUBLIC Qt6::DBus)
endif()

qt_add_executable(earshot
  src/main.cpp
  src/ui/icons.cpp src/ui/icons.h
  src/ui/settings_dialog.cpp src/ui/settings_dialog.h
  src/ui/setup_dialog.cpp src/ui/setup_dialog.h
  src/ui/tray.cpp src/ui/tray.h)
target_link_libraries(earshot PRIVATE earshot_core Qt6::Widgets)
target_compile_definitions(earshot PRIVATE EARSHOT_VERSION="${PROJECT_VERSION}")

if(APPLE)
  set(MRA ${CMAKE_CURRENT_SOURCE_DIR}/third_party/mediaremote-adapter)
  # Its own project, because it always builds for both architectures.
  add_subdirectory(${MRA} EXCLUDE_FROM_ALL)
  add_dependencies(earshot MediaRemoteAdapter)

  set(RESOURCES resources/Earshot.icns ${MRA}/bin/mediaremote-adapter.pl)
  target_sources(earshot PRIVATE ${RESOURCES})
  set_source_files_properties(${RESOURCES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  set_target_properties(earshot PROPERTIES
    OUTPUT_NAME Earshot
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in)
  # Bundled, but not linked: only /usr/bin/perl loads it.
  add_custom_command(TARGET earshot POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:earshot>/Frameworks
    COMMAND ditto $<TARGET_BUNDLE_DIR:MediaRemoteAdapter>
            $<TARGET_BUNDLE_CONTENT_DIR:earshot>/Frameworks/MediaRemoteAdapter.framework
    COMMAND ${CMAKE_COMMAND} -E copy ${MRA}/LICENSE
            $<TARGET_BUNDLE_CONTENT_DIR:earshot>/Resources/mediaremote-adapter-LICENSE.txt
    VERBATIM)
elseif(WIN32)
  set_target_properties(earshot PROPERTIES OUTPUT_NAME Earshot WIN32_EXECUTABLE ON)
  target_sources(earshot PRIVATE resources/earshot.rc)
else()
  include(GNUInstallDirs)
  install(TARGETS earshot RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES resources/earshot.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES resources/earshot.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
endif()

enable_testing()
add_subdirectory(tests)
