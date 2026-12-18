# #105 (backend test, 2026-12-18): scans of touching prints were split differently on Windows than on macOS and
# Linux (5 prints against 3 on the #104 scan): splitByHull ranked cuts with equal scores in the standard
# library's sort order. Three scans whose result depends on that order must come out as recorded with the
# chosen order: every print found, none bad, and the largest outer slack as measured on Linux (6.87 px, from
# scan 1007; it was 14.9 px with libstdc++'s order) within 0.5 px, on every platform.
set(dir "${WORK}/split-tie")
file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}")
foreach(spec "1007;300;5" "2015;200;5" "3004;300;2")
  list(GET spec 0 seed)
  list(GET spec 1 dpi)
  list(GET spec 2 count)
  execute_process(COMMAND "${FKFIXTURE}" --out "${dir}/s${seed}.tif" --gt "${dir}/s${seed}.json" --seed ${seed}
                          --dpi ${dpi} --bits 8 --count ${count} --types all --frames white,cream,aged,colour
                          --content all --features none --tilt-max 5 --quarter-turns any --touching
                  RESULT_VARIABLE rc OUTPUT_QUIET)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "fkfixture failed (${rc}) for seed ${seed}")
  endif()
endforeach()
set(report "${WORK}/split-tie-report.json")
execute_process(COMMAND "${FKCLI}" eval "${dir}" --json "${report}" RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fkcli eval failed (${rc})")
endif()
file(READ "${report}" out)
string(JSON scans GET "${out}" summary scans)
string(JSON countOk GET "${out}" summary count_accuracy_all)
string(JSON bad GET "${out}" summary bad_prints)
string(JSON slack GET "${out}" summary outer_slack_max_px)
set(found "scans ${scans}, count accuracy ${countOk}, bad prints ${bad}, largest outer slack ${slack} px")
if(NOT scans EQUAL 3 OR NOT countOk EQUAL 1 OR NOT bad EQUAL 0 OR slack LESS 6.37 OR slack GREATER 7.37)
  message(FATAL_ERROR "${found} (expected 3, 1, 0, 6.87 ± 0.5)")
endif()
message(STATUS "${found}")
