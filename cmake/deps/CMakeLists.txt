# Dependency superbuild.
#
# Builds every third-party C/C++ library the core needs from pinned git tags into a
# private prefix, as static libraries, so local builds, CI and release builds use the
# same versions on Linux, macOS and Windows (ADR-0001, ADR-0013).
#
# Qt is NOT built here; it is provided by the platform (install-qt-action in CI).
#
#   cmake -S cmake/deps -B build/deps -DFK_DEPS_PREFIX=$PWD/build/deps-install
#   cmake --build build/deps
cmake_minimum_required(VERSION 3.21)
project(fk_deps NONE)
enable_language(C CXX)
include(ExternalProject)

set(FK_DEPS_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Install prefix for dependencies")
set(FK_DEPS_BUILD_TYPE "Release" CACHE STRING "Build type for dependencies")
option(FK_DEPS_WITH_TESTS "Also build GoogleTest" ON)

# Single source of truth for dependency versions. Changing a version here is an
# ADR-0013 change: update THIRD-PARTY-LICENSES.md in the same commit.
set(FK_ZLIB_TAG        "v1.3.1")
set(FK_LIBPNG_TAG      "v1.6.59")
set(FK_LIBJPEG_TAG     "3.2.1")
set(FK_LIBTIFF_TAG     "v4.7.2")
set(FK_LCMS2_TAG       "lcms2.19.1")
set(FK_JSON_TAG        "v3.12.0")
set(FK_LIBWEBP_TAG     "v1.6.0")
set(FK_LIBRAW_TAG      "0.22.3")
set(FK_GTEST_TAG       "v1.17.0")

set(FK_LIBTIFF_REPO "https://github.com/libsdl-org/libtiff.git" CACHE STRING
    "libtiff git repository (GitHub mirror of gitlab.com/libtiff/libtiff)")

set(_common_args
  -DCMAKE_INSTALL_PREFIX=${FK_DEPS_PREFIX}
  -DCMAKE_PREFIX_PATH=${FK_DEPS_PREFIX}
  -DCMAKE_BUILD_TYPE=${FK_DEPS_BUILD_TYPE}
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DCMAKE_POLICY_DEFAULT_CMP0091=NEW
  -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL
  -DCMAKE_INSTALL_LIBDIR=lib
  -DBUILD_SHARED_LIBS=OFF
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
)
# Universal macOS builds pass "arm64;x86_64": ExternalProject needs a different list separator.
set(_png_hw ON)
if(CMAKE_OSX_ARCHITECTURES)
  string(REPLACE ";" "|" _archs "${CMAKE_OSX_ARCHITECTURES}")
  list(APPEND _common_args "-DCMAKE_OSX_ARCHITECTURES=${_archs}")
  list(LENGTH CMAKE_OSX_ARCHITECTURES _narch)
  if(_narch GREATER 1)
    set(_png_hw OFF) # NEON and SSE sources cannot be selected per slice
  endif()
endif()
if(CMAKE_OSX_DEPLOYMENT_TARGET)
  list(APPEND _common_args -DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()
if(CMAKE_TOOLCHAIN_FILE)
  list(APPEND _common_args -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE})
endif()
if(CMAKE_C_COMPILER)
  list(APPEND _common_args -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER})
endif()
if(CMAKE_CXX_COMPILER)
  list(APPEND _common_args -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER})
endif()

ExternalProject_Add(zlib
  LIST_SEPARATOR |
  GIT_REPOSITORY https://github.com/madler/zlib.git
  GIT_TAG ${FK_ZLIB_TAG}
  GIT_SHALLOW ON
  UPDATE_DISCONNECTED ON
  CMAKE_ARGS ${_common_args} -DZLIB_BUILD_EXAMPLES=OFF
)

ExternalProject_Add(libpng
  LIST_SEPARATOR |
  DEPENDS zlib
  GIT_REPOSITORY https://github.com/pnggroup/libpng.git
  GIT_TAG ${FK_LIBPNG_TAG}
  GIT_SHALLOW ON
  UPDATE_DISCONNECTED ON
  CMAKE_ARGS ${_common_args} -DPNG_SHARED=OFF -DPNG_STATIC=ON -DPNG_TESTS=OFF
             -DPNG_TOOLS=OFF -DPNG_FRAMEWORK=OFF -DPNG_HARDWARE_OPTIMIZATIONS=${_png_hw}
)

# U084: libjpeg-turbo with its SIMD code (SSE2 / AVX2 on x86-64, NEON on arm64), which gives the same pixels
# and the same file bytes as its C code (tests/core/test_png_jpeg.cpp, Jpeg.PixelsAndBytesAreTheSameOnEveryBuild);
# a 20 MP JPEG opens in 0.15 s instead of 0.24 s (PERFORMANCE-BUDGET.md §3.19). NEON needs nothing more; the
# x86-64 code is assembly and needs NASM (2.13 or later) or Yasm on the PATH. Without one libjpeg-turbo warns
# and builds in C: slower, same results, never a failed build.
option(FK_JPEG_SIMD "libjpeg-turbo: build its SIMD code (x86-64 needs NASM or Yasm; without one it builds in C)" ON)
set(_jpeg_args -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_SIMD=${FK_JPEG_SIMD} -DREQUIRE_SIMD=OFF
               -DWITH_TURBOJPEG=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF)
if(FK_JPEG_SIMD)
  set(_jpeg_x86 OFF)
  if(CMAKE_OSX_ARCHITECTURES)
    if("x86_64" IN_LIST CMAKE_OSX_ARCHITECTURES)
      set(_jpeg_x86 ON)
    endif()
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i[3-6]86|x86)$")
    set(_jpeg_x86 ON)
  endif()
  if(_jpeg_x86)
    find_program(FK_JPEG_ASSEMBLER NAMES nasm yasm)
    if(FK_JPEG_ASSEMBLER)
      message(STATUS "libjpeg-turbo: SIMD code for x86-64 with ${FK_JPEG_ASSEMBLER}")
    else()
      message(STATUS "libjpeg-turbo: no NASM or Yasm on the PATH, so its x86-64 code builds in C "
                     "(JPEG files open and save more slowly, with the same results)")
    endif()
  endif()
endif()
if(FK_JPEG_SIMD AND CMAKE_OSX_ARCHITECTURES AND _narch GREATER 1)
  # libjpeg-turbo refuses several architectures at once when its SIMD code is on. As for libwebp (#106):
  # build each slice on its own and join the static libraries with lipo.
  set(_jpeg_common ${_common_args})
  list(FILTER _jpeg_common EXCLUDE REGEX "^-DCMAKE_(OSX_ARCHITECTURES|INSTALL_PREFIX)=")
  set(_jpeg_slices "")
  foreach(_arch IN LISTS CMAKE_OSX_ARCHITECTURES)
    ExternalProject_Add(libjpeg_${_arch}
      GIT_REPOSITORY https://github.com/libjpeg-turbo/libjpeg-turbo.git
      GIT_TAG ${FK_LIBJPEG_TAG}
      GIT_SHALLOW ON
      UPDATE_DISCONNECTED ON
      CMAKE_ARGS ${_jpeg_common} -DCMAKE_INSTALL_PREFIX=${CMAKE_BINARY_DIR}/jpeg-slices/${_arch}
                 -DCMAKE_OSX_ARCHITECTURES=${_arch} ${_jpeg_args}
    )
    list(APPEND _jpeg_slices libjpeg_${_arch})
  endforeach()
  list(GET CMAKE_OSX_ARCHITECTURES 0 _jpeg_arch0)
  add_custom_target(libjpeg ALL
    COMMAND ${CMAKE_COMMAND} -DPREFIX=${FK_DEPS_PREFIX} -DSLICES=${CMAKE_BINARY_DIR}/jpeg-slices
            "-DARCHS=${_archs}" -DFIRST=${_jpeg_arch0} -P ${CMAKE_CURRENT_SOURCE_DIR}/lipo-merge.cmake
    DEPENDS ${_jpeg_slices}
    VERBATIM)
else()
  ExternalProject_Add(libjpeg
    LIST_SEPARATOR |
    GIT_REPOSITORY https://github.com/libjpeg-turbo/libjpeg-turbo.git
    GIT_TAG ${FK_LIBJPEG_TAG}
    GIT_SHALLOW ON
    UPDATE_DISCONNECTED ON
    CMAKE_ARGS ${_common_args} ${_jpeg_args}
  )
endif()

ExternalProject_Add(libtiff
  LIST_SEPARATOR |
  DEPENDS zlib libjpeg
  GIT_REPOSITORY ${FK_LIBTIFF_REPO}
  GIT_TAG ${FK_LIBTIFF_TAG}
  GIT_SHALLOW ON
  UPDATE_DISCONNECTED ON
  CMAKE_ARGS ${_common_args} -Dtiff-tools=OFF -Dtiff-tests=OFF -Dtiff-contrib=OFF
             -Dtiff-docs=OFF -Dtiff-deprecated=OFF -Dcxx=OFF -Dzlib=ON -Djpeg=ON
             -Dold-jpeg=OFF -Djbig=OFF -Dlerc=OFF -Dlzma=OFF -Dzstd=OFF -Dwebp=OFF
             -Dlibdeflate=OFF -Dpixarlog=OFF
             -Dchunky-strip-read=ON -Dstrip-chopping=ON
)

ExternalProject_Add(lcms2
  LIST_SEPARATOR |
  GIT_REPOSITORY https://github.com/mm2/Little-CMS.git
  GIT_TAG ${FK_LCMS2_TAG}
  GIT_SHALLOW ON
  UPDATE_DISCONNECTED ON
  # Little-CMS ships autotools/meson/VS projects, not CMake; we provide a minimal
  # CMake build that compiles exactly the library sources.
  PATCH_COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/lcms2/CMakeLists.txt <SOURCE_DIR>/CMakeLists.txt
  CMAKE_ARGS ${_common_args}
)

# U067: WebP scans (decode, with the ICC and XMP chunks through the demuxer). BSD-3-Clause.
set(_webp_args -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF
               -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF
               -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF
               -DWEBP_BUILD_LIBWEBPMUX=ON -DWEBP_USE_THREAD=ON)
if(CMAKE_OSX_ARCHITECTURES AND _narch GREATER 1)
  # #106: in a universal build every libwebp SIMD check fails (no SIMD set exists on both slices), and its
  # cpu.cmake then adds -mno-sse2, with which the SDK's math.h does not compile for x86_64. Build each slice
  # on its own (keeping SSE2 / NEON) and join the static libraries with lipo.
  set(_webp_common ${_common_args})
  list(FILTER _webp_common EXCLUDE REGEX "^-DCMAKE_(OSX_ARCHITECTURES|INSTALL_PREFIX)=")
  set(_webp_slices "")
  foreach(_arch IN LISTS CMAKE_OSX_ARCHITECTURES)
    set(_slice_prefix ${CMAKE_BINARY_DIR}/webp-slices/${_arch})
    ExternalProject_Add(libwebp_${_arch}
      GIT_REPOSITORY https://github.com/webmproject/libwebp.git
      GIT_TAG ${FK_LIBWEBP_TAG}
      GIT_SHALLOW ON
      UPDATE_DISCONNECTED ON
      CMAKE_ARGS ${_webp_common} -DCMAKE_INSTALL_PREFIX=${_slice_prefix} -DCMAKE_OSX_ARCHITECTURES=${_arch}
                 ${_webp_args}
    )
    list(APPEND _webp_slices libwebp_${_arch})
  endforeach()
  list(GET CMAKE_OSX_ARCHITECTURES 0 _arch0)
  add_custom_target(libwebp ALL
    COMMAND ${CMAKE_COMMAND} -DPREFIX=${FK_DEPS_PREFIX} -DSLICES=${CMAKE_BINARY_DIR}/webp-slices
            "-DARCHS=${_archs}" -DFIRST=${_arch0} -P ${CMAKE_CURRENT_SOURCE_DIR}/lipo-merge.cmake
    DEPENDS ${_webp_slices}
    VERBATIM)
else()
  ExternalProject_Add(libwebp
    LIST_SEPARATOR |
    GIT_REPOSITORY https://github.com/webmproject/libwebp.git
    GIT_TAG ${FK_LIBWEBP_TAG}
    GIT_SHALLOW ON
    UPDATE_DISCONNECTED ON
    CMAKE_ARGS ${_common_args} ${_webp_args}
  )
endif()

# Camera raw scans (Sony, Panasonic, Canon, Nikon, Fujifilm, Sigma, Leica, Olympus, Phase One IIQ, mosaic
# DNG). LGPL-2.1 (chosen of LGPL-2.1 / CDDL-1.0: CDDL is not GPL-compatible). LibRaw has no CMake build; we
# provide a minimal one. Where the compiler has no OpenMP (macOS) it runs the tiles of the X-Trans demosaic on
# std::thread (fk_tile_threads.*, see libraw/CMakeLists.txt, #124); FK_LIBRAW_THREADS=ON takes that path on
# the other platforms too, to test it there.
option(FK_LIBRAW_THREADS "LibRaw: X-Trans demosaic tiles on std::thread, without OpenMP, on every platform" OFF)
ExternalProject_Add(libraw
  LIST_SEPARATOR |
  GIT_REPOSITORY https://github.com/LibRaw/LibRaw.git
  GIT_TAG ${FK_LIBRAW_TAG}
  GIT_SHALLOW ON
  UPDATE_DISCONNECTED ON
  PATCH_COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/libraw/CMakeLists.txt
                ${CMAKE_CURRENT_SOURCE_DIR}/libraw/fk_tile_threads.h
                ${CMAKE_CURRENT_SOURCE_DIR}/libraw/fk_tile_threads.cpp <SOURCE_DIR>/
  CMAKE_ARGS ${_common_args} -DFK_LIBRAW_THREADS=${FK_LIBRAW_THREADS}
  DEPENDS zlib libjpeg
)

ExternalProject_Add(nlohmann_json
  LIST_SEPARATOR |
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG ${FK_JSON_TAG}
  GIT_SHALLOW ON
  UPDATE_DISCONNECTED ON
  CMAKE_ARGS ${_common_args} -DJSON_BuildTests=OFF -DJSON_Install=ON
)

if(FK_DEPS_WITH_TESTS)
  ExternalProject_Add(googletest
    LIST_SEPARATOR |
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG ${FK_GTEST_TAG}
    GIT_SHALLOW ON
    UPDATE_DISCONNECTED ON
    CMAKE_ARGS ${_common_args} -Dgtest_force_shared_crt=ON -DBUILD_GMOCK=OFF
  )
endif()
