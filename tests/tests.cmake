add_library(formlight_test_support STATIC)
target_sources(formlight_test_support PUBLIC FILE_SET CXX_MODULES FILES tests/support/test_support.cppm)
target_link_libraries(formlight_test_support PUBLIC formlight_gltf)

# Each source supplies one named case. CTest still launches a separate process for each registration.
function(add_test_suite target folder)
    set(sources)
    set(case_declarations "")
    set(case_entries "")
    foreach(case IN LISTS ARGN)
        list(APPEND sources "tests/${folder}/${case}.cpp")
        string(APPEND case_declarations "int ${case}(int, char **);\n")
        string(APPEND case_entries "        {\"${case}\", ${case}},\n")
    endforeach()
    set(driver "${CMAKE_CURRENT_BINARY_DIR}/${target}_main.cpp")
    configure_file(tests/support/runner.cpp.in "${driver}" @ONLY)
    add_executable(${target} "${driver}" ${sources})
    target_include_directories(${target} PRIVATE tests/support)
endfunction()

add_test(NAME cli_help COMMAND formlight-renderer --help)
set_tests_properties(cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: formlight-renderer")
add_test(NAME gltf_invalid_index COMMAND "${CMAKE_COMMAND}"
    "-DRENDERER=$<TARGET_FILE:formlight-renderer>" "-DMODEL=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/invalid-index.gltf"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/gltf/invalid_index.cmake")
add_test(NAME gltf_invalid_attributes COMMAND "${CMAKE_COMMAND}"
    "-DRENDERER=$<TARGET_FILE:formlight-renderer>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/gltf/invalid_attributes.cmake")
add_test(NAME external_gltf COMMAND "${CMAKE_COMMAND}"
    "-DRENDERER=$<TARGET_FILE:formlight-renderer>" "-DASSETS=${CMAKE_CURRENT_SOURCE_DIR}/assets"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/gltf/external_gltf.cmake")
add_test(NAME cli_many_balls COMMAND formlight-renderer --preset many_balls --scene-seed 42 --seed 7 --pixel 128 72)
add_test(NAME cli_final_scene COMMAND formlight-renderer --preset final_scene --scene-seed 43 --pixel 160 120)

add_test_suite(core_tests core
    camera triangle_visibility custom_shader sphere_query emitter_sampling)
target_link_libraries(core_tests PRIVATE formlight_renderer_core)
add_test(NAME pinhole_camera COMMAND core_tests camera)
add_test(NAME triangle_visibility COMMAND core_tests triangle_visibility)
add_test(NAME custom_shader_clipping COMMAND core_tests custom_shader)
add_test(NAME sphere_query COMMAND core_tests sphere_query)
add_test(NAME emitter_sampling COMMAND core_tests emitter_sampling)

add_test_suite(gltf_import_tests gltf
    triangle_modes scene_graph_animation generated_normals texture_transform grayscale_alpha
    texture_coordinates box_geometry)
target_link_libraries(gltf_import_tests PRIVATE formlight_test_support)
add_test(NAME gltf_box_geometry COMMAND gltf_import_tests box_geometry "${CMAKE_CURRENT_SOURCE_DIR}/assets/BoxTextured.glb")
add_test(NAME gltf_triangle_modes COMMAND gltf_import_tests triangle_modes "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/triangle-modes.gltf")
add_test(NAME gltf_nested_instances COMMAND gltf_import_tests scene_graph_animation "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/nested-instances.gltf")
add_test(NAME gltf_generated_normals COMMAND gltf_import_tests generated_normals "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/folded-normals.gltf")
add_test(NAME texture_coordinates COMMAND gltf_import_tests texture_coordinates "${CMAKE_CURRENT_SOURCE_DIR}/assets/DualUvPanel.glb")
add_test(NAME gltf_texture_transform COMMAND gltf_import_tests texture_transform "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/texture-transform.gltf")
add_test(NAME gltf_grayscale_alpha COMMAND gltf_import_tests grayscale_alpha "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/grayscale-alpha.gltf")

add_test_suite(raster_material_tests raster
    material_sidedness shadow_sidedness shadow_pcf mask_visibility metallic_roughness_texture
    texture_minification normal_mapping emissive_panels ssaa transmission_layers
    box_penumbra)
target_link_libraries(raster_material_tests PRIVATE formlight_test_support formlight_io)
add_test(NAME box_penumbra COMMAND raster_material_tests box_penumbra "${CMAKE_CURRENT_SOURCE_DIR}/scenes/lighting/box-area-light.toml")
add_test(NAME metallic_roughness_texture COMMAND raster_material_tests metallic_roughness_texture
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/MetallicRoughnessPanel.glb")
add_test(NAME texture_minification COMMAND raster_material_tests texture_minification "${CMAKE_CURRENT_SOURCE_DIR}/scenes/materials/mip-checker.toml")
add_test(NAME normal_mapping COMMAND raster_material_tests normal_mapping "${CMAKE_CURRENT_SOURCE_DIR}/scenes/materials/normal-panels.toml")
add_test(NAME mask_visibility COMMAND raster_material_tests mask_visibility "${CMAKE_CURRENT_SOURCE_DIR}/scenes/materials/mask-panel.toml")
add_test(NAME material_sidedness COMMAND raster_material_tests material_sidedness "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sided-panels.gltf")
add_test(NAME shadow_sidedness COMMAND raster_material_tests shadow_sidedness "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sided-panels.gltf")
add_test(NAME shadow_pcf COMMAND raster_material_tests shadow_pcf "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sided-panels.gltf")
add_test(NAME blend_layers COMMAND raster_material_tests transmission_layers "${CMAKE_CURRENT_SOURCE_DIR}/assets/BlendLayers.glb"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/thin-glass.gltf"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/frosted-stripes.gltf"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/volume-slab.gltf")
add_test(NAME ssaa_edges COMMAND raster_material_tests ssaa "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sided-panels.gltf"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/EmissivePanels.glb")
add_test(NAME emissive_panels COMMAND raster_material_tests emissive_panels "${CMAKE_CURRENT_SOURCE_DIR}/scenes/materials/emissive-panels.toml")

add_test_suite(path_tracer_tests path
    path_first_hit path_frame path_direct_light cornell_diffuse path_specular
    cornell_caustic thin_lens motion_blur medium)
target_link_libraries(path_tracer_tests PRIVATE formlight_test_support formlight_io TBB::tbb)
add_test(NAME thin_lens COMMAND path_tracer_tests thin_lens)
add_test(NAME homogeneous_medium COMMAND path_tracer_tests medium
    "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/absorbing-sphere.toml"
    "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/scattering-media.toml")
add_test(NAME motion_blur COMMAND path_tracer_tests motion_blur "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/moving-sphere.toml")
add_test(NAME path_first_hit COMMAND path_tracer_tests path_first_hit "${CMAKE_CURRENT_SOURCE_DIR}/scenes/materials/emissive-panels.toml")
add_test(NAME path_frame_batches COMMAND path_tracer_tests path_frame "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/cornell-analytic.toml")
add_test(NAME path_direct_light COMMAND path_tracer_tests path_direct_light "${CMAKE_CURRENT_SOURCE_DIR}/scenes/lighting/box-area-light.toml"
    "${CMAKE_CURRENT_SOURCE_DIR}/scenes/lighting/color-bleed-room.toml")
add_test(NAME cornell_diffuse COMMAND path_tracer_tests cornell_diffuse "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/cornell-diffuse.toml")
add_test(NAME path_specular COMMAND path_tracer_tests path_specular "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/cornell-glass.toml")
add_test(NAME cornell_analytic_sphere COMMAND path_tracer_tests path_specular "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/cornell-analytic.toml")
add_test(NAME cornell_caustic COMMAND path_tracer_tests cornell_caustic "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/cornell-glass.toml")

add_test_suite(scene_preset_tests scenes
    sphere_texture perlin checker many_balls final_ground
    final_cluster final_scene scene_config)
target_link_libraries(scene_preset_tests PRIVATE formlight_test_support formlight_io TBB::tbb)
add_test(NAME sphere_texture COMMAND scene_preset_tests sphere_texture "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sphere-uv.png")
add_test(NAME perlin_marble COMMAND scene_preset_tests perlin "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/marble.toml")
add_test(NAME checker_texture COMMAND scene_preset_tests checker "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/checker.toml")
add_test(NAME many_balls COMMAND scene_preset_tests many_balls "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/many-balls.toml")
add_test(NAME final_ground COMMAND scene_preset_tests final_ground "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/final-scene.toml")
add_test(NAME final_cluster COMMAND scene_preset_tests final_cluster "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/final-scene.toml")
add_test(NAME final_scene_composition COMMAND scene_preset_tests final_scene "${CMAKE_CURRENT_SOURCE_DIR}/scenes/path/final-scene.toml")
add_test(NAME scene_config_round_trip COMMAND scene_preset_tests scene_config "${CMAKE_CURRENT_SOURCE_DIR}/scenes/lighting/box-area-light.toml")
add_test(NAME external_scene_round_trip COMMAND scene_preset_tests scene_config "${CMAKE_CURRENT_SOURCE_DIR}/scenes/materials/dual-uv-panel.toml")

if(FORMLIGHT_BUILD_VIEWER)
    add_test_suite(viewer_session_tests viewer
        navigation path_progress)
    target_link_libraries(viewer_session_tests PRIVATE formlight_viewer_session formlight_test_support)
    add_test(NAME viewer_navigation COMMAND viewer_session_tests navigation "${CMAKE_CURRENT_SOURCE_DIR}/assets/BoxTextured.glb"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/DualUvPanel/DualUvPanel.gltf"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/nested-instances.gltf")
    set_tests_properties(viewer_navigation PROPERTIES TIMEOUT 15)
    add_test(NAME viewer_path_progress COMMAND viewer_session_tests path_progress)
    set_tests_properties(viewer_path_progress PROPERTIES TIMEOUT 30)

    add_test_suite(viewer_window_tests viewer
        close_window display_rgb8 inspector_scroll)
    target_link_libraries(viewer_window_tests PRIVATE formlight_viewer_window formlight_io SDL3::SDL3 imgui::imgui)
    add_dependencies(viewer_window_tests formlight-renderer)
    add_test(NAME viewer_close_during_render COMMAND viewer_window_tests close_window "${CMAKE_CURRENT_SOURCE_DIR}/scenes/lighting/box-area-light.toml")
    set_tests_properties(viewer_close_during_render PROPERTIES TIMEOUT 20 ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
    add_test(NAME viewer_inspector_scroll COMMAND viewer_window_tests inspector_scroll "${CMAKE_CURRENT_SOURCE_DIR}/scenes/lighting/box-area-light.toml")
    set_tests_properties(viewer_inspector_scroll PROPERTIES TIMEOUT 15 ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
    add_test(NAME viewer_display_rgb8 COMMAND "${CMAKE_COMMAND}"
        "-DRENDERER=$<TARGET_FILE:formlight-renderer>" "-DCHECK=$<TARGET_FILE:viewer_window_tests>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/viewer_display.cmake")
    set_tests_properties(viewer_display_rgb8 PROPERTIES TIMEOUT 30 ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
endif()
