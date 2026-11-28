import std;
import formlight.test_support;
import formlight.preview;
import formlight.ray_query;

namespace
{
using namespace formlight;

struct ExpectedInstance
{
    InstanceId id;
    std::array<Vec3, 3> world_vertices;
};

constexpr ExpectedInstance expected[]{
    {InstanceId{1}, {{{1.5, -0.5, 0}, {2.5, -0.5, 0}, {2, 0.5, 0}}}},
    {InstanceId{3}, {{{-2.7, 2, 1.8}, {-2.7, 0, 1.8}, {-3.3, 1, 2.2}}}},
    {InstanceId{5}, {{{0.5, -2.5, 1}, {0.5, -0.5, 1}, {-0.5, -1.5, 1}}}},
};

void check_instances(const GltfScene &scene)
{
    if (scene.mesh_count() != 1 || scene.instances().size() != std::size(expected))
    {
        throw std::runtime_error("Expected three instances of one mesh");
    }
    const auto shared = scene.instances().front().triangles;
    for (const auto &[id, vertices] : expected)
    {
        const auto &instance = scene.instance(id);
        if (instance.id != id || instance.triangles.size() != 1 || instance.triangles.data() != shared.data())
        {
            throw std::runtime_error(
                std::format("Node {} did not reference the shared triangle", std::to_underlying(id)));
        }
        for (std::size_t i = 0; i < vertices.size(); ++i)
        {
            const auto actual = instance.transform.to_world_point(shared.front().vertices[i].position);
            const auto error = abs_components(actual - vertices[i]);
            if (!(std::max({error.x, error.y, error.z}) < 1e-6))
            {
                throw std::runtime_error(std::format("Node {} vertex {}: unexpected world position ({}, {}, {})",
                                                     std::to_underlying(id), i, actual.x, actual.y, actual.z));
            }
        }
    }
}

void check_picks(const GltfScene &scene)
{
    const PinholeCamera camera{{{0, 0, 9}, {0, 0, 0}, {0, 1, 0}, std::numbers::pi / 3}, {256, 192}};
    const auto view = clip_to_bounds(camera, world_bounds(scene.instances()));
    const PreviewRenderer renderer{scene};
    const SurfaceBvh bvh{scene.instances()};
    for (const auto &[id, vertices] : expected)
    {
        // Choose the pixel from the analytical coordinates, independently of the imported transform.
        const auto center = (vertices[0] + vertices[1] + vertices[2]) / 3;
        const auto projected = camera.project(center).value().image;
        const PixelCoord pixel{static_cast<int>(projected.x), static_cast<int>(projected.y)};
        const auto pick = renderer.diagnose(view, pixel);
        const auto &sample = pick.samples.at(0);
        const auto ray = camera.ray_for_sample(pixel_center(pixel.x, pixel.y));
        const auto hit = bvh.intersect_surface(ray, {0, std::numeric_limits<double>::infinity()});
        const SurfaceId target{id, PrimitiveId{0}};
        if (!sample.surface || sample.surface->hit.surface.id != target || !hit || hit->surface.id != target)
        {
            throw std::runtime_error(
                std::format("Expected node {} primitive 0 at ({}, {})", std::to_underlying(id), pixel.x, pixel.y));
        }
    }
}
void check_pose(const std::filesystem::path &asset, double time, Vec3 origin, Vec3 x_axis)
{
    const auto scene =
        formlight::test::load_scene_or_throw(asset, GltfContent::Materials, AnimationSettings{.time = time});
    const auto &instance = scene.instance(InstanceId{1});
    const auto offset = abs_components(instance.transform.to_world_point({}) - origin);
    const auto axis = abs_components(instance.transform.to_world_vector({1, 0, 0}) - x_axis);
    if (std::max({offset.x, offset.y, offset.z, axis.x, axis.y, axis.z}) > 1e-6 ||
        instance.triangles.data() != scene.instance(InstanceId{3}).triangles.data())
    {
        throw std::runtime_error(std::format("Unexpected animated parent/child transform or mesh copy at {} s", time));
    }
    const auto lights = scene.point_lights();
    if (lights.size() != 2 || lights[0].node != 0 || lights[1].node != 1 ||
        lights[0].light.position() != origin - Vec3{2, 0, 0} || lights[1].light.position() != origin)
    {
        throw std::runtime_error("Instanced point lights must follow their own animated nodes");
    }
    // At 2 m with a 4 m range the weight is 8 / 2^2 * (1 - (2/4)^4), even when the node has a scaled axis.
    const auto &point = lights[1].light;
    if (point.incident(origin + Vec3{2, 0, 0}).weight != Vec3{0.46875, 0.9375, 1.875} ||
        point.incident(origin + Vec3{4, 0, 0}).weight != Vec3{})
    {
        throw std::runtime_error("Point light intensity or range disagrees with world-space attenuation");
    }
    PreviewLighting lighting{DirectionalLighting{}};
    lighting.disabled_light_nodes = {0};
    const PinholeCamera camera{{origin + Vec3{0, 0, 3}, origin, {0, 1, 0}, std::numbers::pi / 3}, {9, 9}};
    const auto report = PreviewRenderer{scene, lighting}.diagnose(clip_to_bounds(camera, scene.bounds()), {4, 4});
    const auto &records = report.samples.at(0).lights;
    if (records.size() != 2 || records[0].origin != LightOrigin::Scene || records[1].origin != LightOrigin::GltfNode ||
        records[1].scene_index != 1 || records[1].samples.at(0).position != origin)
    {
        throw std::runtime_error("Disabling the parent light must retain the TOML light and animated child light");
    }
}

void check_fixed_visibility(const GltfScene &scene)
{
    const std::set fixed{InstanceId{3}, InstanceId{5}};
    const auto nodes = scene.stationary_meshes();
    if (!nodes || *nodes != fixed)
    {
        throw std::runtime_error("Only the two stationary instances of the shared mesh can reuse coverage");
    }
    AnimationRasterCache cache;
    const PinholeCamera camera{{{0, 0, 9}, {}, {0, 1, 0}, std::numbers::pi / 3}, {72, 48}};
    // The near plane first includes, then cuts through the tilted static instance. Reuse the same cache.
    for (const auto [time, near_depth] : {std::pair{0.0, 0.1}, {1.0, 0.1}, {1.0, 7.0}, {2.5, 0.1}})
    {
        const auto pose = scene.sampled_pose(time);
        const PreviewRenderer renderer{pose};
        const PreviewView view{camera, {near_depth, 15}};
        const auto actual = cache.render(renderer, view);
        const auto reference = renderer.render(view);
        for (int y = 0; y < actual.extent().height; ++y)
        {
            for (int x = 0; x < actual.extent().width; ++x)
            {
                if (test::rgb(actual[y, x]) != test::rgb(reference[y, x]))
                {
                    throw std::runtime_error(
                        std::format("Static clipping differs at ({}, {}) with near plane {}", x, y, near_depth));
                }
            }
        }
    }
}
} // namespace

int scene_graph_animation(int argc, char **argv)
{
    if (argc != 2)
    {
        return 1;
    }
    const auto loaded = formlight::GltfScene::load(argv[1], formlight::GltfContent::Materials, {}, true);
    if (!loaded)
    {
        throw std::runtime_error(loaded.error());
    }
    const auto &scene = *loaded;
    check_instances(scene);
    check_picks(scene);
    check_fixed_visibility(scene);
    // A meshless parent translates. Its child rotates 120 degrees on the shortest arc and steps to double X scale.
    check_pose(argv[1], 0, {2, 1, 0}, {1, 0, 0});
    check_pose(argv[1], 1, {3, 1, 0}, {std::sqrt(3.0) / 2, 0.5, 0});
    check_pose(argv[1], 2.5, {6, 1, 0}, {-1, std::sqrt(3.0), 0});
    check_pose(argv[1], 7, {6, 1, 0}, {-1, std::sqrt(3.0), 0});
    return 0;
}
