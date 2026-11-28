export module formlight.gltf;

import std;
export import formlight.mesh_instance;
export import formlight.sphere;
export import formlight.texture;
export import formlight.material;
import formlight.specular;
import formlight.lighting;
import formlight.perlin;
import formlight.scene_config;

namespace formlight
{
export enum class GltfContent
{
    Geometry,
    Materials
};

export struct UvTransform
{
    TexCoord u_axis{1, 0}, v_axis{0, 1}, offset{};

    [[nodiscard]] TexCoord vector(TexCoord uv) const noexcept
    {
        return {u_axis.u * uv.u + v_axis.u * uv.v, u_axis.v * uv.u + v_axis.v * uv.v};
    }

    [[nodiscard]] TexCoord point(TexCoord uv) const noexcept
    {
        const auto rotated_scaled = vector(uv);
        return {rotated_scaled.u + offset.u, rotated_scaled.v + offset.v};
    }
};

struct TextureBinding
{
    std::size_t image;
    TextureSampler sampler;
    std::size_t texcoord_set{};
    std::optional<UvTransform> transform{};
};

export enum class AlphaMode
{
    Opaque,
    Mask,
    Blend
};

export struct VolumeRay
{
    Vec3 offset{};
    double world_distance{};
};

// Trace one baked thickness from the air-facing interface, preserving the world-space Snell direction.
export [[nodiscard]] VolumeRay volume_ray(const SurfaceMaterial &material, const AffineTransform &transform,
                                          Vec3 to_eye, Vec3 normal);

export struct PathMaterialOverride
{
    PathSurface type{PathSurface::Diffuse};
    double ior{1.5};
    double fuzz{};
};

export struct GltfMaterial
{
    LinearColor base_color_factor{1, 1, 1, 1};
    double metallic_factor{1}, roughness_factor{1};
    std::optional<TextureBinding> base_color_texture{};
    std::optional<TextureBinding> metallic_roughness_texture{};
    std::optional<TextureBinding> normal_texture{};
    double normal_scale{1};
    std::optional<TextureBinding> occlusion_texture{};
    double occlusion_strength{1};
    double transmission_factor{};
    std::optional<TextureBinding> transmission_texture{};
    DiffuseTransmission diffuse_transmission{};
    std::optional<TextureBinding> diffuse_transmission_texture{}, diffuse_transmission_color_texture{};
    double ior{1.5};
    MaterialVolume volume{};
    std::optional<TextureBinding> thickness_texture{};
    LinearColor emission_multiplier{};
    std::optional<TextureBinding> emissive_texture{};
    AlphaMode alpha_mode{AlphaMode::Opaque};
    float alpha_cutoff{0.5f};
    bool double_sided{};
    PathMaterialOverride path{};
    std::optional<std::size_t> marble_texture{};
    std::optional<std::size_t> checker_texture{};

    [[nodiscard]] bool renders_back_faces() const noexcept
    {
        // A baked volume accounts for travel through its closed mesh at the entry face.
        return double_sided && volume.thickness == 0;
    }
};

export struct GltfPointLight
{
    std::uint32_t node;
    std::string name;
    PointLight light;
};

// Instances borrow the local mesh storage owned by this scene.
export class GltfScene
{
  public:
    Vec3 environment{}; // Constant incident radiance for path rays that leave the scene.
    bool requires_preview_optics{};
    bool requires_punctual_lights{};
    std::vector<HomogeneousMedium> media{};
    // Pose snapshots share immutable triangle buffers and texture mip chains.
    GltfScene(const GltfScene &) = default;
    GltfScene(GltfScene &&) noexcept = default;
    GltfScene &operator=(GltfScene &&) noexcept = default;
    [[nodiscard]] static GltfScene empty_scene();

    [[nodiscard]] static std::expected<GltfScene, std::string> load(const std::filesystem::path &path,
                                                                    GltfContent content,
                                                                    std::optional<AnimationSettings> animation = {},
                                                                    bool retain_animation = false);
    [[nodiscard]] std::optional<double> animation_duration() const;
    [[nodiscard]] const std::string &animation_error() const
    {
        return animation_error_;
    }
    [[nodiscard]] GltfScene sampled_pose(double time) const;
    // Shared by poses of this clip. A generated preview floor is fitted separately to each pose.
    [[nodiscard]] std::shared_ptr<const std::set<InstanceId>> stationary_meshes() const;
    void check_output_path(const std::filesystem::path &path) const;
    [[nodiscard]] SurfaceMaterial surface_material(const Triangle &face, Barycentrics weights,
                                                   WeightGradients gradients = {},
                                                   bool use_diffuse_transmission = true) const;
    [[nodiscard]] Vec3 shading_normal(const MeshInstance &instance, const Triangle &face, Barycentrics weights,
                                      WeightGradients gradients, bool back_face) const;
    [[nodiscard]] const GltfMaterial &material(const Triangle &face) const
    {
        return material(face.material_index);
    }
    [[nodiscard]] const GltfMaterial &material(std::size_t slot) const
    {
        return materials_.at(slot).value();
    }
    [[nodiscard]] SurfaceMaterial surface_material(const SphereInstance &sphere, Vec3 outward_normal) const;
    void add_spheres(std::span<const SphereSettings> spheres);
    void add_diffuse_spheres(const std::vector<Sphere> &shapes, Vec3 albedo);
    [[nodiscard]] std::span<const SphereInstance> spheres() const & noexcept
    {
        return spheres_;
    }
    [[nodiscard]] Bounds3 bounds() const;
    // Depth and shadow passes accept opaque and covered mask samples. The filter borrows the scene.
    [[nodiscard]] SurfaceFilter solid_filter() const &;
    SurfaceFilter solid_filter() const && = delete;
    [[nodiscard]] ShadowTransmission shadow_transmission() const &;
    ShadowTransmission shadow_transmission() const && = delete;
    [[nodiscard]] bool needs_transmission_backdrop() const;
    [[nodiscard]] FaceCulling face_culling(CullFace single_sided) const &;
    FaceCulling face_culling(CullFace) const && = delete;
    // Procedural meshes such as the preview floor are opaque and visible from either side.
    void add_solid_mesh(std::vector<Triangle> mesh, LinearColor color,
                        std::vector<AffineTransform> transforms = {AffineTransform{}});
    void add_emissive_quad(Vec3 origin, Vec3 u, Vec3 v, LinearColor emission);
    void set_path_material(std::size_t gltf_index, PathSurface type, double ior, double fuzz = 0);
    void mark_sampling_target(std::uint32_t node_index);
    [[nodiscard]] const MeshInstance &instance(InstanceId id) const &
    {
        return instances_.at(node_instance_slots_.at(std::to_underlying(id)).value());
    }
    const MeshInstance &instance(InstanceId id) const && = delete;
    [[nodiscard]] std::size_t mesh_count() const noexcept
    {
        return meshes_.size();
    }
    [[nodiscard]] std::span<const MeshInstance> instances() const & noexcept
    {
        return instances_;
    }
    std::span<const MeshInstance> instances() const && = delete;
    [[nodiscard]] std::span<const GltfPointLight> point_lights() const & noexcept
    {
        return point_lights_;
    }
    std::span<const GltfPointLight> point_lights() const && = delete;

  private:
    struct Animation;
    std::shared_ptr<const Animation> animation_;
    std::string animation_error_;
    GltfScene() = default;
    void add_mesh(std::vector<Triangle> mesh, GltfMaterial material, std::vector<AffineTransform> transforms);
    void reserve_sphere_instances(std::size_t count);
    void append_sphere_instance(const Sphere &shape, std::size_t material_index, bool sampling_target);
    std::vector<std::filesystem::path> source_files_;
    [[nodiscard]] LinearColor sample(const TextureBinding &binding, const Triangle &face, Barycentrics weights,
                                     WeightGradients gradients) const;
    [[nodiscard]] LinearColor sample_base_color(const GltfMaterial &material, const Triangle &face,
                                                Barycentrics weights, WeightGradients gradients) const;
    std::vector<std::shared_ptr<const std::vector<Triangle>>> meshes_;
    std::vector<SphereInstance> spheres_;
    std::vector<MeshInstance> instances_;
    std::vector<GltfPointLight> point_lights_;
    std::vector<std::optional<std::size_t>> node_instance_slots_;
    std::vector<std::shared_ptr<const TextureImage>> images_;
    std::vector<MarbleTexture> marble_textures_;
    std::vector<CheckerTexture> checker_textures_;
    std::map<std::filesystem::path, std::size_t> sphere_image_slots_;
    std::vector<std::optional<GltfMaterial>> materials_;
};
} // namespace formlight
