#include "ray_reference.hpp"

import std;
import formlight.test_support;
import formlight.gltf;
import formlight.preview;
import formlight.raster;
import formlight.ray_query;

namespace
{
bool check_lit_box(const formlight::GltfScene &scene)
{
    using namespace formlight;
    const auto bounds = scene.bounds();
    const auto view =
        frame_bounds(bounds, bounds, {64, 48}, CameraSettings{}.vertical_fov_degrees * std::numbers::pi / 180);
    const auto base = PreviewRenderer{scene}.render(view);
    const DirectionalLighting lighting{DirectionalLight{{-2, 2, 1}}};
    const auto lit = PreviewRenderer{scene, lighting}.render(view);
    const auto check_face = [&](Vec3 normal)
    {
        const auto point = view.camera.project(normal * 0.5).value().image;
        const int x = static_cast<int>(point.x), y = static_cast<int>(point.y);
        const auto color = base[y, x], shaded = lit[y, x];
        const auto view_direction = view.camera.ray_for_sample(pixel_center(x, y)).direction * -1;
        // BoxTextured specifies metallic zero and relies on the glTF default roughness of one.
        const MetallicRoughnessBrdf brdf{{color, {}, 0, 1}, normal, view_direction};
        const Vec3 expected = brdf.evaluate_times_cosine(lighting.light.toward_light()) * std::numbers::pi;
        const auto error = abs_components(expected - Vec3{shaded.r, shaded.g, shaded.b});
        return std::max({color.r, color.g, color.b}) > 0.01f && std::max({error.x, error.y, error.z}) < 1e-6;
    };
    // The three visible face normals in world space are +X, +Y and +Z.
    return check_face({1, 0, 0}) && check_face({0, 1, 0}) && check_face({0, 0, 1});
}
bool check_ground_shadow(formlight::GltfScene &scene)
{
    using namespace formlight;
    add_preview_ground(scene, world_bounds(scene.instances()));
    // These rays look up through the floor into the footprint of the box.
    const PinholeCamera below{{{0.85, -1.8, 1.35}, {0, -0.5, 0}, {0, 1, 0}, 0.15}, {4, 4}};
    const auto underside = clip_to_bounds(below, world_bounds(scene.instances()));
    const PreviewRenderer renderer{scene};
    for (int y = 0; y < below.extent().height; ++y)
    {
        for (int x = 0; x < below.extent().width; ++x)
        {
            const auto hit = renderer.diagnose(underside, {x, y}).samples.at(0).surface;
            if (!hit || hit->hit.surface.id.instance != scene.instances().back().id)
            {
                std::cerr << "Box bottom shows through the opaque preview ground\n";
                return false;
            }
        }
    }
    // Look down from the shadow side so the box top does not hide its contact edge.
    const PinholeCamera overhead{{.position = {0, 4, -0.75},
                                  .target = {0, 0, -0.75},
                                  .up = {0, 0, -1},
                                  .vertical_fov_radians = std::numbers::pi / 3},
                                 {128, 128}};
    const PreviewView view{overhead, {1, 6}};
    const auto lit = PreviewRenderer{scene, DirectionalLighting{}}.render(view);
    const auto check = [&](const ColorImage &shadowed, Vec3 world, bool blocked)
    {
        const auto p = overhead.project(world).value().image;
        const int x = static_cast<int>(p.x), y = static_cast<int>(p.y);
        const auto plain = lit[y, x], actual = shadowed[y, x];
        const LinearColor expected = blocked ? LinearColor{0, 0, 0, 1} : plain;
        return plain.r > 0 && actual.r == expected.r && actual.g == expected.g && actual.b == expected.b;
    };
    // At floor height the top of the unit box projects by (-1/4, 0, -3/4).
    for (const auto method : {ShadowMethod::Map, ShadowMethod::Ray})
    {
        const auto shadowed = PreviewRenderer{scene, DirectionalLighting{.shadows = method}}.render(view);
        if (!check(shadowed, {0, -0.5, -0.55}, true) || !check(shadowed, {0, -0.5, -0.8}, true) ||
            !check(shadowed, {0, -0.5, -1.45}, false) || !check(shadowed, {0, 0.5, 0}, false))
        {
            std::cerr << (method == ShadowMethod::Map ? "Shadow map" : "Shadow ray")
                      << " disagrees with the box footprint or shadows a lit surface\n";
            return false;
        }
    }
    // From this floor pixel the first lamp is in front of the box, the second is beyond it.
    const PixelCoord floor_pixel{64, 45};
    for (const auto &[position, blocked] : {std::pair{Vec3{0, -0.3, -1}, false}, std::pair{Vec3{0, 0.5, 1}, true}})
    {
        const PreviewRenderer point_renderer{scene, PointLighting{PointLight{position, {1, 1, 1}, 4}}};
        const auto report = point_renderer.diagnose(view, floor_pixel);
        const auto &sample = report.samples.at(0);
        const auto pixel = point_renderer.render(view)[floor_pixel.y, floor_pixel.x];
        if (sample.lights.at(0).samples.size() != 1 || sample.lights.at(0).samples[0].position != position ||
            pixel.r != report.color.r || (pixel.r > 0) == blocked ||
            sample.lights.at(0).samples[0].shadow.state != (blocked ? ShadowState::Blocked : ShadowState::Visible))
        {
            std::cerr << "Point shadow must end at the lamp and agree with pixel inspection\n";
            return false;
        }
        if (blocked && sample.lights.at(0).samples[0].shadow.blocker.value().instance != scene.instances().front().id)
        {
            std::cerr << "Point light diagnostic identifies the wrong blocker\n";
            return false;
        }
    }
    const AreaLighting area{RectangleLight{{0, 2.5, 1.5}, {1, 0, 0}, {0, 0, 1}, 240}, {64, 7}};
    const PreviewRenderer area_renderer{scene, area};
    const auto frame = area_renderer.render(view);
    auto unshadowed = area;
    unshadowed.shadows = false;
    struct Probe
    {
        double z;
        int min_blocked, max_blocked;
    };
    // At z = -1.5 the top edge of the box cuts through the center of the rectangle.
    for (const auto [z, min_blocked, max_blocked] : {Probe{-0.6, 64, 64}, Probe{-1.5, 20, 44}, Probe{-2.4, 0, 0}})
    {
        const auto p = overhead.project({0, -0.5, z}).value().image;
        const PixelCoord pixel{static_cast<int>(p.x), static_cast<int>(p.y)};
        const auto report = area_renderer.diagnose(view, pixel);
        const auto &sample = report.samples.at(0);
        const auto &floor = scene.instances().back();
        if (!sample.surface || sample.surface->hit.surface.id.instance != floor.id ||
            sample.surface->material_index != floor.triangles.front().material_index ||
            sample.lights.at(0).samples.size() != 64)
        {
            std::cerr << "Expected 64 rectangle samples on the ground material\n";
            return false;
        }
        int blocked = 0;
        Vec3 sum{};
        for (std::size_t i = 0; i < sample.lights.at(0).samples.size(); ++i)
        {
            const auto &shadow = sample.lights.at(0).samples[i].shadow;
            if (shadow.state == ShadowState::Blocked)
            {
                if (!shadow.blocker || shadow.blocker->instance != scene.instances().front().id)
                {
                    std::cerr << "Expected the box to block the ground sample\n";
                    return false;
                }
                ++blocked;
            }
            sum = sum + sample.sample_contribution(0, i);
        }
        const auto color = frame[pixel.y, pixel.x];
        if (min_blocked != max_blocked)
        {
            const auto full = PreviewRenderer{scene, unshadowed}.diagnose(view, pixel).color.r;
            if (!(color.r > 0.3f * full && color.r < 0.7f * full))
            {
                std::cerr << "Expected partial light at the edge of the box shadow\n";
                return false;
            }
        }
        if (std::tie(color.r, color.g, color.b) != std::tie(report.color.r, report.color.g, report.color.b) ||
            std::max({std::abs(sum.x - color.r), std::abs(sum.y - color.g), std::abs(sum.z - color.b)}) > 1e-6 ||
            blocked < min_blocked || blocked > max_blocked)
        {
            std::cerr << std::format("Pixel replay at z={} disagrees with the shadow footprint or linear RGB\n", z);
            return false;
        }
    }
    return true;
}
} // namespace

int box_geometry(int argc, char **argv)
{
    using namespace formlight;
    if (argc != 2)
    {
        std::cerr << "Expected the BoxTextured.glb fixture path\n";
        return 1;
    }
    auto scene = formlight::test::load_scene_or_throw(argv[1]);
    const auto instances = scene.instances();
    if (scene.mesh_count() != 1 || instances.size() != 1 || instances.front().triangles.size() != 12)
    {
        std::cerr << "Expected one box mesh, one instance and twelve triangles\n";
        return 1;
    }
    if (instances.front().triangles[6].vertices.front().normal.y != -1)
    {
        std::cerr << "Expected the authored local -Y normal on the box front face\n";
        return 1;
    }
    constexpr ImageExtent extent{64, 48};
    constexpr double camera_x = 1.0 / 48;
    const PinholeCamera camera{{.position = {camera_x, 0, 2.5},
                                .target = {camera_x, 0, 0},
                                .up = {0, 1, 0},
                                .vertical_fov_radians = std::numbers::pi / 2},
                               extent};
    std::vector<std::optional<RasterHit>> pixels(extent.width * extent.height);
    const VisibilityBuffer buffer{pixels.data(), extent.height, extent.width};
    const auto image = PreviewRenderer{scene}.render({camera, {1, 4}});
    for (const auto &triangle : RasterTriangle::prepare(camera, instances, {1, 4}))
    {
        triangle.rasterize(buffer);
    }
    for (int y = 0; y < extent.height; ++y)
    {
        for (int x = 0; x < extent.width; ++x)
        {
            const auto point = pixel_center(x, y);
            const auto ray = camera.ray_for_sample(point);
            const auto hit = test::intersect(ray, instances, {0, std::numeric_limits<double>::infinity()});
            const auto &pixel = buffer[y, x];
            const bool visible = x >= 26 && x < 38 && y >= 18 && y < 30;
            if (pixel.has_value() != visible || hit.has_value() != visible)
            {
                std::cerr << std::format("Box silhouette differs at ({}, {})\n", x, y);
                return 1;
            }
            if (visible)
            {
                // The parent's rotation puts local -Y at world +Z. The face uses U in [3,4].
                const auto id = std::to_underlying(pixel->surface.id.primitive);
                if (pixel->surface.id != hit->surface.id || pixel->surface.id.instance != InstanceId{1} ||
                    (id != 6 && id != 7))
                {
                    std::cerr << std::format("Wrong front face at ({}, {})\n", x, y);
                    return 1;
                }
                const auto &face = instances.front().triangles[id];
                const auto raster_uv = face.uv_at(pixel->surface.weights);
                const auto ray_uv = face.uv_at(hit->surface.weights);
                const double u = 3.5 - (camera_x + (point.x - 32) / 12);
                const double v = 0.5 - (24 - point.y) / 12;
                constexpr double tolerance = 1e-12;
                if (!(std::abs(pixel->view_depth - 2) <= tolerance &&
                      std::abs(camera.to_view(ray.at(hit->t)).depth - 2) <= tolerance &&
                      std::abs(raster_uv.u - u) <= tolerance && std::abs(raster_uv.v - v) <= tolerance &&
                      std::abs(ray_uv.u - u) <= tolerance && std::abs(ray_uv.v - v) <= tolerance))
                {
                    std::cerr << std::format("Box depth or UV differs at ({}, {})\n", x, y);
                    return 1;
                }
            }
        }
    }
    // The 256px PNG spans 12 screen pixels. Its sampler blends nearest samples of levels 4 and 5.
    // These linear references use 16x16 and 32x32 box averages of the original sRGB texels.
    const auto matches_rgb = [&](int x, int y, Vec3 expected)
    {
        const auto color = image[y, x];
        const auto delta = abs_components(Vec3{color.r, color.g, color.b} - expected);
        return std::max({delta.x, delta.y, delta.z}) < 1e-6;
    };
    if (!matches_rgb(32, 19, {0.14995979, 0.41788507, 0.73791041}) ||
        !matches_rgb(32, 27, {0.10702310, 0.24228112, 0.02028856}))
    {
        std::cerr << "Repeated base-color texture has the wrong colors or orientation\n";
        return 1;
    }
    if (!check_lit_box(scene))
    {
        std::cerr << "Directional light disagrees with the world-space box face normals\n";
        return 1;
    }
    if (!check_ground_shadow(scene))
    {
        return 1;
    }
    return 0;
}
