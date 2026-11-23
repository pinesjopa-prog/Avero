# Скачивает и распаковывает бинарный дистрибутив CEF нужной версии.
# Использование: DownloadCEF(<platform> <version> <download_dir>)
# После вызова переменная CEF_ROOT указывает на распакованную папку.

function(DownloadCEF platform version download_dir)
  set(CEF_DISTRIBUTION "cef_binary_${version}_${platform}")
  set(CEF_DOWNLOAD_DIR "${download_dir}")
  set(CEF_ROOT "${CEF_DOWNLOAD_DIR}/${CEF_DISTRIBUTION}" CACHE INTERNAL "CEF_ROOT")

  if(NOT IS_DIRECTORY "${CEF_ROOT}")
    set(CEF_DOWNLOAD_FILENAME "${CEF_DISTRIBUTION}.tar.bz2")
    set(CEF_DOWNLOAD_PATH "${CEF_DOWNLOAD_DIR}/${CEF_DOWNLOAD_FILENAME}")
    # '+' в имени файла нужно экранировать в URL.
    string(REPLACE "+" "%2B" CEF_DOWNLOAD_FILENAME_ESCAPED "${CEF_DOWNLOAD_FILENAME}")
    set(CEF_DOWNLOAD_URL "https://cef-builds.spotifycdn.com/${CEF_DOWNLOAD_FILENAME_ESCAPED}")

    if(NOT EXISTS "${CEF_DOWNLOAD_PATH}")
      message(STATUS "Скачиваю контрольную сумму ${CEF_DOWNLOAD_URL}.sha1")
      file(DOWNLOAD "${CEF_DOWNLOAD_URL}.sha1" "${CEF_DOWNLOAD_PATH}.sha1" STATUS _st)
      list(GET _st 0 _code)
      if(NOT _code EQUAL 0)
        message(FATAL_ERROR "Не удалось скачать контрольную сумму CEF: ${_st}")
      endif()
      file(READ "${CEF_DOWNLOAD_PATH}.sha1" CEF_SHA1)
      string(STRIP "${CEF_SHA1}" CEF_SHA1)

      message(STATUS "Скачиваю ${CEF_DOWNLOAD_URL} (это несколько сотен МБ)...")
      file(DOWNLOAD "${CEF_DOWNLOAD_URL}" "${CEF_DOWNLOAD_PATH}"
           EXPECTED_HASH SHA1=${CEF_SHA1}
           SHOW_PROGRESS)
    endif()

    message(STATUS "Распаковываю ${CEF_DOWNLOAD_PATH}...")
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E tar xzf "${CEF_DOWNLOAD_PATH}"
      WORKING_DIRECTORY "${CEF_DOWNLOAD_DIR}"
      RESULT_VARIABLE _res)
    if(NOT _res EQUAL 0)
      message(FATAL_ERROR "Не удалось распаковать CEF")
    endif()
  endif()
endfunction()
