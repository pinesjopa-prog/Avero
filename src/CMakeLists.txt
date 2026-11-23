# Исходники Avero.
set(AVERO_SRCS
  app.cc
  app.h
  browser_window.cc
  browser_window.h
  tab_client.cc
  tab_client.h
  ui_scheme.cc
  ui_scheme.h
  privacy.cc
  privacy.h
  )
set(AVERO_SRCS_LINUX
  main_linux.cc
  )
set(AVERO_SRCS_WINDOWS
  main_win.cc
  )
APPEND_PLATFORM_SOURCES(AVERO_SRCS)
source_group(avero FILES ${AVERO_SRCS})

set(CEF_TARGET "Avero")

ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")

SET_CEF_TARGET_OUT_DIR()

# Папка с интерфейсом (полоса вкладок, новая вкладка, настройки) рядом с программой.
set(AVERO_UI_SRC "${CMAKE_SOURCE_DIR}/ui")
set(AVERO_UI_OUT "${CEF_TARGET_OUT_DIR}/avero_ui")

function(AVERO_COPY_UI target)
  add_custom_command(
    TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${AVERO_UI_SRC}" "${AVERO_UI_OUT}"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/resources/icon.png" "${AVERO_UI_OUT}/icon.png"
    VERBATIM)
endfunction()

if(OS_LINUX)
  add_executable(${CEF_TARGET} ${AVERO_SRCS})
  SET_EXECUTABLE_TARGET_PROPERTIES(${CEF_TARGET})
  target_include_directories(${CEF_TARGET} PRIVATE "${CMAKE_SOURCE_DIR}")
  add_dependencies(${CEF_TARGET} libcef_dll_wrapper)
  target_link_libraries(${CEF_TARGET} libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS})
  set_target_properties(${CEF_TARGET} PROPERTIES
    INSTALL_RPATH "$ORIGIN"
    BUILD_WITH_INSTALL_RPATH TRUE
    RUNTIME_OUTPUT_DIRECTORY ${CEF_TARGET_OUT_DIR})
  COPY_FILES("${CEF_TARGET}" "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
  COPY_FILES("${CEF_TARGET}" "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")
  if(EXISTS "${CEF_BINARY_DIR}/libminigbm.so")
    COPY_FILES("${CEF_TARGET}" "libminigbm.so" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
  endif()
  AVERO_COPY_UI(${CEF_TARGET})
endif()

if(OS_WINDOWS)
  if(USE_SANDBOX)
    # С песочницей: код браузера в Avero.dll, запускается через Avero.exe (копия bootstrap.exe из CEF).
    add_library(${CEF_TARGET} SHARED ${AVERO_SRCS})
    SET_LIBRARY_TARGET_PROPERTIES(${CEF_TARGET})
    COPY_SINGLE_FILE(${CEF_TARGET} ${CEF_BINARY_DIR}/bootstrap.exe ${CEF_TARGET_OUT_DIR}/${CEF_TARGET}.exe)
  else()
    add_executable(${CEF_TARGET} WIN32 ${AVERO_SRCS} "${CMAKE_SOURCE_DIR}/resources/win/avero.rc")
    SET_EXECUTABLE_TARGET_PROPERTIES(${CEF_TARGET})
    ADD_WINDOWS_MANIFEST("${CMAKE_SOURCE_DIR}/resources/win" "${CEF_TARGET}" "exe")
  endif()
  target_include_directories(${CEF_TARGET} PRIVATE "${CMAKE_SOURCE_DIR}")
  add_dependencies(${CEF_TARGET} libcef_dll_wrapper)
  target_link_libraries(${CEF_TARGET} libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS} shell32 ole32)
  COPY_FILES("${CEF_TARGET}" "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
  COPY_FILES("${CEF_TARGET}" "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")
  if(USE_SANDBOX)
    SET_LPAC_ACLS("${CEF_TARGET}")
  endif()
  AVERO_COPY_UI(${CEF_TARGET})
endif()
