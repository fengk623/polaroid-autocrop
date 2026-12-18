# Scott's own scans and photos (public with his consent, 2026-12-18; originals on branch testdata/real-2026-12).
# All are tagged 72 dpi, as WeChat and many exports write. Single prints cropped to the card must give one print
# of a film type (#99 had left them no score: they fell back to the 72 dpi tag), and photos with no print must give
# none, so the scan shows the "No prints found" triangle (#96).
# polaroid_22 (as received) and polaroid_93-1k (scaled copy) are Polaroid crops that were taken for an Instax
# Square or for part of the picture (#107).
# synthetic-instax-wide-margin-1k: an fkfixture print (seed 4025) with 5 % background around it, 72 dpi; the
# card itself, not the whole picture (#108).
# patterned-*: a friend's product shots of patterned and round-frame prints on a blurred copy of themselves
# (no people; public with the friend's consent, 2026-12-18), tagged 132 or 72 dpi as received (#97).
# raf-*: Scott's Fujifilm X-T4 re-photographs of Instax Square prints (on a laptop, keyboard in view),
# developed by LibRaw and scaled to 2k, no DPI tag (#115; originals on branch testdata/raw-2026-12).
set(cases
  "polaroid_21.jpg|1"
  "polaroid_13-2k.jpg|1"
  "polaroid_22.jpg|1|polaroid_600"
  "polaroid_93-1k.jpg|1|polaroid_600"
  "synthetic-instax-wide-margin-1k.jpg|1|instax_wide"
  "decoy-32810014-2k.jpg|0"
  "decoy-32820016-2k.jpg|0"
  "decoy-32840024-2k.jpg|0"
  "patterned-491-2k.jpg|1|polaroid_round"
  "patterned-492-2k.jpg|1|polaroid_600"
  "patterned-494-2k.jpg|1|polaroid_round"
  "patterned-496-2k.jpg|1|polaroid_600"
  "raf-7431-2k.jpg|1|instax_square"
  "raf-7435-2k.jpg|1|instax_square")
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
    list(LENGTH parts nparts)
    if(nparts GREATER 2)
      list(GET parts 2 wantType)
      if(NOT type STREQUAL wantType)
        message(FATAL_ERROR "${file}: film type ${type} (expected ${wantType})")
      endif()
    endif()
  endif()
  message(STATUS "${file}: ${n} prints")
endforeach()
