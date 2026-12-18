# Build script for LibRaw (camera raw decoding), copied over the LibRaw source tree by the dependency
# superbuild: LibRaw ships autotools and hand-written makefiles only. Builds the static library from the same
# sources as Makefile.dist (every src/*/*.cpp but the *_ph.cpp placeholders), with zlib (deflate DNG),
# libjpeg (lossy DNG) and the X3F tools (older Sigma Foveon files), with OpenMP where the
# compiler has it (#124) and the X-Trans demosaic on threads of our own where it has not, without RawSpeed
# or the DNG SDK, and installs it as LibRaw::raw.
cmake_minimum_required(VERSION 3.21)
project(LibRaw LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(ZLIB REQUIRED)
find_package(JPEG REQUIRED)
file(GLOB _src CONFIGURE_DEPENDS src/*.cpp src/*/*.cpp)
list(FILTER _src EXCLUDE REGEX "_ph\\.cpp$")
add_library(raw STATIC ${_src})
target_include_directories(raw PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}> $<INSTALL_INTERFACE:include>)
target_compile_definitions(raw PUBLIC LIBRAW_NODLL PRIVATE USE_ZLIB USE_JPEG USE_X3FTOOLS)
if(MSVC)
  target_compile_definitions(raw PRIVATE _CRT_SECURE_NO_WARNINGS WIN32)
  target_compile_options(raw PRIVATE /w)
else()
  target_compile_options(raw PRIVATE -w)
endif()
target_link_libraries(raw PUBLIC ZLIB::ZLIB JPEG::JPEG)
# #124: with OpenMP LibRaw demosaics tile by tile on all cores (X-Trans 13.2 s -> 4.1 s on 4 threads, the same
# pixels). Used where the compiler brings an OpenMP runtime (GCC: libgomp, MSVC: vcomp140.dll, which the
# Windows package ships); Apple clang has none. Linked PRIVATE: users of the static library get the runtime,
# not the compile flag.
option(FK_LIBRAW_OPENMP "Build LibRaw with OpenMP when the compiler supports it" ON)
# Without OpenMP (macOS) the X-Trans demosaic, 93 % of the time a Fujifilm file takes, would run on one
# thread. There a copy of xtrans_demosaic.cpp is compiled in which the tile loop that OpenMP would run in
# parallel calls fk_libraw_for_tiles() (fk_tile_threads.h: std::thread, each tile taken by the next free
# thread, as OpenMP's schedule(dynamic)). Only the loop's head and its closing brace change; the body is
# LibRaw's, the one that runs under OpenMP elsewhere. Each replacement must match exactly once: a LibRaw
# update that changes these lines stops the configuration here, it never builds something half replaced.
# FK_LIBRAW_THREADS=ON takes this path and no OpenMP on any platform, to test it where OpenMP exists.
option(FK_LIBRAW_THREADS "Run the X-Trans demosaic tiles on std::thread, without OpenMP" OFF)
set(_fk_libraw_openmp OFF)
if(FK_LIBRAW_OPENMP AND NOT APPLE AND NOT FK_LIBRAW_THREADS)
  find_package(OpenMP COMPONENTS CXX)
  if(OpenMP_CXX_FOUND)
    target_link_libraries(raw PRIVATE OpenMP::OpenMP_CXX)
    set(_fk_libraw_openmp ON)
  endif()
endif()
message(STATUS "LibRaw OpenMP: ${_fk_libraw_openmp}")
set(_fk_libraw_threads OFF)
if(NOT _fk_libraw_openmp)
  set(_fk_xtrans ${CMAKE_CURRENT_SOURCE_DIR}/src/demosaic/xtrans_demosaic.cpp)
  file(READ ${_fk_xtrans} _fk_text)
  string(REPLACE "\r\n" "\n" _fk_text "${_fk_text}")
  function(_fk_replace_once old new)
    string(FIND "${_fk_text}" "${old}" _first)
    string(FIND "${_fk_text}" "${old}" _last REVERSE)
    if(_first EQUAL -1 OR NOT _first EQUAL _last)
      message(FATAL_ERROR "LibRaw's xtrans_demosaic.cpp does not have exactly one of:\n${old}\n"
                          "Adapt cmake/deps/libraw/CMakeLists.txt to the new source (#124).")
    endif()
    string(REPLACE "${old}" "${new}" _fk_text "${_fk_text}")
    set(_fk_text "${_fk_text}" PARENT_SCOPE)
  endfunction()
  _fk_replace_once("#else\n  int buffer_count = 1;\n#endif"
                   "#else\n  int buffer_count = fk_libraw_threads();\n#endif")
  _fk_replace_once(
    "    for (int top = 3; top < height - 19; top += LIBRAW_AHD_TILE - 16)\n    {\n"
    "    fk_libraw_for_tiles(3, height - 19, LIBRAW_AHD_TILE - 16, buffer_count, [&](int top, int fk_thread)\n    {\n")
  _fk_replace_once("#else\n        char* buffer = buffers[0];\n#endif"
                   "#else\n        char* buffer = buffers[fk_thread];\n#endif")
  _fk_replace_once("        }\n    }\n  \n#ifdef LIBRAW_USE_OPENMP\n#pragma omp barrier\n#endif"
                   "        }\n    });\n  \n#ifdef LIBRAW_USE_OPENMP\n#pragma omp barrier\n#endif")
  # LGPL-2.1 §2a: the changed file says that it was changed, and how
  set(_fk_text "/* Changed by FrameKeeper's dependency build (cmake/deps/libraw/CMakeLists.txt): a copy of LibRaw's\n * src/demosaic/xtrans_demosaic.cpp in which the tile loop of xtrans_interpolate() calls\n * fk_libraw_for_tiles() (std::thread) in place of OpenMP. Nothing else differs. */\n#include \"fk_tile_threads.h\"\n${_fk_text}")
  set(_fk_copy ${CMAKE_CURRENT_BINARY_DIR}/fk_xtrans_demosaic.cpp)
  set(_fk_have "")
  if(EXISTS ${_fk_copy})
    file(READ ${_fk_copy} _fk_have)
  endif()
  if(NOT _fk_have STREQUAL _fk_text)
    file(WRITE ${_fk_copy} "${_fk_text}")
  endif()
  set_source_files_properties(${_fk_xtrans} PROPERTIES HEADER_FILE_ONLY ON)
  target_sources(raw PRIVATE ${_fk_copy} fk_tile_threads.cpp)
  target_include_directories(raw PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/demosaic)
  find_package(Threads REQUIRED)
  target_link_libraries(raw PUBLIC Threads::Threads)
  install(FILES fk_tile_threads.h DESTINATION include)
  set(_fk_libraw_threads ON)
endif()
message(STATUS "LibRaw X-Trans tiles on std::thread: ${_fk_libraw_threads}")
if(WIN32)
  target_link_libraries(raw PUBLIC ws2_32)
endif()
install(TARGETS raw EXPORT LibRawTargets ARCHIVE DESTINATION lib)
install(DIRECTORY libraw/ DESTINATION include/libraw FILES_MATCHING PATTERN "*.h")
install(EXPORT LibRawTargets NAMESPACE LibRaw:: DESTINATION lib/cmake/LibRaw)
set(_fk_omp_dep "")
if(_fk_libraw_openmp)
  set(_fk_omp_dep "find_dependency(OpenMP COMPONENTS CXX)\nset(FK_LIBRAW_OPENMP ON)\n")
elseif(_fk_libraw_threads)
  set(_fk_omp_dep "find_dependency(Threads)\nset(FK_LIBRAW_THREADS ON)\n")
endif()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/LibRawConfig.cmake
     "include(CMakeFindDependencyMacro)\nfind_dependency(ZLIB)\nfind_dependency(JPEG)\n${_fk_omp_dep}include(\${CMAKE_CURRENT_LIST_DIR}/LibRawTargets.cmake)\n")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/LibRawConfig.cmake DESTINATION lib/cmake/LibRaw)
