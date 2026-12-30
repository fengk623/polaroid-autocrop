configure_file(include/fk/product_info.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/fk/product_info.hpp @ONLY)
# Embed the film-type library (single source: core/detection/film_types.json).
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/detection/film_types.json FK_FILM_TYPES_JSON)
configure_file(src/detection/film_types_json.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/film_types_json.hpp @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/detection/film_types.json)

set(FK_CORE_SOURCES
  src/version.cpp
  src/common.cpp
  src/util.cpp
  src/file_safety.cpp
  src/memory.cpp
  src/cache.cpp
  src/image.cpp
  src/sha256.cpp
  src/color.cpp
  src/metadata.cpp
  src/geometry.cpp
  src/tiff_util.cpp
  src/tiff_source.cpp
  src/tiff_sink.cpp
  src/image_file.cpp
  src/image_raw.cpp
  src/decoded_share.cpp
  src/platform_decode.cpp
  src/detection/cv.cpp
  src/detection/proxy.cpp
  src/detection/even_margin.cpp
  src/detection/film_types.cpp
  src/detection/detect.cpp
  src/detection/refine.cpp
  src/detection/perspective.cpp
  src/detection/table_plane.cpp
  src/pixel_ops.cpp
  src/parallel_read.cpp
  src/relink.cpp
  src/relink_assess.cpp
  src/graded_profile.cpp
  src/output_stage.cpp
  src/glare.cpp
  src/export.cpp
  src/composite.cpp
  src/project.cpp
  src/redetect.cpp
  src/library.cpp
  src/library_view.cpp
)

add_library(fkcore STATIC ${FK_CORE_SOURCES})
add_library(fk::core ALIAS fkcore)
target_include_directories(fkcore PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_include_directories(fkcore PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(fkcore PUBLIC Threads::Threads PRIVATE TIFF::tiff PNG::PNG JPEG::JPEG ZLIB::ZLIB
  WebP::webp WebP::webpdemux LibRaw::raw
  lcms2::lcms2 nlohmann_json::nlohmann_json)
if(APPLE)
  # U067: HEIC through ImageIO
  target_link_libraries(fkcore PRIVATE "-framework ImageIO" "-framework CoreGraphics" "-framework CoreFoundation")
elseif(WIN32)
  target_link_libraries(fkcore PRIVATE windowscodecs ole32)
endif()
fk_set_warnings(fkcore)
