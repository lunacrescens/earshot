function(earshot_test name)
  qt_add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE earshot_core Qt6::Test)
  # Leave the .app format to the app itself, and do not flash up windows.
  set_target_properties(${name} PROPERTIES MACOSX_BUNDLE OFF WIN32_EXECUTABLE OFF)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

earshot_test(tracker_test)
earshot_test(core_test)
earshot_test(reporter_test)
earshot_test(setup_test)
earshot_test(setup_dialog_test)
target_sources(setup_dialog_test PRIVATE
  ../src/ui/settings_dialog.cpp ../src/ui/settings_dialog.h
  ../src/ui/setup_dialog.cpp ../src/ui/setup_dialog.h)
target_link_libraries(setup_dialog_test PRIVATE Qt6::Widgets)
# Build machines have no screen.
set_tests_properties(setup_dialog_test PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
if(APPLE)
  earshot_test(mac_test)
elseif(UNIX)
  earshot_test(mpris_test)
endif()
