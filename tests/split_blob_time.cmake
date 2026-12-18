# #104 (backend test, 2026-12-18): four Instax Wide prints that merge into one blob (seed-11 corpus scan 20,
# 1701 x 2339 px at 200 dpi) took 37 s in stage A: the split search (splitByHull) sorted and hulled every point
# of the blob again for each candidate cut. Expected: stage A within MAX_SECONDS (about 3 s on a 4-vCPU machine
# after the fix; the budget leaves room for slow runners).
# The number of prints is 3 on Linux and macOS and 5 on Windows (truth: 4): cuts with equal scores are ranked
# in the standard library's order (#105). Until that is fixed, 3 to 5 prints pass, so the test guards the time.
set(scan "${WORK}/split-blob.tif")
execute_process(COMMAND "${FKFIXTURE}" --out "${scan}" --seed 1763135225 --dpi 200 --bits 8 --channels 3
                        --compression lzw --predictor 0 --layout single-strip --icc none --count 4
                        --types instax_wide --frames aged --content normal,dark,bright --features none
                        --background 0.08 --bg-gradient 0.04 --noise 0.006 --scan-mm 216x297 --tilt-max 5
                        --quarter-turns any
                RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fkfixture failed (${rc})")
endif()
execute_process(COMMAND "${FKCLI}" detect "${scan}" OUTPUT_VARIABLE out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fkcli detect failed (${rc})")
endif()
string(JSON n LENGTH "${out}" items)
string(JSON seconds GET "${out}" secondsDetect)
if(n LESS 3 OR n GREATER 5)
  message(FATAL_ERROR "${n} prints (the scan has 4; 3 to 5 are known results, see #105)")
endif()
if(seconds GREATER MAX_SECONDS)
  message(FATAL_ERROR "stage A took ${seconds} s (budget ${MAX_SECONDS} s)")
endif()
message(STATUS "${n} prints, stage A ${seconds} s (budget ${MAX_SECONDS} s)")
