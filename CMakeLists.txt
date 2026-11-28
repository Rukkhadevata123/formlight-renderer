cmake_minimum_required(VERSION 4.5)
option(FORMLIGHT_BUILD_VIEWER "Build the SDL3 and Dear ImGui preview window" OFF)
if(FORMLIGHT_BUILD_VIEWER)
    list(APPEND VCPKG_MANIFEST_FEATURES viewer)
endif()
project(formlight-renderer LANGUAGES C CXX)

find_package(fastgltf CONFIG REQUIRED)
find_package(mikktspace CONFIG REQUIRED)
find_package(Stb REQUIRED)
find_package(TBB CONFIG REQUIRED COMPONENTS tbb)
find_package(tomlplusplus CONFIG REQUIRED)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)

add_library(formlight_renderer_core STATIC src/raster/clipping.cpp src/ray/bvh.cpp src/config/many_balls.cpp src/config/presets.cpp)
target_sources(formlight_renderer_core PUBLIC
    FILE_SET CXX_MODULES FILES
        src/geometry.cppm
        src/sampling.cppm
        src/path/emitter_sampling.cppm
        src/path/target_sampling.cppm
        src/path/medium.cppm
        src/path/checker.cppm
        src/path/perlin.cppm
        src/path/specular.cppm
        src/image.cppm
        src/texture.cppm
        src/camera.cppm
        src/config/scene_config.cppm
        src/triangle.cppm
        src/mesh_instance.cppm
        src/lighting.cppm
        src/lighting/material.cppm
        src/lighting/direct_lighting.cppm
        src/raster/coverage.cppm
        src/raster/shadow_map.cppm
        src/raster/raster.cppm
        src/raster/shader.cppm
        src/ray_query.cppm
        src/ray/sphere.cppm
)
target_compile_features(formlight_renderer_core PUBLIC cxx_std_23)
set_source_files_properties(src/config/presets.cpp PROPERTIES
    COMPILE_DEFINITIONS "FORMLIGHT_EARTH_TEXTURE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/assets/earthmap.jpg\"")

add_library(formlight_io STATIC src/io/image_codec.cpp src/config/scene_toml.cpp)
target_sources(formlight_io PUBLIC FILE_SET CXX_MODULES FILES src/io/image_codec.cppm src/config/scene_toml.cppm)
target_sources(formlight_io PRIVATE FILE_SET internal_modules TYPE CXX_MODULES FILES src/io/output_file.cppm)
target_link_libraries(formlight_io PUBLIC formlight_renderer_core PRIVATE tomlplusplus::tomlplusplus)
target_include_directories(formlight_io SYSTEM PRIVATE "${Stb_INCLUDE_DIR}")

add_library(formlight_gltf STATIC src/io/gltf.cpp src/preview/shading.cpp src/preview/compositing.cpp
    src/preview/path_frame.cpp src/preview/final_scene.cpp)
target_sources(formlight_gltf PUBLIC FILE_SET CXX_MODULES FILES src/io/gltf.cppm src/path/integrator.cppm src/preview.cppm)
target_sources(formlight_gltf PRIVATE FILE_SET internal_modules TYPE CXX_MODULES FILES
    src/io/gltf/animation.cppm src/io/gltf/mesh.cppm src/io/gltf/resources.cppm src/io/gltf/tangents.cppm
    src/io/gltf/texture_transform.cppm)
target_link_libraries(formlight_gltf PUBLIC formlight_renderer_core PRIVATE fastgltf::fastgltf mikktspace::mikktspace formlight_io TBB::tbb)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # fastgltf's accessor templates emit half-float conversions. CMake invokes the MSVC-style linker directly.
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" --rtlib=compiler-rt --print-libgcc-file-name
        OUTPUT_VARIABLE clang_builtins OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    target_link_libraries(formlight_gltf PRIVATE "${clang_builtins}")
endif()

if(WIN32)
    set(formlight_app_manifest src/windows/utf8.manifest)
endif()
add_executable(formlight-renderer src/main.cpp src/cli/pixel_report.cpp ${formlight_app_manifest})
target_sources(formlight-renderer PRIVATE FILE_SET CXX_MODULES FILES src/cli/render_options.cppm)
target_link_libraries(formlight-renderer PRIVATE formlight_gltf formlight_io)

add_executable(custom_shader examples/custom_shader.cpp ${formlight_app_manifest})
target_link_libraries(custom_shader PRIVATE formlight_renderer_core formlight_io)

if(FORMLIGHT_BUILD_VIEWER)
    find_package(SDL3 CONFIG REQUIRED)
    find_package(imgui CONFIG REQUIRED)
    add_library(formlight_viewer_session STATIC src/viewer/session.cpp)
    target_sources(formlight_viewer_session PUBLIC FILE_SET CXX_MODULES FILES
        src/viewer/orbit_camera.cppm src/viewer/session.cppm src/viewer/document.cppm)
    target_link_libraries(formlight_viewer_session PUBLIC formlight_gltf)
    add_library(formlight_viewer_window STATIC)
    target_sources(formlight_viewer_window PUBLIC FILE_SET CXX_MODULES FILES
        src/viewer/appearance.cppm src/viewer/file_dialogs.cppm src/viewer/settings_panel.cppm src/viewer/window.cppm)
    target_link_libraries(formlight_viewer_window PUBLIC formlight_viewer_session PRIVATE formlight_io SDL3::SDL3 imgui::imgui)
    add_executable(formlight-viewer src/viewer/main.cpp ${formlight_app_manifest})
    target_link_libraries(formlight-viewer PRIVATE formlight_viewer_window formlight_io)
    add_custom_target(formlight_viewer_fonts
        COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts" "$<TARGET_FILE_DIR:formlight-viewer>/fonts"
        COMMENT "Copying viewer fonts" VERBATIM)
    add_dependencies(formlight-viewer formlight_viewer_fonts)
endif()

include(CTest)
if(BUILD_TESTING)
    include(tests/tests.cmake)
endif()
