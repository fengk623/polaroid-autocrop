# Build script for LibRaw (camera raw decoding), copied over the LibRaw source tree by the dependency
# superbuild: LibRaw ships autotools and hand-written makefiles only. Builds the static library from the same
# sources as Makefile.dist (every src/*/*.cpp but the *_ph.cpp placeholders), with zlib (deflate DNG),
# libjpeg (lossy DNG) and the X3F tools (older Sigma Foveon files), without OpenMP,
# RawSpeed or the DNG SDK, and installs it as LibRaw::raw.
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
if(WIN32)
  target_link_libraries(raw PUBLIC ws2_32)
endif()
install(TARGETS raw EXPORT LibRawTargets ARCHIVE DESTINATION lib)
install(DIRECTORY libraw/ DESTINATION include/libraw FILES_MATCHING PATTERN "*.h")
install(EXPORT LibRawTargets NAMESPACE LibRaw:: DESTINATION lib/cmake/LibRaw)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/LibRawConfig.cmake
     "include(CMakeFindDependencyMacro)\nfind_dependency(ZLIB)\nfind_dependency(JPEG)\ninclude(\${CMAKE_CURRENT_LIST_DIR}/LibRawTargets.cmake)\n")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/LibRawConfig.cmake DESTINATION lib/cmake/LibRaw)
