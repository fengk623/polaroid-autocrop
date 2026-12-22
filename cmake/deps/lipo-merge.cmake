# #106, U084: install the first slice of a library built once per architecture (libwebp, libjpeg-turbo:
# headers, CMake package, libraries) into PREFIX, then replace each static library with a universal one made
# by lipo from all slices.
#   cmake -DPREFIX=... -DSLICES=... -DARCHS=arm64|x86_64 -DFIRST=arm64 -P lipo-merge.cmake
string(REPLACE "|" ";" ARCHS "${ARCHS}")
file(COPY "${SLICES}/${FIRST}/" DESTINATION "${PREFIX}")
file(GLOB _libs RELATIVE "${SLICES}/${FIRST}/lib" "${SLICES}/${FIRST}/lib/*.a")
if(NOT _libs)
  message(FATAL_ERROR "lipo-merge: no static libraries in ${SLICES}/${FIRST}/lib")
endif()
foreach(_lib IN LISTS _libs)
  set(_inputs "")
  foreach(_arch IN LISTS ARCHS)
    if(NOT EXISTS "${SLICES}/${_arch}/lib/${_lib}")
      message(FATAL_ERROR "lipo-merge: ${_lib} missing for ${_arch}")
    endif()
    list(APPEND _inputs "${SLICES}/${_arch}/lib/${_lib}")
  endforeach()
  execute_process(COMMAND lipo -create ${_inputs} -output "${PREFIX}/lib/${_lib}" RESULT_VARIABLE _rc)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "lipo-merge: lipo failed for ${_lib}")
  endif()
endforeach()
