# Attach the original Windows icon without changing the source work copy.
include_guard(GLOBAL)
if(NOT WIN32 OR NOT PROJECT_NAME STREQUAL "noh")
  return()
endif()

enable_language(RC)

function(noh_attach_windows_icon)
  if(NOT TARGET NoH)
    message(FATAL_ERROR "NoH target is missing; cannot attach its Windows icon")
  endif()

  set(NOH_ICON_FILE "${CMAKE_SOURCE_DIR}/src/Heroes of Newerth_shell/icon.ico")
  set(NOH_RESOURCE_HEADER "${CMAKE_SOURCE_DIR}/src/Heroes of Newerth_shell/resource.h")
  set(icon_resource "${CMAKE_BINARY_DIR}/noh-icon.rc")
  configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/noh-icon.rc.in"
    "${icon_resource}" @ONLY)
  set_source_files_properties("${icon_resource}" PROPERTIES
    OBJECT_DEPENDS "${NOH_ICON_FILE};${NOH_RESOURCE_HEADER}")
  target_sources(NoH PRIVATE "${icon_resource}")
endfunction()

# project() runs before the executable targets have been defined.
cmake_language(DEFER CALL noh_attach_windows_icon)
