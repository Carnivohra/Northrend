# Combine the Vulkan core with the surface implementation from the platform profile.

if(NOT NORTHREND_VULKAN_PLATFORM_SOURCES)
  message(FATAL_ERROR "Vulkan is not implemented for ${CMAKE_SYSTEM_NAME}")
endif()

function(northrend_embed_spirv source symbol output_name)
  set(source_path "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
  set(output_directory "${CMAKE_CURRENT_BINARY_DIR}/generated/Render/Vulkan/Shader")
  set(output_path "${output_directory}/${output_name}.hpp")

  file(READ "${source_path}" shader_hex HEX)
  string(LENGTH "${shader_hex}" shader_hex_length)
  math(EXPR shader_size "${shader_hex_length} / 2")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " shader_bytes "${shader_hex}")

  set(SHADER_SIZE "${shader_size}")
  set(SHADER_SYMBOL "${symbol}")
  set(SHADER_BYTES "${shader_bytes}")

  get_filename_component(output_path_directory "${output_path}" DIRECTORY)
  file(MAKE_DIRECTORY "${output_path_directory}")
  configure_file(
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/shader.hpp.in"
    "${output_path}"
    @ONLY)

  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source_path}")
  target_sources(Northrend PRIVATE "${source_path}" "${output_path}")
endfunction()

option(NORTHREND_GPU_PROFILING
  "Collect Vulkan GPU frame timings"
  OFF)

target_sources(Northrend
  PRIVATE
    Render/Vulkan/uniform.cpp
    Render/Vulkan/uniform.hpp
    Render/Vulkan/buffer.cpp
    Render/Vulkan/buffer.hpp
    Render/Vulkan/ranges.cpp
    Render/Vulkan/ranges.hpp
    Render/Vulkan/descriptor.hpp
    Render/Vulkan/result.hpp
    Render/Vulkan/commands.cpp
    Render/Vulkan/commands.hpp
    Render/Vulkan/Depth/pyramid.cpp
    Render/Vulkan/Depth/pyramid.hpp
    Render/Vulkan/depth.cpp
    Render/Vulkan/depth.hpp
    Render/Vulkan/device.cpp
    Render/Vulkan/device.hpp
    Render/Vulkan/Draw/batch.cpp
    Render/Vulkan/Draw/batch.hpp
    Render/Vulkan/Draw/draw.hpp
    Render/Vulkan/Draw/instance.hpp
    Render/Vulkan/frame.cpp
    Render/Vulkan/frame.hpp
    Render/Vulkan/instance.cpp
    Render/Vulkan/instance.hpp
    Render/Vulkan/Material/store.cpp
    Render/Vulkan/Material/store.hpp
    Render/Vulkan/Mesh/arena.cpp
    Render/Vulkan/Mesh/arena.hpp
    Render/Vulkan/Mesh/allocation.hpp
    Render/Vulkan/Mesh/skinning.cpp
    Render/Vulkan/Mesh/skinning.hpp
    Render/Vulkan/Mesh/mesh.cpp
    Render/Vulkan/Mesh/mesh.hpp
    Render/Vulkan/Mesh/page.cpp
    Render/Vulkan/Mesh/page.hpp
    Render/Vulkan/Mesh/store.cpp
    Render/Vulkan/Mesh/store.hpp
    Render/Vulkan/Mesh/pipeline.cpp
    Render/Vulkan/Mesh/pipeline.hpp
    Render/Vulkan/physical.cpp
    Render/Vulkan/physical.hpp
    Render/Vulkan/queue.hpp
    Render/Vulkan/Platform/Surface/creation.hpp
    Render/Vulkan/Platform/Surface/extension.hpp
    Render/Vulkan/surface.cpp
    Render/Vulkan/surface.hpp
    Render/Vulkan/target.cpp
    Render/Vulkan/target.hpp
    Render/Vulkan/Texture/store.cpp
    Render/Vulkan/Texture/store.hpp
    Render/Vulkan/Texture/blend.cpp
    Render/Vulkan/Texture/blend.hpp
    Render/Vulkan/Texture/allocation.hpp
    Render/Vulkan/Texture/allocator.cpp
    Render/Vulkan/Texture/allocator.hpp
    Render/Vulkan/Texture/texture.cpp
    Render/Vulkan/Texture/texture.hpp
    Render/Vulkan/transfer.cpp
    Render/Vulkan/transfer.hpp
    Render/Vulkan/Transfer/page.cpp
    Render/Vulkan/Transfer/page.hpp
    Render/Vulkan/Transfer/segment.hpp
    Render/Vulkan/Visibility/pass.cpp
    Render/Vulkan/Visibility/pass.hpp
    Render/Vulkan/Shader/Mesh/impostor.vert
    Render/Vulkan/Shader/Mesh/impostor.frag
    Render/Vulkan/Shader/Mesh/fragment.frag
    Render/Vulkan/Shader/Mesh/terrain.frag
    Render/Vulkan/Shader/Mesh/effects.vert
    Render/Vulkan/Shader/Mesh/material.glsl
    Render/Vulkan/Shader/Mesh/vertex.vert
    Render/Vulkan/Shader/module.cpp
    Render/Vulkan/Shader/module.hpp
    Render/Vulkan/Shader/Mesh/frame.glsl
    Render/Vulkan/Shader/Mesh/world.vert
    Render/Vulkan/Shader/Mesh/skin.comp
    Render/Vulkan/Shader/Depth/pyramid.comp
    Render/Vulkan/Shader/Texture/weights.glsl
    Render/Vulkan/Shader/Texture/blend.comp
    Render/Vulkan/Shader/Visibility/cluster.comp
    Render/Vulkan/swapchain.cpp
    Render/Vulkan/swapchain.hpp
    Render/Vulkan/vulkan.cpp
    ${NORTHREND_VULKAN_PLATFORM_SOURCES}
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
    FILES
      Render/Vulkan/vulkan.hpp)

if(NORTHREND_GPU_PROFILING)
  target_sources(Northrend
    PRIVATE
      Render/Vulkan/timer.cpp
      Render/Vulkan/timer.hpp)

  target_compile_definitions(Northrend
    PUBLIC
      NORTHREND_GPU_PROFILING)
endif()

northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/impostor-vertex.spv
  ImpostorVertex
  Mesh/impostor-vertex)
northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/impostor-fragment.spv
  ImpostorFragment
  Mesh/impostor-fragment)
northrend_embed_spirv(
  Render/Vulkan/Shader/Visibility/cluster.spv
  ClusterVisibility
  Visibility/cluster)
northrend_embed_spirv(
  Render/Vulkan/Shader/Depth/pyramid.spv
  DepthPyramid
  Depth/pyramid)
northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/skin.spv
  MeshSkin
  Mesh/skin)
northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/vertex.spv
  MeshVertex
  Mesh/vertex)
northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/world.spv
  MeshWorldVertex
  Mesh/world)
northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/fragment.spv
  MeshFragment
  Mesh/fragment)
northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/terrain.spv
  MeshTerrainFragment
  Mesh/terrain)
northrend_embed_spirv(
  Render/Vulkan/Shader/Texture/blend.spv
  TextureBlend
  Texture/blend)

target_include_directories(Northrend
  PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated")

target_compile_definitions(Northrend
  PRIVATE
    ${NORTHREND_VULKAN_PLATFORM_DEFINITIONS}
    $<$<CONFIG:Debug>:NORTHREND_VULKAN_VALIDATION>)

target_compile_definitions(volk
  PRIVATE
    ${NORTHREND_VULKAN_PLATFORM_DEFINITIONS})

target_link_libraries(Northrend
  PRIVATE
    volk::volk)

northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/effects-vertex.spv
  MeshEffectsVertex
  Mesh/effects-vertex)

northrend_embed_spirv(
  Render/Vulkan/Shader/Mesh/effects-fragment.spv
  MeshEffectsFragment
  Mesh/effects-fragment)
