# #99 (backend test, 2026-12-18): the 4-print A4 fixture without a resolution tag, or tagged 72 dpi, gives the
# same 4 prints as with its true 300 dpi tag. Before the fix the guess "the whole scan is one print" won.
# #110 (Mac test, 2026-12-18): a scan made smaller in an editor that kept its 800 dpi scanner tag; with the tag
# nothing of a film type was found. Expected: the measured 300 dpi and the 4 prints.
foreach(tag 300 72 0 800)
  set(scan "${WORK}/a4-tag${tag}.tif")
  execute_process(COMMAND "${FKFIXTURE}" --out "${scan}" --dpi 300 --dpi-tag ${tag} --count 4 --bits 8 --seed 3
                  RESULT_VARIABLE rc OUTPUT_QUIET)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "fkfixture failed (${rc})")
  endif()
  execute_process(COMMAND "${FKCLI}" detect "${scan}" OUTPUT_VARIABLE out RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "fkcli detect failed (${rc})")
  endif()
  string(JSON n LENGTH "${out}" items)
  string(JSON dpi GET "${out}" dpiUsed)
  if(NOT n EQUAL 4)
    message(FATAL_ERROR "tag ${tag}: ${n} prints (expected 4), dpi used ${dpi}")
  endif()
  if(dpi LESS 294 OR dpi GREATER 306)
    message(FATAL_ERROR "tag ${tag}: dpi used ${dpi} (expected 300 ±2 %)")
  endif()
  message(STATUS "tag ${tag}: 4 prints, dpi used ${dpi}")
endforeach()

# #99 follow-up: two touching Polaroids (seed-11 corpus scan 32) without a tag gave 1 print at 619 dpi: the
# guess rested on one print without a found picture area. Expected: both prints at 300 dpi.
set(scan "${WORK}/touching-untagged.tif")
execute_process(COMMAND "${FKFIXTURE}" --out "${scan}" --seed 1733330979 --dpi 300 --dpi-tag 0 --bits 8
                        --compression packbits --layout single-strip --rows-per-strip 3 --icc none --count 2
                        --types polaroid_round,polaroid_600 --frames cream --content normal,dark,bright
                        --features handwriting,shadow --feature-prob 0.7 --dust-density 1 --background 0.08
                        --bg-gradient 0.04 --noise 0.006 --scan-mm 216x297 --tilt-max 5 --quarter-turns any
                        --touching
                RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fkfixture failed (${rc})")
endif()
execute_process(COMMAND "${FKCLI}" detect "${scan}" OUTPUT_VARIABLE out RESULT_VARIABLE rc)
string(JSON n LENGTH "${out}" items)
string(JSON dpi GET "${out}" dpiUsed)
if(NOT n EQUAL 2 OR dpi LESS 294 OR dpi GREATER 306)
  message(FATAL_ERROR "touching, untagged: ${n} prints at ${dpi} dpi (expected 2 at 300)")
endif()
message(STATUS "touching, untagged: 2 prints, dpi used ${dpi}")
