cmake_minimum_required(VERSION 3.21)

project(avero VERSION 0.1.0)

set_property(GLOBAL PROPERTY OS_FOLDERS ON)

# Версия CEF (Chromium Embedded Framework). Обновление браузера = смена этой строки.
set(CEF_VERSION "158.0.3+g8c29be2+chromium-158.0.8127.18")

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(CEF_PLATFORM "windows64")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(CEF_PLATFORM "linux64")
else()
  message(FATAL_ERROR "Поддерживаются только Windows и Linux (для разработки)")
endif()

# CEF_ROOT можно передать вручную (-DCEF_ROOT=...), иначе дистрибутив скачается сам.
if(NOT CEF_ROOT)
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/DownloadCEF.cmake")
  DownloadCEF("${CEF_PLATFORM}" "${CEF_VERSION}" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cef")
endif()

list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)

add_subdirectory(${CEF_LIBCEF_DLL_WRAPPER_PATH} libcef_dll_wrapper)

add_subdirectory(src)

PRINT_CEF_CONFIG()
