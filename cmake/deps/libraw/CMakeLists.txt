# Build script for LibRaw (camera raw decoding), copied over the LibRaw source tree by the dependency
# superbuild: LibRaw ships autotools and hand-written makefiles only. Builds the static library from the same
# sources as Makefile.dist (every src/*/*.cpp but the *_ph.cpp placeholders), with zlib (deflate DNG),
# libjpeg (lossy DNG) and the X3F tools (older Sigma Foveon files), with OpenMP where the
# compiler has it (#124), without RawSpeed or the DNG SDK, and installs it as LibRaw::raw.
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
# Windows package ships); Apple clang has none, so macOS stays on one thread. Linked PRIVATE: users of the
# static library get the runtime, not the compile flag.
option(FK_LIBRAW_OPENMP "Build LibRaw with OpenMP when the compiler supports it" ON)
set(_fk_libraw_openmp OFF)
if(FK_LIBRAW_OPENMP AND NOT APPLE)
  find_package(OpenMP COMPONENTS CXX)
  if(OpenMP_CXX_FOUND)
    target_link_libraries(raw PRIVATE OpenMP::OpenMP_CXX)
    set(_fk_libraw_openmp ON)
  endif()
endif()
message(STATUS "LibRaw OpenMP: ${_fk_libraw_openmp}")
if(WIN32)
  target_link_libraries(raw PUBLIC ws2_32)
endif()
install(TARGETS raw EXPORT LibRawTargets ARCHIVE DESTINATION lib)
install(DIRECTORY libraw/ DESTINATION include/libraw FILES_MATCHING PATTERN "*.h")
install(EXPORT LibRawTargets NAMESPACE LibRaw:: DESTINATION lib/cmake/LibRaw)
set(_fk_omp_dep "")
if(_fk_libraw_openmp)
  set(_fk_omp_dep "find_dependency(OpenMP COMPONENTS CXX)\nset(FK_LIBRAW_OPENMP ON)\n")
endif()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/LibRawConfig.cmake
     "include(CMakeFindDependencyMacro)\nfind_dependency(ZLIB)\nfind_dependency(JPEG)\n${_fk_omp_dep}include(\${CMAKE_CURRENT_LIST_DIR}/LibRawTargets.cmake)\n")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/LibRawConfig.cmake DESTINATION lib/cmake/LibRaw)
