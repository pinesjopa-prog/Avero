# Исходники Avero.
set(AVERO_SRCS
  app.cc
  app.h
  client.cc
  client.h
  economy.cc
  economy.h
  privacy.cc
  privacy.h
  settings.cc
  settings.h
  util.cc
  util.h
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

# Встроенные расширения рядом с программой:
#   avero_ext  — расширение Avero (новая вкладка, очистка ссылок от трекинговых меток);
#   avero_ubol — блокировщик uBlock Origin Lite (скачивается tools/fetch_ubol.py
#                в third_party/ubol; если его нет, Avero собирается без блокировщика).
set(AVERO_UI_SRC "${CMAKE_SOURCE_DIR}/resources/extension")
set(AVERO_UI_OUT "${CEF_TARGET_OUT_DIR}/avero_ext")
set(AVERO_UBOL_SRC "${CMAKE_SOURCE_DIR}/third_party/ubol")
set(AVERO_UBOL_OUT "${CEF_TARGET_OUT_DIR}/avero_ubol")

# Копирование выполняется при КАЖДОЙ сборке (отдельная цель), а не только при
# пересборке программы: иначе правки в расширениях не попадали бы в сборку.
set(AVERO_RES_COMMANDS
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${AVERO_UI_SRC}" "${AVERO_UI_OUT}"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/resources/icon.png" "${AVERO_UI_OUT}/icon.png"
  # Лицензии сторонних компонентов: их тексты обязательно прикладываются
  # к программе (CEF — BSD, Chromium — список лицензий всех его частей).
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CEF_TARGET_OUT_DIR}/licenses"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/resources/THIRD_PARTY_NOTICES.txt" "${CEF_TARGET_OUT_DIR}/THIRD_PARTY_NOTICES.txt"
  COMMAND ${CMAKE_COMMAND} -E copy "${CEF_ROOT}/LICENSE.txt" "${CEF_TARGET_OUT_DIR}/licenses/CEF-LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E copy "${CEF_ROOT}/CREDITS.html" "${CEF_TARGET_OUT_DIR}/licenses/Chromium-CREDITS.html")
if(EXISTS "${AVERO_UBOL_SRC}/manifest.json")
  list(APPEND AVERO_RES_COMMANDS
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${AVERO_UBOL_SRC}" "${AVERO_UBOL_OUT}")
else()
  message(WARNING "uBlock Origin Lite не найден (third_party/ubol). "
                  "Запустите: python3 tools/fetch_ubol.py third_party/ubol")
endif()
add_custom_target(AveroResources ALL ${AVERO_RES_COMMANDS} VERBATIM)

function(AVERO_COPY_UI target)
  add_dependencies(${target} AveroResources)
endfunction()

# Название «Avero» вместо «Chromium» в меню, заголовках окон и настройках
# (языковые файлы locales/*.pak копируются из CEF при сборке — правим копии).
find_package(Python3 COMPONENTS Interpreter)
function(AVERO_BRAND target)
  if(Python3_Interpreter_FOUND)
    add_custom_command(
      TARGET ${target} POST_BUILD
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/brand_paks.py"
              "${CEF_TARGET_OUT_DIR}/locales"
      VERBATIM)
  else()
    message(WARNING "Python 3 не найден: в интерфейсе останется название Chromium")
  endif()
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
  AVERO_BRAND(${CEF_TARGET})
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
  target_link_libraries(${CEF_TARGET} libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS} shell32 ole32 advapi32)
  COPY_FILES("${CEF_TARGET}" "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
  COPY_FILES("${CEF_TARGET}" "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")
  if(USE_SANDBOX)
    SET_LPAC_ACLS("${CEF_TARGET}")
  endif()
  AVERO_COPY_UI(${CEF_TARGET})
  AVERO_BRAND(${CEF_TARGET})
endif()
