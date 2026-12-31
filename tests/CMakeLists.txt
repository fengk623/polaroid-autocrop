include(GoogleTest)

add_library(fk_test_support STATIC support/test_support.cpp)
target_link_libraries(fk_test_support PUBLIC fk::core TIFF::tiff GTest::gtest)
target_include_directories(fk_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
fk_set_warnings(fk_test_support)

function(fk_add_gtest name label)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE fk::core fk_test_support TIFF::tiff GTest::gtest GTest::gtest_main)
  fk_set_warnings(${name})
  gtest_discover_tests(${name}
    DISCOVERY_TIMEOUT 60
    PROPERTIES LABELS "${label}" SKIP_REGULAR_EXPRESSION "  SKIPPED ")
endfunction()

fk_add_gtest(test_version core core/test_version.cpp)
fk_add_gtest(test_geometry geometry core/test_geometry.cpp)
fk_add_gtest(test_tiff_io io core/test_tiff_io.cpp)
fk_add_gtest(test_tiff_malformed io core/test_tiff_malformed.cpp)
fk_add_gtest(test_png_jpeg io core/test_png_jpeg.cpp)
target_link_libraries(test_png_jpeg PRIVATE WebP::webp WebP::libwebpmux)
# U084: one small JPEG per chroma layout (tests/data/jpeg/README.md) and a real phone picture
target_compile_definitions(test_png_jpeg PRIVATE FK_JPEG_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/jpeg"
                                                 FK_REAL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/real")
fk_add_gtest(test_dng_scan io core/test_dng_scan.cpp)
fk_add_gtest(test_image_malformed io core/test_image_malformed.cpp)
target_link_libraries(test_image_malformed PRIVATE WebP::webp WebP::libwebpmux)
# U076: sources of one whole-file image share one decoded copy
fk_add_gtest(test_decoded_share io core/test_decoded_share.cpp)
target_include_directories(test_decoded_share PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
# #124: the same pixels from a camera raw file on one thread and on many (LibRaw's package file sets
# FK_LIBRAW_OPENMP when the dependency was built with OpenMP, FK_LIBRAW_THREADS when it runs the X-Trans
# demosaic on threads of its own instead, as on macOS)
fk_add_gtest(test_raw_threads io core/test_raw_threads.cpp)
if(FK_LIBRAW_OPENMP)
  target_link_libraries(test_raw_threads PRIVATE OpenMP::OpenMP_CXX)
elseif(FK_LIBRAW_THREADS)
  target_compile_definitions(test_raw_threads PRIVATE FK_LIBRAW_THREADS)
  target_link_libraries(test_raw_threads PRIVATE LibRaw::raw)
endif()
fk_add_gtest(test_color color core/test_color.cpp)
fk_add_gtest(test_metadata metadata core/test_metadata.cpp)
fk_add_gtest(test_memory core core/test_memory.cpp)
fk_add_gtest(test_export export core/test_export.cpp)
target_include_directories(test_export PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
fk_add_gtest(test_detection detection core/test_detection.cpp)
target_include_directories(test_detection PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
# U087: phone photos of prints (tests/data/real), detected at any angle on one and on several threads
target_compile_definitions(test_detection PRIVATE FK_REAL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/real")
# U072: the faster mask operations against the earlier code, bit for bit
fk_add_gtest(test_cv_masks detection core/test_cv_masks.cpp)
target_include_directories(test_cv_masks PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
# U074: the sweep of the split search against the earlier search, bit for bit
fk_add_gtest(test_split_search detection core/test_split_search.cpp)
target_include_directories(test_split_search PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
fk_add_gtest(test_composite composite core/test_composite.cpp)
fk_add_gtest(test_relink relink core/test_relink.cpp)
fk_add_gtest(test_project project core/test_project.cpp)
# F17 H2 (U039b): identity-preserving re-detection
fk_add_gtest(test_redetect project core/test_redetect.cpp)
target_include_directories(test_project PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
# UX-05 (U018): libraries — RFC-0018
fk_add_gtest(test_library project core/test_library.cpp)
target_link_libraries(test_library PRIVATE nlohmann_json::nlohmann_json)
# FK-014 (U028): files of earlier releases open here; what later versions add survives a save (tests/data/compat)
fk_add_gtest(test_compat project core/test_compat.cpp)
target_link_libraries(test_compat PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(test_compat PRIVATE FK_COMPAT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/compat")
# FK-013 (U027): API-SPEC-core.md and the headers agree (compile-time signatures, stable names)
fk_add_gtest(test_api_contract core core/test_api_contract.cpp)
# U039a: file-system and pixel-loop robustness (audits 2026-12-15)
fk_add_gtest(test_robustness core core/test_robustness.cpp)
target_include_directories(test_robustness PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
# Perf audit fast paths (U038a): SHA-256 back ends, parallel decoding, Lanczos-3, optimised 8-bit transforms
fk_add_gtest(test_perf_paths core core/test_perf_paths.cpp)
target_include_directories(test_perf_paths PRIVATE ${PROJECT_SOURCE_DIR}/core/src)

# Known issues (Stage A): a test that states the v1.0 behaviour and fails on the current code was registered with
# WILL_FAIL until the fixing unit moved it into the regular suite (docs/v1/TRACEABILITY.md). All three core known
# issues are fixed (FK-007 → SourceIdentity.*, FK-008 → DataProtection.*, FK-004 → Privacy.*); add
# core/test_known_issues.cpp again with `set_tests_properties(... WILL_FAIL TRUE LABELS known-issue)` for new ones.

# Detection evaluation on a generated corpus (TEST-PLAN §4, RFC-0016). Needs the tools.
if(FK_BUILD_TOOLS)
  add_test(NAME eval_corpus
    COMMAND ${CMAKE_COMMAND}
      -DFKFIXTURE=$<TARGET_FILE:fkfixture> -DFKCLI=$<TARGET_FILE:fkcli>
      -DCORPUS_DIR=${CMAKE_BINARY_DIR}/eval-corpus -DCOUNT=12 -DSEED=1
      -DREPORT=${CMAKE_BINARY_DIR}/eval-report.json
      -P ${CMAKE_CURRENT_SOURCE_DIR}/eval_corpus.cmake)
  set_tests_properties(eval_corpus PROPERTIES LABELS eval TIMEOUT 900)
  # sanitizer builds run detection about 8 times slower: the real-sample tests get a wider time limit there
  # (the ASan + UBSan job timed out at 300 s on f37302d)
  if(FK_SANITIZE OR "${CMAKE_CXX_FLAGS} ${CMAKE_C_FLAGS}" MATCHES "-fsanitize|/fsanitize")
    set(FK_REAL_TIMEOUT 1200)
  else()
    set(FK_REAL_TIMEOUT 300)
  endif()
  # #96/#99 on real samples: single prints and photos without prints, tagged 72 dpi
  add_test(NAME detect_real_samples
    COMMAND ${CMAKE_COMMAND} -DFKCLI=$<TARGET_FILE:fkcli> -DDATA=${CMAKE_CURRENT_SOURCE_DIR}/data/real
      -P ${CMAKE_CURRENT_SOURCE_DIR}/real_samples.cmake)
  set_tests_properties(detect_real_samples PROPERTIES TIMEOUT ${FK_REAL_TIMEOUT})
  # #99: multi-print scan without a trusted resolution tag (needs fkfixture --dpi-tag)
  add_test(NAME detect_untagged_a4
    COMMAND ${CMAKE_COMMAND} -DFKFIXTURE=$<TARGET_FILE:fkfixture> -DFKCLI=$<TARGET_FILE:fkcli>
      -DWORK=${CMAKE_BINARY_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/untagged_dpi.cmake)
  set_tests_properties(detect_untagged_a4 PROPERTIES TIMEOUT ${FK_REAL_TIMEOUT})
  add_test(NAME cli_allow_8bit
    COMMAND ${CMAKE_COMMAND} -DFKFIXTURE=$<TARGET_FILE:fkfixture> -DFKCLI=$<TARGET_FILE:fkcli>
      -DWORK=${CMAKE_BINARY_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cli_allow_8bit.cmake)
  set_tests_properties(cli_allow_8bit PROPERTIES TIMEOUT ${FK_REAL_TIMEOUT})
  # #104: the split search of a merged blob stays within a time budget (was 37 s; 3 s after the fix). Debug and
  # sanitizer builds run it about 8 times slower (24 s with ASan + UBSan), so they get a wider budget that the
  # old code still misses by far.
  if(FK_SANITIZE OR "${CMAKE_CXX_FLAGS} ${CMAKE_C_FLAGS}" MATCHES "-fsanitize|/fsanitize")
    set(FK_SPLIT_BLOB_BUDGET 90)
  else()
    set(FK_SPLIT_BLOB_BUDGET $<IF:$<CONFIG:Debug>,90,10>)
  endif()
  add_test(NAME detect_split_blob_time
    COMMAND ${CMAKE_COMMAND} -DFKFIXTURE=$<TARGET_FILE:fkfixture> -DFKCLI=$<TARGET_FILE:fkcli>
      -DWORK=${CMAKE_BINARY_DIR} -DMAX_SECONDS=${FK_SPLIT_BLOB_BUDGET}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/split_blob_time.cmake)
  set_tests_properties(detect_split_blob_time PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
  # #105: cuts with equal scores are ranked in a chosen order, so touching prints split the same everywhere
  add_test(NAME detect_split_tie_order
    COMMAND ${CMAKE_COMMAND} -DFKFIXTURE=$<TARGET_FILE:fkfixture> -DFKCLI=$<TARGET_FILE:fkcli>
      -DWORK=${CMAKE_BINARY_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/split_tie_order.cmake)
  set_tests_properties(detect_split_tie_order PROPERTIES TIMEOUT 300)
  # Real-scan GT evaluation tool on generated scans (UX-02, U012; docs/v1/REAL-SCAN-GT.md)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME realeval_fixture
      COMMAND ${CMAKE_COMMAND}
        -DFKFIXTURE=$<TARGET_FILE:fkfixture> -DFKCLI=$<TARGET_FILE:fkcli> -DPYTHON=${Python3_EXECUTABLE}
        -DCONVERT=${PROJECT_SOURCE_DIR}/tools/gt/fixture-to-realgt.py -DWORK=${CMAKE_BINARY_DIR}/realeval-fixture
        -P ${CMAKE_CURRENT_SOURCE_DIR}/realeval_fixture.cmake)
    set_tests_properties(realeval_fixture PROPERTIES LABELS eval TIMEOUT 600)
  endif()
endif()
