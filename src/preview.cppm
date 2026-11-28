export module formlight.preview;

import std;
export import formlight.gltf;
export import formlight.scene_config;
export import formlight.raster;
export import formlight.ray_query;
import formlight.shadow_map;
import formlight.path;

namespace formlight
{
export struct PreviewView
{
    PinholeCamera camera;
    ViewDepthRange depth{};
    // Pixel inspection replays the light samples used by the displayed frame.
    AreaLightPattern area_light_pattern{AreaLightPattern::ShiftedHalton};
    int ssaa{1};
    PathSampling path_sampling{};
    ThinLens lens{};
    ShutterInterval shutter{};
};

PreviewView sample_grid_view(const PreviewView &view);

// Immutable color and depth from the previous back-to-front layer pass.
struct TransmissionBackdrop
{
    const ColorImage &image;
    std::span<const double> depths;
    double max_radius; // In sample-grid pixels.
    int samples_per_axis;
    [[nodiscard]] LinearColor filtered(PixelCoord source, ImagePoint center, double depth, double roughness) const;
};

LinearColor resolve_samples(int count, auto color_at)
{
    Vec3 sum{};
    for (int i = 0; i < count; ++i)
    {
        const auto c = color_at(i);
        sum = sum + Vec3{c.r, c.g, c.b};
    }
    return {static_cast<float>(sum.x / count), static_cast<float>(sum.y / count), static_cast<float>(sum.z / count), 1};
}

export void add_preview_ground(GltfScene &scene, const Bounds3 &subject)
{
    const auto center = subject.center();
    const double radius = subject.radius();
    const double half = 3 * radius;
    // Separate the floor from coplanar bottom faces, even if the gap rounds away at large world coordinates.
    const double y = std::nextafter(subject.low.y - radius * 1e-7, -std::numeric_limits<double>::infinity());
    const TriangleVertex a{{center.x - half, y, center.z - half}}, b{{center.x - half, y, center.z + half}},
        c{{center.x + half, y, center.z + half}}, d{{center.x + half, y, center.z - half}};
    scene.add_solid_mesh({Triangle{.vertices = {a, b, c}}, Triangle{.vertices = {a, c, d}}}, {0.4f, 0.4f, 0.4f, 1});
}

export PreviewView clip_to_bounds(const PinholeCamera &camera, const Bounds3 &bounds)
{
    const double center = camera.to_view(bounds.center()).depth;
    const double radius = bounds.radius();
    // A saved pose must clip identically when reopened, including close-ups inside the scene bounds.
    const auto pose = camera.view();
    const Vec3 offset = pose.position - pose.target;
    const double minimum_near = 1e-5 * std::min(radius, std::hypot(offset.x, offset.y, offset.z));
    const double near_depth = std::max(minimum_near, center - radius);
    return {camera, {near_depth, std::max(center + radius, 2 * minimum_near)}};
}

export [[nodiscard]] double framing_distance(double radius, ImageExtent extent, double fov)
{
    const double half_angle =
        std::atan(std::tan(fov / 2) * std::min(1.0, static_cast<double>(extent.width) / extent.height));
    return 1.05 * radius / std::sin(half_angle);
}

// Frame the subject, but include all scene geometry in the camera's depth range.
export [[nodiscard]] PreviewView frame_bounds(Bounds3 bounds, Bounds3 subject, ImageExtent extent, double fov)
{
    const auto center = subject.center();
    const double distance = framing_distance(subject.radius(), extent, fov);
    constexpr CameraSettings defaults;
    const Vec3 direction = unit_vector(defaults.position - defaults.target, "Invalid default camera direction");
    const PinholeCamera camera{{center + direction * distance, center, defaults.up, fov}, extent};
    return clip_to_bounds(camera, bounds);
}

export [[nodiscard]] PreviewView frame_scene(const GltfScene &scene, ImageExtent extent,
                                             std::optional<Bounds3> subject = {},
                                             double fov = CameraSettings{}.vertical_fov_degrees *
                                                          (std::numbers::pi / 180))
{
    const auto bounds = scene.bounds();
    return frame_bounds(bounds, subject.value_or(bounds), extent, fov);
}

export struct DiagnosticHit
{
    SurfacePoint surface;
    double view_depth;
    bool back_face;
};
export struct DiagnosticRefraction
{
    double world_distance;
    ImagePoint offset; // Projected displacement in output pixels.
};

export struct DiagnosticSurface
{
    DiagnosticHit hit;
    std::size_t material_index;
    SurfaceMaterial material;
    Vec3 ambient;
    std::optional<Vec3> shading_normal{};
    std::optional<double> metal_fuzz{};
    std::optional<Vec3> transmitted{}; // Tinted light from behind this surface, before alpha coverage.
    std::optional<DiagnosticRefraction> refraction{};
};

export struct SampleDiagnostic
{
    ImagePoint position; // Coordinates in the output image.
    double weight;
    std::optional<DiagnosticSurface> surface{};
    std::vector<DiagnosticLight> lights{};
    LinearColor color{};
    std::optional<Vec3> bounce_radiance{};
    std::optional<Vec3> lens_origin{};
    std::optional<double> time{};
    std::optional<MediumHit> medium{};

    // Selected surface's contribution to the final pixel, including opacity and the sample's share of the mean.
    [[nodiscard]] Vec3 sample_contribution(std::size_t light, std::size_t index) const
    {
        const auto &samples = lights.at(light).samples;
        const auto &sample = samples.at(index);
        return sample.direct * (weight * surface.value().material.base_color.a / static_cast<double>(samples.size()));
    }
};

export struct PixelDiagnostic
{
    PixelCoord pixel;
    std::vector<SampleDiagnostic> samples;
    LinearColor color;
};

export class PathFrame;

// Borrows a static scene. Camera changes and pixel inspections share the prepared shadow data.
export class PreviewRenderer
{
  public:
    explicit PreviewRenderer(const GltfScene &scene, std::optional<PreviewLighting> lighting = {},
                             RenderMode mode = RenderMode::Raster);
    // Copies share immutable shadow data. Relighting one copy leaves in-flight frames and picks intact.
    void set_lighting(std::optional<PreviewLighting> lighting);
    void configure(RenderMode mode, std::optional<PreviewLighting> lighting);
    [[nodiscard]] ColorImage render(const PreviewView &view, std::stop_token stop = {},
                                    std::uint32_t path_batch_size = std::numeric_limits<std::uint32_t>::max()) const;
    [[nodiscard]] PixelDiagnostic diagnose(const PreviewView &view, PixelCoord pixel, std::stop_token stop = {}) const;

  private:
    [[nodiscard]] ColorImage render_sample_grid(const PreviewView &grid, std::stop_token stop,
                                                PixelDiagnostic *report = nullptr, int axis = 1) const;
    friend class PathFrame;
    [[nodiscard]] LinearColor trace_primary(const PreviewView &grid, PixelCoord pixel, std::uint32_t first_sample,
                                            RayRadianceSum &sum, std::stop_token stop,
                                            std::vector<SampleDiagnostic> *records = nullptr, int ssaa = 1) const;
    [[nodiscard]] LinearColor trace_camera_ray(const PreviewView &view, const Ray &ray, std::uint64_t path_key,
                                               const PathSampling &sampling, std::uint32_t first_sample,
                                               RayRadianceSum &sum, std::stop_token stop,
                                               SampleDiagnostic *record) const;
    void diagnose_sample(const PreviewView &grid, PixelCoord sample, std::span<const RasterTriangle> pieces,
                         SampleDiagnostic &report, std::stop_token stop) const;
    [[nodiscard]] LinearColor shade(const RasterHit &hit, PixelCoord pixel, const PreviewView &view, LinearColor behind,
                                    const std::stop_token &stop, SampleDiagnostic *record = nullptr,
                                    const TransmissionBackdrop *backdrop = nullptr) const;
    [[nodiscard]] Vec3 shade_light(std::size_t index, const MetallicRoughnessBrdf &brdf, const MeshInstance &instance,
                                   const Triangle &face, Barycentrics weights, std::uint64_t pixel,
                                   AreaLightPattern pattern, std::stop_token stop, DiagnosticLight *record) const;
    [[nodiscard]] ShadowResult directional_shadow(const DirectionalLighting &light, const DirectionalShadowMap *map,
                                                  const MeshInstance &instance, const Triangle &face,
                                                  Barycentrics weights, bool identify_blocker) const;
    const GltfScene &scene_;
    SurfaceFilter solid_filter_;
    ShadowTransmission shadow_transmission_;
    bool spatial_transmission_;
    std::optional<PreviewLighting> lighting_;
    std::vector<std::shared_ptr<const DirectionalShadowMap>> shadow_maps_;
    std::shared_ptr<const TriangleBvh> blockers_;
    std::optional<PathIntegrator> path_;
};

// Copies share completed samples and can advance independently. Keep the borrowed scene unchanged and alive.
export class PathFrame
{
  public:
    PathFrame(const PreviewRenderer &renderer, const PreviewView &view);
    [[nodiscard]] std::uint32_t completed_samples() const noexcept
    {
        return completed_;
    }
    // Returns the mean of all completed samples. A failed or cancelled batch can be retried.
    [[nodiscard]] ColorImage render_batch(std::uint32_t count, std::stop_token stop = {});

  private:
    PreviewRenderer renderer_;
    PreviewView grid_;
    int ssaa_;
    std::uint32_t completed_{};
    std::shared_ptr<const std::vector<RayRadianceSum>> sums_;
};

export [[nodiscard]] ColorImage render_preview(const GltfScene &scene, const PreviewView &view,
                                               std::optional<PreviewLighting> lighting = std::nullopt,
                                               std::stop_token stop = {})
{
    return PreviewRenderer{scene, std::move(lighting)}.render(view, stop);
}
export [[nodiscard]] PixelDiagnostic diagnose_pixel(const GltfScene &scene, const PreviewView &view, PixelCoord pixel,
                                                    std::optional<PreviewLighting> lighting = std::nullopt,
                                                    std::stop_token stop = {})
{
    return PreviewRenderer{scene, std::move(lighting)}.diagnose(view, pixel, stop);
}

export struct ScenePreview
{
    GltfScene scene;
    PreviewView view;
    Bounds3 bounds;
    Bounds3 subject;
};

void add_final_scene_geometry(GltfScene &scene, std::uint64_t scene_seed);

export [[nodiscard]] GltfScene load_render_scene(const RenderRequest &request, bool retain_animation)
{
    auto scene = request.asset.empty()
                     ? std::expected<GltfScene, std::string>{GltfScene::empty_scene()}
                     : GltfScene::load(request.asset, GltfContent::Materials, request.animation, retain_animation);
    if (!scene)
    {
        throw std::runtime_error(scene.error());
    }
    for (const auto &entry : request.path_materials)
    {
        scene->set_path_material(entry.material, entry.type, entry.ior, entry.fuzz);
    }
    for (const auto node : request.sampling_targets)
    {
        scene->mark_sampling_target(node);
    }
    if (request.final_scene_seed)
    {
        add_final_scene_geometry(*scene, *request.final_scene_seed);
    }
    scene->add_spheres(request.spheres);
    scene->environment = request.environment;
    scene->media = request.media;
    return std::move(*scene);
}

export [[nodiscard]] ScenePreview prepare_preview(GltfScene scene, const RenderRequest &request)
{
    const auto subject = scene.bounds();
    auto bounds = subject;
    if (request.ground)
    {
        add_preview_ground(scene, subject);
        bounds = scene.bounds();
    }
    auto view = request.camera ? clip_to_bounds(*request.camera, bounds)
                               : frame_bounds(bounds, subject, request.extent, request.vertical_fov_radians);
    view.ssaa = request.ssaa;
    view.path_sampling = request.path_sampling;
    view.lens = request.lens;
    view.shutter = request.shutter;
    return {std::move(scene), view, bounds, subject};
}

export [[nodiscard]] ScenePreview load_preview(const RenderRequest &request)
{
    return prepare_preview(load_render_scene(request, false), request);
}

export [[nodiscard]] ColorImage render_scene(const RenderRequest &request)
{
    const auto preview = load_preview(request);
    return PreviewRenderer{preview.scene, request.lighting, request.mode}.render(preview.view);
}

export [[nodiscard]] PixelDiagnostic diagnose_pixel(const RenderRequest &request, PixelCoord pixel)
{
    const auto preview = load_preview(request);
    return PreviewRenderer{preview.scene, request.lighting, request.mode}.diagnose(preview.view, pixel);
}
} // namespace formlight
