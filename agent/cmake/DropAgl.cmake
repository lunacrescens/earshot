# Qt 6.8 links Apple's AGL framework, which current macOS SDKs no longer
# contain and Qt does not use. Include this after find_package(Qt6).
if(APPLE AND TARGET WrapOpenGL::WrapOpenGL)
  get_target_property(libraries WrapOpenGL::WrapOpenGL INTERFACE_LINK_LIBRARIES)
  list(FILTER libraries EXCLUDE REGEX "AGL")
  set_target_properties(WrapOpenGL::WrapOpenGL PROPERTIES INTERFACE_LINK_LIBRARIES "${libraries}")
endif()
