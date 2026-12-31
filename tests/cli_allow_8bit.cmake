# Mac round on 253: a 16-bit scan exported as JPEG is refused without consent, and the message names the option
# of the command line, not the field of the core.
set(scan "${WORK}/allow8-scan.tif")
set(out "${WORK}/allow8-out")
file(REMOVE_RECURSE "${out}")
execute_process(COMMAND "${FKFIXTURE}" --out "${scan}" --dpi 150 --count 1 --bits 16 --seed 3
                RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "fkfixture failed (${rc})")
endif()
execute_process(COMMAND "${FKCLI}" export "${scan}" --out-dir "${out}" --format jpg --expected 1
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(rc EQUAL 0 OR NOT err MATCHES "--allow-8bit" OR err MATCHES "allowDepthReduction")
  message(FATAL_ERROR "without the option: exit ${rc}, '${err}'")
endif()
execute_process(COMMAND "${FKCLI}" export "${scan}" --out-dir "${out}" --format jpg --expected 1 --allow-8bit
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
file(GLOB written "${out}/*.jpg")
list(LENGTH written n)
if(NOT rc EQUAL 0 OR NOT n EQUAL 1)
  message(FATAL_ERROR "with the option: exit ${rc}, ${n} files, '${err}'")
endif()
