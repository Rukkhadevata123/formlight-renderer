import std;
import formlight.ray_query;
import formlight.direct_lighting;
import formlight.lighting;
import formlight.material;
import formlight.sampling;
import formlight.emitter_sampling;
import formlight.target_sampling;

namespace
{
using namespace formlight;

bool check_area_light()
{
    // Power = 4 pi^2 gives incident weight pi two units below the light center.
    const RectangleLight light{{0, 2, 0}, {2, 0, 0}, {0, 0, 2}, 4 * std::numbers::pi * std::numbers::pi};
    const Vec3 up{0, 1, 0};
    const Vec3 center = light.sample(0.5, 0.5);
    const auto white_weight = [](IncidentLight sample, double expected)
    {
        return sample.weight.x == sample.weight.y && sample.weight.y == sample.weight.z &&
               std::abs(sample.weight.x - expected) <= 1e-12;
    };
    if (!white_weight(light.incident({}, center), std::numbers::pi) ||
        !white_weight(light.incident({}, light.sample(1, 0.5)), 8 * std::numbers::pi / (5 * std::sqrt(5.0))) ||
        light.incident({0, 4, 0}, center).weight != Vec3{})
    {
        std::cerr << "Rectangle emission or diffuse geometry term disagrees with the analytic weight\n";
        return false;
    }

    const std::array mesh{
        Triangle{.vertices = {TriangleVertex{{-8, 0, -8}}, TriangleVertex{{0, 0, 8}}, TriangleVertex{{8, 0, -8}}}}};
    const MeshInstance floor{InstanceId{0}, mesh};
    const SurfaceRayOrigin receiver{floor, mesh.front(), {0.25, 0.5, 0.25}};
    const MetallicRoughnessBrdf metal{{{0.75f, 0.375f, 0.125f}, {}, 1, 0.5}, up, up};
    const AreaLighting area{light, {16, 7}};
    // Adjacent pixels on this flat receiver should both see the unit-weight light center during navigation.
    for (const auto pixel : {40u, 41u})
    {
        DiagnosticLight record{};
        const auto color =
            area.evaluate(receiver, metal, {.pixel = pixel, .pattern = AreaLightPattern::Center}, &record);
        // At normal incidence the GGX lobe returns four times the metal's base RGB under this light.
        const auto error = abs_components(color - Vec3{3, 1.5, 0.5});
        if (record.samples.size() != 1 || record.samples.front().position != center ||
            std::max({error.x, error.y, error.z}) > 1e-12)
        {
            std::cerr << "Navigation samples must hit the same rectangle center at every pixel\n";
            return false;
        }
    }
    const MetallicRoughnessBrdf white_metal{{{1, 1, 1}, {}, 1, 1}, up, up};
    DiagnosticLight record{};
    const auto unobstructed = area.evaluate(receiver, white_metal, {}, &record);
    for (const auto &sample : record.samples)
    {
        // For F0 = 1, roughness = 1 and V = N, the BRDF times N.L reduces to c / (2 pi (1 + c)).
        const auto incident = light.incident(receiver.position(), sample.position.value());
        const double cosine = dot(up, incident.direction);
        const double expected = incident.weight.x * cosine / (2 * std::numbers::pi * (1 + cosine));
        if (std::abs(sample.direct.x - expected) > 1e-12)
        {
            std::cerr << "Rectangle BRDF must use each sampled direction\n";
            return false;
        }
    }
    const auto with_panel = [&](double height)
    {
        const std::array panels{MeshInstance{InstanceId{1}, mesh, {Basis3{}, {0, height, 0}}}};
        const SurfaceBvh blockers{panels};
        return area.evaluate(receiver, white_metal, {.blockers = &blockers});
    };
    if (!(unobstructed.x > 0 && with_panel(1) == Vec3{} && with_panel(3) == unobstructed))
    {
        std::cerr << "Only the panel between the receiver and rectangle should cast a shadow\n";
        return false;
    }
    return true;
}

void check_emitter_pdf()
{
    const std::array mesh{
        Triangle{.vertices = {TriangleVertex{{-1, -1, 0}}, TriangleVertex{{1, -1, 0}}, TriangleVertex{{0, 1, 0}}}}};
    // The two instances span the same solid angle; their areas are 2 and 8 and their distances are 2 and 4.
    const Basis3 mirrored{.x = {-2, 0, 0}, .y = {0, 2, 0}};
    std::array targets{MeshInstance{InstanceId{0}, mesh, {Basis3{}, {0, 0, 2}}},
                       MeshInstance{InstanceId{1}, mesh, {mirrored, {0, 0, 4}}}};
    const auto emits = [](const Triangle &) { return true; };
    {
        const EmitterSampler overlapping{targets, emits};
        if (std::abs(overlapping.density({{}, {0, 0, 1}}) - 2.0) > 1e-12 || overlapping.density({{}, {0, 0, -1}}) != 0)
        {
            throw std::runtime_error("Emitter PDF must sum all positive-distance preimages of a direction");
        }
    }
    targets[1].transform = {mirrored, {6, 0, 4}};
    const EmitterSampler separated{targets, emits};
    PathSampler rng{17, 0, 0};
    constexpr int samples = 32768;
    int far_count = 0;
    Vec3 centroid{};
    for (int i = 0; i < samples; ++i)
    {
        const Vec3 d = separated.sample({}, rng).value();
        const bool far = d.x / d.z > 0.75;
        const double t = (far ? 4 : 2) / d.z;
        const double expected_pdf = t * t / (10 * d.z);
        if (std::abs(dot(d, d) - 1) > 1e-12 || std::abs(separated.density({{}, d}) / expected_pdf - 1) > 1e-12)
        {
            throw std::runtime_error("Generated emitter direction and world-area PDF disagree");
        }
        far_count += far;
        if (far)
        {
            centroid = centroid + d * t;
        }
    }
    const auto offset = centroid / far_count - Vec3{6, -2.0 / 3, 4};
    if (std::abs(static_cast<double>(far_count) / samples - 0.8) > 0.015 ||
        std::hypot(offset.x, offset.y, offset.z) > 0.03)
    {
        throw std::runtime_error("Samples must select instances by area and cover the selected triangle uniformly");
    }
    const EmitterSampler empty{targets, [](const Triangle &) { return false; }};
    if (!empty.empty() || empty.sample({}, rng) || empty.density({{}, {0, 0, 1}}) != 0)
    {
        throw std::runtime_error("Empty emitter list produced a direction or nonzero density");
    }
    const EmitterSampler flat{std::span{targets}.first(1), emits};
    if (flat.sample({3, 0, 2}, rng) || flat.density({{3, 0, 2}, {-1, 0, 0}}) != 0)
    {
        throw std::runtime_error("An edge-on emitter has zero solid angle");
    }
}
void check_moving_target()
{
    const std::array spheres{SphereInstance{.shape = {{-3, 0, 5}, 1, {6, 0, 0}}, .sampling_target = true}};
    const DirectionTargets targets{{}, [](const Triangle &) { return false; }, spheres};
    PathSampler rng{7, 0, 0};
    for (const double time : {0.0, 0.5, 1.0})
    {
        const double x = -3 + 6 * time;
        const double sine_squared = 1 / (x * x + 25);
        const double pdf = (1 + std::sqrt(1 - sine_squared)) / (2 * std::numbers::pi * sine_squared);
        for (int i = 0; i < 128; ++i)
        {
            const Ray ray{{}, targets.sample({}, rng, time).value(), time};
            if (!intersect_sphere(ray, spheres.front().shape, {0, 10}) || std::abs(targets.density(ray) - pdf) > 1e-10)
            {
                throw std::runtime_error("Proposal direction or PDF differs from the sphere at the sampled time");
            }
        }
    }
}

void check_extra_target()
{
    const std::array mesh{
        Triangle{.vertices = {TriangleVertex{{-1, -1, 0}}, TriangleVertex{{1, -1, 0}}, TriangleVertex{{0, 1, 0}}}}};
    const std::array instances{MeshInstance{InstanceId{3}, mesh, {Basis3{}, {0, 0, 2}}, true}};
    const DirectionTargets sphere{instances, [](const Triangle &) { return false; }};
    const DirectionTargets overlap{instances, [](const Triangle &) { return true; }};
    // The triangle has area 2; its enclosing sphere has radius sqrt(2). From the origin the half angle is 45 degrees.
    const double cap_height = 1 - std::sqrt(0.5);
    const double sphere_pdf = 1 / (2 * std::numbers::pi * cap_height);
    const Ray central{{}, {0, 0, 1}};
    if (std::abs(overlap.density(central) - 0.5 * (2 + sphere_pdf)) > 1e-12 || sphere.density({{}, {1, 0, 0}}) != 0)
    {
        throw std::runtime_error("Overlapping emitter and instance target have incorrect mixture density");
    }

    PathSampler rng{7, 1, 0};
    double sum_z = 0;
    constexpr unsigned draws = 8192;
    for (unsigned i = 0; i < draws; ++i)
    {
        const auto d = sphere.sample({}, rng).value();
        if (std::abs(dot(d, d) - 1) > 1e-12 || std::abs(sphere.density({{}, d}) - sphere_pdf) > 1e-12)
        {
            throw std::runtime_error("Sampled target direction lies outside its uniform cone");
        }
        sum_z += d.z;
    }
    if (std::abs(sum_z / draws - (1 - 0.5 * cap_height)) > 0.004)
    {
        throw std::runtime_error("Cosine of the cone angle must be uniformly distributed");
    }

    const Vec3 center{0, 0, 2};
    const auto d = sphere.sample(center, rng).value();
    if (std::abs(dot(d, d) - 1) > 1e-12 || sphere.density({center, d}) != 1 / (4 * std::numbers::pi))
    {
        throw std::runtime_error("An interior receiver must sample the full sphere");
    }
}
} // namespace

int emitter_sampling(int, char **)
{
    if (!check_area_light())
    {
        return 1;
    }
    check_emitter_pdf();
    check_extra_target();
    check_moving_target();
    return 0;
}
