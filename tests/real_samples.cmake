# Scott's own scans and photos (public with his consent, 2026-12-18; originals on branch testdata/real-2026-12).
# All are tagged 72 dpi, as WeChat and many exports write. Single prints cropped to the card must give one print
# of a film type (#99 had left them no score: they fell back to the 72 dpi tag), and photos with no print must give
# none, so the scan shows the "No prints found" triangle (#96).
set(cases
  "polaroid_21.jpg|1"
  "polaroid_13-2k.jpg|1"
  "decoy-32810014-2k.jpg|0"
  "decoy-32820016-2k.jpg|0"
  "decoy-32840024-2k.jpg|0")
foreach(c IN LISTS cases)
  string(REPLACE "|" ";" parts "${c}")
  list(GET parts 0 file)
  list(GET parts 1 want)
  execute_process(COMMAND "${FKCLI}" detect "${DATA}/${file}" --expected 0 OUTPUT_VARIABLE out RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${file}: fkcli detect failed (${rc})")
  endif()
  string(JSON n LENGTH "${out}" items)
  if(NOT n EQUAL want)
    message(FATAL_ERROR "${file}: ${n} prints (expected ${want})")
  endif()
  if(want GREATER 0)
    string(JSON type GET "${out}" items 0 filmType)
    if(type STREQUAL "")
      message(FATAL_ERROR "${file}: the print has no film type")
    endif()
  endif()
  message(STATUS "${file}: ${n} prints")
endforeach()
