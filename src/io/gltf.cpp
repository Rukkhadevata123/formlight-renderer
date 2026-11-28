module;

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

module formlight.gltf;

import std;
import formlight.image_codec;
import formlight.gltf_resources;
import formlight.gltf_animation;
import formlight.gltf_mesh;
import formlight.gltf_texture_transform;

namespace formlight
{
namespace
{
using namespace gltf_detail;

void check(fastgltf::Error error)
{
    if (error != fastgltf::Error::None)
    {
        throw std::runtime_error(std::string{fastgltf::getErrorMessage(error)});
    }
}

AffineTransform instance_transform(const fastgltf::math::nmat4x4 &world)
{
    const auto column = [&](std::size_t i) -> Vec3 { return {world[i][0], world[i][1], world[i][2]}; };
    return {Basis3{column(0), column(1), column(2)}, column(3)};
}

GltfPointLight read_point_light(const fastgltf::Light &light, std::size_t node_index, const fastgltf::Node &node,
                                const fastgltf::math::nmat4x4 &world)
{
    if (!std::in_range<std::uint32_t>(node_index))
    {
        throw std::runtime_error("Point light node index is not representable");
    }
    const auto &p = world[3];
    const auto &color = light.color;
    if (std::max({color[0], color[1], color[2]}) > 1)
    {
        throw std::runtime_error(std::format("glTF point light at node {}: color must be in [0, 1]", node_index));
    }
    const double range = light.range ? static_cast<double>(*light.range) : std::numeric_limits<double>::infinity();
    return {static_cast<std::uint32_t>(node_index), node.name.empty() ? light.name : node.name,
            PointLight{{p[0], p[1], p[2]}, {color[0], color[1], color[2]}, light.intensity, {0, 0, 1}, range}};
}

ColorImage decode_external_image(const Path &path, std::span<const std::byte> bytes, RgbEncoding encoding)
{
    try
    {
        return decode_image(bytes, encoding);
    }
    catch (const std::runtime_error &error)
    {
        throw std::runtime_error(std::format("{}: {}", path_text(path), error.what()));
    }
}

ColorImage read_image(ModelResources &resources, std::size_t index, RgbEncoding encoding)
{
    const auto &asset = resources.asset;
    const auto &source = asset.images.at(index).data;
    if (const auto *reference = std::get_if<fastgltf::sources::BufferView>(&source))
    {
        const auto &view = asset.bufferViews.at(reference->bufferViewIndex);
        const auto bytes = resources.buffer_bytes(view.bufferIndex);
        if (view.byteOffset > bytes.size() || view.byteLength > bytes.size() - view.byteOffset)
        {
            throw std::runtime_error("Image buffer view exceeds its buffer");
        }
        return decode_image(bytes.subspan(view.byteOffset, view.byteLength), encoding);
    }
    if (const auto *uri = std::get_if<fastgltf::sources::URI>(&source))
    {
        const auto path = resources.require_path(*uri);
        return decode_external_image(path, resources.read(path), encoding);
    }
    return decode_image(loaded_bytes(source), encoding);
}

WrapMode wrap_mode(fastgltf::Wrap wrap)
{
    switch (wrap)
    {
    case fastgltf::Wrap::Repeat:
        return WrapMode::Repeat;
    case fastgltf::Wrap::MirroredRepeat:
        return WrapMode::MirroredRepeat;
    case fastgltf::Wrap::ClampToEdge:
        return WrapMode::ClampToEdge;
    default:
        throw std::runtime_error("Invalid glTF texture wrap mode");
    }
}

TextureSampler read_sampler(const fastgltf::Sampler &source)
{
    using enum fastgltf::Filter;
    const auto u = wrap_mode(source.wrapS), v = wrap_mode(source.wrapT);
    const auto mag = source.magFilter == Nearest ? TexelFilter::Nearest : TexelFilter::Linear;
    switch (source.minFilter.value_or(Linear))
    {
    case Nearest:
        return {u, v, mag, TexelFilter::Nearest};
    case Linear:
        return {u, v, mag, TexelFilter::Linear};
    case NearestMipMapNearest:
        return {u, v, mag, TexelFilter::Nearest, MipFilter::Nearest};
    case LinearMipMapNearest:
        return {u, v, mag, TexelFilter::Linear, MipFilter::Nearest};
    case NearestMipMapLinear:
        return {u, v, mag, TexelFilter::Nearest, MipFilter::Linear};
    case LinearMipMapLinear:
        return {u, v, mag, TexelFilter::Linear, MipFilter::Linear};
    }
    throw std::runtime_error("Invalid glTF minification filter");
}

struct TextureLoader
{
    ModelResources &resources;
    std::vector<TextureImage> &images;
    std::map<std::pair<std::size_t, TextureUsage>, std::size_t> image_slots{};

    TextureBinding bind(const fastgltf::TextureInfo &info, TextureUsage usage);
};

TextureBinding TextureLoader::bind(const fastgltf::TextureInfo &info, TextureUsage usage)
{
    const auto &asset = resources.asset;
    const auto &texture = asset.textures.at(info.textureIndex);
    const auto image = texture.imageIndex.value();
    const auto [slot, inserted] = image_slots.try_emplace(std::pair{image, usage}, images.size());
    if (inserted)
    {
        const auto encoding = usage == TextureUsage::Color ? RgbEncoding::Srgb : RgbEncoding::Linear;
        images.emplace_back(read_image(resources, image, encoding), usage);
    }
    TextureSampler sampler;
    if (texture.samplerIndex)
    {
        sampler = read_sampler(asset.samplers.at(*texture.samplerIndex));
    }
    if (sampler.mip != MipFilter::None)
    {
        images[slot->second].generate_mipmaps();
    }
    return {slot->second, sampler, texcoord_set(info), read_uv_transform(info)};
}

GltfMaterial read_material(const fastgltf::Material &material, TextureLoader &textures)
{
    const auto &pbr = material.pbrData;
    const auto &f = pbr.baseColorFactor;
    const auto &e = material.emissiveFactor;
    if (!(pbr.metallicFactor >= 0 && pbr.metallicFactor <= 1 && pbr.roughnessFactor >= 0 && pbr.roughnessFactor <= 1))
    {
        throw std::runtime_error("metallicFactor and roughnessFactor must be in [0, 1]");
    }
    if (!std::isfinite(material.emissiveStrength) || material.emissiveStrength < 0)
    {
        throw std::runtime_error("emissiveStrength must be finite and nonnegative");
    }
    GltfMaterial result{.base_color_factor = {f[0], f[1], f[2], f[3]},
                        .metallic_factor = pbr.metallicFactor,
                        .roughness_factor = pbr.roughnessFactor,
                        .emission_multiplier = scale_rgb({e[0], e[1], e[2]}, material.emissiveStrength),
                        .double_sided = material.doubleSided};
    if (material.alphaMode == fastgltf::AlphaMode::Mask)
    {
        result.alpha_mode = AlphaMode::Mask;
        result.alpha_cutoff = material.alphaCutoff;
    }
    else if (material.alphaMode == fastgltf::AlphaMode::Blend)
    {
        result.alpha_mode = AlphaMode::Blend;
    }
    if (const auto &info = pbr.baseColorTexture)
    {
        result.base_color_texture = textures.bind(*info, TextureUsage::Color);
    }
    if (const auto &info = pbr.metallicRoughnessTexture)
    {
        result.metallic_roughness_texture = textures.bind(*info, TextureUsage::Data);
    }
    if (const auto &info = material.normalTexture)
    {
        if (!std::isfinite(info->scale))
        {
            throw std::runtime_error("normalTexture.scale must be finite");
        }
        result.normal_texture = textures.bind(*info, TextureUsage::Normal);
        result.normal_scale = info->scale;
    }
    if (const auto &info = material.occlusionTexture)
    {
        if (!(info->strength >= 0 && info->strength <= 1))
        {
            throw std::runtime_error("occlusionTexture.strength must be in [0, 1]");
        }
        result.occlusion_texture = textures.bind(*info, TextureUsage::Data);
        result.occlusion_strength = info->strength;
    }
    if (const auto &transmission = material.transmission)
    {
        const auto factor = transmission->transmissionFactor;
        if (!(factor >= 0 && factor <= 1))
        {
            throw std::runtime_error("transmissionFactor must be in [0, 1]");
        }
        result.transmission_factor = factor;
        if (const auto &info = transmission->transmissionTexture)
        {
            result.transmission_texture = textures.bind(*info, TextureUsage::Data);
        }
    }
    if (const auto &diffuse = material.diffuseTransmission)
    {
        const auto &c = diffuse->diffuseTransmissionColorFactor;
        if (!std::ranges::all_of(std::array{diffuse->diffuseTransmissionFactor, c[0], c[1], c[2]},
                                 [](auto value) { return value >= 0 && value <= 1; }))
        {
            throw std::runtime_error("Diffuse transmission factor and color must be in [0, 1]");
        }
        result.diffuse_transmission = {diffuse->diffuseTransmissionFactor, {c[0], c[1], c[2]}};
        if (const auto &info = diffuse->diffuseTransmissionTexture)
        {
            result.diffuse_transmission_texture = textures.bind(*info, TextureUsage::Data);
        }
        if (const auto &info = diffuse->diffuseTransmissionColorTexture)
        {
            result.diffuse_transmission_color_texture = textures.bind(*info, TextureUsage::Color);
        }
    }
    if (!(std::isfinite(material.ior) && (material.ior == 0 || material.ior >= 1)))
    {
        throw std::runtime_error("ior must be zero or at least 1");
    }
    result.ior = material.ior;
    if (const auto &volume = material.volume)
    {
        const auto &c = volume->attenuationColor;
        if (!(std::isfinite(volume->thicknessFactor) && volume->thicknessFactor >= 0 &&
              volume->attenuationDistance > 0 &&
              std::ranges::all_of(std::array{c[0], c[1], c[2]},
                                  [](auto channel) { return channel >= 0 && channel <= 1; })))
        {
            throw std::runtime_error("Invalid glTF volume thickness or attenuation");
        }
        result.volume = {volume->thicknessFactor, volume->attenuationDistance, {c[0], c[1], c[2]}};
        if (const auto &info = volume->thicknessTexture)
        {
            result.thickness_texture = textures.bind(*info, TextureUsage::Data);
        }
    }
    if (const auto &info = material.emissiveTexture)
    {
        result.emissive_texture = textures.bind(*info, TextureUsage::Color);
    }
    return result;
}

std::vector<std::optional<GltfMaterial>> read_materials(
    ModelResources &resources, std::span<const std::shared_ptr<const std::vector<Triangle>>> meshes,
    std::vector<TextureImage> &images)
{
    const auto &asset = resources.asset;
    TextureLoader textures{resources, images};
    std::vector<std::optional<GltfMaterial>> materials(1 + asset.materials.size());
    materials[0] = GltfMaterial{};
    for (const auto &mesh : meshes)
    {
        for (const auto &face : *mesh)
        {
            auto &slot = materials.at(face.material_index);
            if (!slot)
            {
                slot = read_material(asset.materials.at(face.material_index - 1), textures);
            }
        }
    }
    return materials;
}
} // namespace

struct GltfScene::Animation
{
    NodeAnimation clip;
    struct Node
    {
        std::size_t index;
        std::optional<std::size_t> parent;
    };
    std::vector<Node> hierarchy;
    std::set<InstanceId> stationary_meshes;
};

std::optional<double> GltfScene::animation_duration() const
{
    return animation_ ? std::optional{animation_->clip.duration} : std::nullopt;
}

std::shared_ptr<const std::set<InstanceId>> GltfScene::stationary_meshes() const
{
    if (!animation_)
    {
        return {};
    }
    return {animation_, &animation_->stationary_meshes};
}

GltfScene GltfScene::sampled_pose(double time) const
{
    if (!animation_)
    {
        throw std::logic_error("No retained animation clip");
    }
    auto world = animation_->clip.local_matrices(time);
    GltfScene pose{*this};
    for (const auto &[index, parent] : animation_->hierarchy)
    {
        if (parent)
        {
            world[index] = world[*parent] * world[index];
        }
        if (const auto slot = node_instance_slots_[index])
        {
            pose.instances_[*slot].transform = instance_transform(world[index]);
        }
    }
    for (auto &entry : pose.point_lights_)
    {
        const auto &p = world[entry.node][3];
        entry.light.set_position({p[0], p[1], p[2]});
    }
    return pose;
}

std::expected<GltfScene, std::string> GltfScene::load(const std::filesystem::path &path, GltfContent content,
                                                      std::optional<AnimationSettings> animation, bool retain_animation)
{
    try
    {
        auto file = fastgltf::GltfDataBuffer::FromPath(path);
        if (file.error() != fastgltf::Error::None)
        {
            throw std::runtime_error("Could not open or read glTF model");
        }
        fastgltf::Parser parser{
            fastgltf::Extensions::KHR_materials_emissive_strength | fastgltf::Extensions::KHR_materials_transmission |
            fastgltf::Extensions::KHR_materials_volume | fastgltf::Extensions::KHR_materials_ior |
            fastgltf::Extensions::KHR_texture_transform | fastgltf::Extensions::KHR_lights_punctual |
            fastgltf::Extensions::KHR_materials_diffuse_transmission};
        const auto model = std::filesystem::absolute(path);
        auto parsed = parser.loadGltf(file.get(), model.parent_path(), fastgltf::Options::GenerateMeshIndices);
        check(parsed.error());
        auto &asset = parsed.get();
        check(fastgltf::validate(asset));
        ModelResources resources{asset, model.parent_path()};
        const auto scene_index = asset.defaultScene.value_or(0);
        if (scene_index >= asset.scenes.size())
        {
            throw std::runtime_error("glTF model has no valid scene to load");
        }
        const auto &scene = asset.scenes[scene_index];

        std::shared_ptr<Animation> retained;
        std::vector<fastgltf::math::nmat4x4> locals;
        GltfScene result;
        if (animation || (retain_animation && !asset.animations.empty()))
        {
            try
            {
                retained = std::make_shared<Animation>(
                    Animation{NodeAnimation{resources, animation.value_or(AnimationSettings{}).clip}, {}, {}});
                if (animation)
                {
                    locals = retained->clip.local_matrices(animation->time);
                }
            }
            catch (const std::runtime_error &error)
            {
                if (animation)
                {
                    throw;
                }
                // A clip outside the supported subset can still be opened in its authored rest pose.
                result.animation_error_ = error.what();
            }
        }
        struct PendingNode
        {
            std::size_t index;
            fastgltf::math::nmat4x4 parent;
            std::optional<std::size_t> parent_index;
        };
        std::vector<PendingNode> pending;
        for (const auto root : scene.nodeIndices | std::views::reverse)
        {
            pending.push_back({root, fastgltf::math::nmat4x4{}, {}});
        }
        result.requires_punctual_lights =
            std::ranges::contains(asset.extensionsRequired, fastgltf::extensions::KHR_lights_punctual);
        result.requires_preview_optics =
            std::ranges::any_of(asset.extensionsRequired,
                                [](const auto &name)
                                {
                                    return name == fastgltf::extensions::KHR_materials_transmission ||
                                           name == fastgltf::extensions::KHR_materials_volume ||
                                           name == fastgltf::extensions::KHR_materials_ior ||
                                           name == fastgltf::extensions::KHR_materials_diffuse_transmission;
                                });
        result.source_files_.push_back(model);
        // Protect referenced files even when only another scene or material in this asset uses them.
        const auto remember_files = [&](const auto &entries)
        {
            for (const auto &entry : entries)
            {
                if (const auto *uri = std::get_if<fastgltf::sources::URI>(&entry.data))
                {
                    if (auto file_path = resources.local_path(*uri); !file_path.empty())
                    {
                        result.source_files_.push_back(std::move(file_path));
                    }
                }
            }
        };
        remember_files(asset.buffers);
        remember_files(asset.images);

        result.node_instance_slots_.resize(asset.nodes.size());
        std::vector<std::optional<std::size_t>> mesh_slots(asset.meshes.size());
        std::vector<bool> visited(asset.nodes.size());
        while (!pending.empty())
        {
            const auto [index, parent, parent_index] = pending.back();
            pending.pop_back();
            const auto &node = asset.nodes.at(index);
            if (visited[index])
            {
                throw std::runtime_error("Scene node appears more than once in the hierarchy");
            }
            visited[index] = true;
            const auto world = locals.empty() ? fastgltf::getTransformMatrix(node, parent) : parent * locals[index];
            if (retain_animation && retained)
            {
                retained->hierarchy.push_back({index, parent_index});
            }
            if (content == GltfContent::Materials && node.lightIndex)
            {
                const auto &light = asset.lights.at(*node.lightIndex);
                if (light.type == fastgltf::LightType::Point)
                {
                    result.point_lights_.push_back(read_point_light(light, index, node, world));
                }
                else if (result.requires_punctual_lights)
                {
                    throw std::runtime_error(
                        std::format("Required KHR_lights_punctual at node {}: only point lights are supported", index));
                }
            }
            if (node.meshIndex)
            {
                if (node.skinIndex || !std::in_range<std::uint32_t>(index))
                {
                    throw std::runtime_error("Expected a static mesh node with a representable instance ID");
                }
                auto &slot = mesh_slots.at(*node.meshIndex);
                if (!slot)
                {
                    slot = result.meshes_.size();
                    result.meshes_.push_back(
                        std::make_shared<const std::vector<Triangle>>(read_mesh(resources, *node.meshIndex, content)));
                }
                result.node_instance_slots_[index] = result.instances_.size();
                result.instances_.push_back(
                    {InstanceId{static_cast<std::uint32_t>(index)}, *result.meshes_[*slot], instance_transform(world)});
            }
            for (const auto child : node.children | std::views::reverse)
            {
                pending.push_back({child, world, index});
            }
        }
        if (content == GltfContent::Materials)
        {
            std::vector<TextureImage> images;
            result.materials_ = read_materials(resources, result.meshes_, images);
            for (auto &image : images)
            {
                result.images_.push_back(std::make_shared<const TextureImage>(std::move(image)));
            }
        }
        if (retain_animation && retained)
        {
            auto moving = retained->clip.targeted_nodes();
            for (const auto &[node, parent] : retained->hierarchy)
            {
                if (parent && moving[*parent])
                {
                    moving[node] = true;
                }
                if (const auto slot = result.node_instance_slots_[node]; slot && !moving[node])
                {
                    retained->stationary_meshes.insert(result.instances_[*slot].id);
                }
            }
            result.animation_ = std::move(retained);
        }
        return result;
    }
    catch (const std::exception &error)
    {
        return std::unexpected(std::format("{}: {}", path_text(path), error.what()));
    }
}

void GltfScene::check_output_path(const std::filesystem::path &path) const
{
    if (!std::filesystem::exists(path))
    {
        return;
    }
    const auto check_source = [&](const Path &source)
    {
        if (std::filesystem::exists(source) && std::filesystem::equivalent(path, source))
        {
            throw std::invalid_argument(std::format("Output would overwrite a model resource: {}", path_text(source)));
        }
    };
    std::ranges::for_each(source_files_, check_source);
    std::ranges::for_each(sphere_image_slots_ | std::views::keys, check_source);
}

GltfScene GltfScene::empty_scene()
{
    GltfScene result;
    result.materials_.emplace_back(GltfMaterial{});
    return result;
}

void GltfScene::add_spheres(std::span<const SphereSettings> additions)
{
    if (additions.empty())
    {
        return;
    }
    auto slots = sphere_image_slots_;
    std::vector<std::shared_ptr<const TextureImage>> textures;
    std::vector<MarbleTexture> marbles;
    std::vector<CheckerTexture> checkers;
    std::vector<GltfMaterial> materials;
    materials.reserve(additions.size());
    for (const auto &sphere : additions)
    {
        (void)sphere.shape.bounds();
        sphere.validate_textures();
        const auto a = sphere.albedo;
        auto &material = materials.emplace_back(GltfMaterial{
            .base_color_factor = {static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z), 1},
            .metallic_factor = 0,
            .roughness_factor = sphere.type == PathSurface::Diffuse ? 1.0 : 0.0,
            .path = {sphere.type, sphere.ior, sphere.fuzz}});
        if (sphere.checker)
        {
            material.checker_texture = checker_textures_.size() + checkers.size();
            checkers.push_back(*sphere.checker);
        }
        if (sphere.marble)
        {
            material.marble_texture = marble_textures_.size() + marbles.size();
            marbles.push_back({PerlinNoise{sphere.marble->seed}, sphere.marble->scale});
        }
        if (!sphere.albedo_texture.empty())
        {
            const auto path = std::filesystem::absolute(sphere.albedo_texture).lexically_normal();
            const auto [slot, inserted] = slots.try_emplace(path, images_.size() + textures.size());
            if (inserted)
            {
                auto image = decode_external_image(path, read_resource_bytes(path), RgbEncoding::Srgb);
                textures.push_back(std::make_shared<const TextureImage>(std::move(image), TextureUsage::Color));
            }
            material.base_color_texture =
                TextureBinding{slot->second, {.u = WrapMode::Repeat, .v = WrapMode::ClampToEdge}};
        }
    }

    // Publish only after every image was decoded, so a failed batch can be retried on the same scene.
    reserve_sphere_instances(additions.size());
    materials_.reserve(materials_.size() + additions.size());
    images_.reserve(images_.size() + textures.size());
    checker_textures_.reserve(checker_textures_.size() + checkers.size());
    marble_textures_.reserve(marble_textures_.size() + marbles.size());
    images_.append_range(textures | std::views::as_rvalue);
    marble_textures_.append_range(marbles);
    checker_textures_.append_range(checkers);
    sphere_image_slots_.swap(slots);
    for (std::size_t i = 0; i < additions.size(); ++i)
    {
        const auto &sphere = additions[i];
        materials_.emplace_back(materials[i]);
        append_sphere_instance(sphere.shape, materials_.size() - 1, sphere.sampling_target);
    }
}

void GltfScene::add_diffuse_spheres(const std::vector<Sphere> &shapes, Vec3 albedo)
{
    if (shapes.empty())
    {
        return;
    }
    if (!finite_nonnegative_components(albedo) || std::max({albedo.x, albedo.y, albedo.z}) > 1)
    {
        throw std::invalid_argument("Sphere albedo must be in [0, 1]");
    }
    for (const auto &shape : shapes)
    {
        (void)shape.bounds();
    }
    reserve_sphere_instances(shapes.size());
    const auto slot = materials_.size();
    materials_.emplace_back(
        GltfMaterial{.base_color_factor = {static_cast<float>(albedo.x), static_cast<float>(albedo.y),
                                           static_cast<float>(albedo.z), 1},
                     .metallic_factor = 0});
    for (const auto &shape : shapes)
    {
        append_sphere_instance(shape, slot, false);
    }
}

void GltfScene::reserve_sphere_instances(std::size_t count)
{
    if (!std::in_range<std::uint32_t>(node_instance_slots_.size() + count - 1))
    {
        throw std::length_error("Sphere exceeds the instance ID range");
    }
    spheres_.reserve(spheres_.size() + count);
    node_instance_slots_.reserve(node_instance_slots_.size() + count);
}

void GltfScene::append_sphere_instance(const Sphere &shape, std::size_t material_index, bool sampling_target)
{
    const InstanceId id{static_cast<std::uint32_t>(node_instance_slots_.size())};
    spheres_.push_back({id, shape, material_index, sampling_target});
    node_instance_slots_.push_back(std::nullopt);
}

Bounds3 GltfScene::bounds() const
{
    auto bounds = instances_.empty() ? Bounds3::empty() : world_bounds(instances_);
    for (const auto &sphere : spheres_)
    {
        const auto box = sphere.shape.bounds();
        bounds.include(box.low);
        bounds.include(box.high);
    }
    for (const auto &medium : media)
    {
        const auto box = medium.boundary.bounds();
        bounds.include(box.low);
        bounds.include(box.high);
    }
    if (!(bounds.radius() > 0 && std::isfinite(bounds.radius())))
    {
        throw std::invalid_argument("The scene has no finite spatial extent");
    }
    return bounds;
}

void GltfScene::set_path_material(std::size_t gltf_index, PathSurface type, double ior, double fuzz)
{
    // Slot zero belongs to primitives that omit the glTF material.
    if (materials_.empty() || gltf_index >= materials_.size() - 1 || !materials_[gltf_index + 1])
    {
        throw std::invalid_argument(std::format("Path material {} is not used in the loaded scene", gltf_index));
    }
    auto &mat = *materials_[gltf_index + 1];
    mat.path = {type, ior, fuzz};
}

void GltfScene::mark_sampling_target(std::uint32_t node_index)
{
    if (node_index >= node_instance_slots_.size() || !node_instance_slots_[node_index])
    {
        throw std::invalid_argument(std::format("Sampling target node {} has no mesh in the active scene", node_index));
    }
    instances_[*node_instance_slots_[node_index]].sampling_target = true;
}

void GltfScene::add_solid_mesh(std::vector<Triangle> mesh, LinearColor color, std::vector<AffineTransform> transforms)
{
    add_mesh(std::move(mesh), {.base_color_factor = color, .metallic_factor = 0, .double_sided = true},
             std::move(transforms));
}

void GltfScene::add_emissive_quad(Vec3 origin, Vec3 u, Vec3 v, LinearColor emission)
{
    const TriangleVertex a{origin}, b{origin + u}, c{origin + u + v}, d{origin + v};
    add_mesh({Triangle{.vertices = {a, b, c}}, Triangle{.vertices = {a, c, d}}},
             {.base_color_factor = {0, 0, 0, 1}, .metallic_factor = 0, .emission_multiplier = emission},
             {AffineTransform{}});
}

void GltfScene::add_mesh(std::vector<Triangle> mesh, GltfMaterial material, std::vector<AffineTransform> transforms)
{
    if (materials_.empty() || mesh.empty() || transforms.empty())
    {
        throw std::invalid_argument(
            "Adding a solid mesh requires triangles, instance transforms and a scene with materials");
    }
    if (!std::in_range<std::uint32_t>(node_instance_slots_.size() + transforms.size() - 1) ||
        !std::in_range<std::uint32_t>(mesh.size() - 1))
    {
        throw std::length_error("Mesh exceeds the instance or primitive ID range");
    }
    for (std::size_t i = 0; i < mesh.size(); ++i)
    {
        mesh[i].id = PrimitiveId{static_cast<std::uint32_t>(i)};
        mesh[i].material_index = materials_.size();
    }
    // Reserve all storage before publishing the mesh and its instances.
    materials_.reserve(materials_.size() + 1);
    meshes_.reserve(meshes_.size() + 1);
    node_instance_slots_.reserve(node_instance_slots_.size() + transforms.size());
    instances_.reserve(instances_.size() + transforms.size());
    auto buffer = std::make_shared<const std::vector<Triangle>>(std::move(mesh));
    materials_.emplace_back(material);
    meshes_.push_back(std::move(buffer));
    for (const auto &transform : transforms)
    {
        const InstanceId id{static_cast<std::uint32_t>(node_instance_slots_.size())};
        node_instance_slots_.push_back(instances_.size());
        instances_.push_back({id, *meshes_.back(), transform});
    }
}

LinearColor GltfScene::sample(const TextureBinding &binding, const Triangle &face, Barycentrics weights,
                              WeightGradients gradients) const
{
    const auto set = binding.texcoord_set;
    auto uv = face.uv_at(weights, set);
    auto footprint = face.uv_gradients(gradients, set);
    if (const auto &transform = binding.transform)
    {
        uv = transform->point(uv);
        footprint = {transform->vector(footprint.dx), transform->vector(footprint.dy)};
    }
    return images_[binding.image]->sample(uv, binding.sampler, footprint);
}

LinearColor GltfScene::sample_base_color(const GltfMaterial &material, const Triangle &face, Barycentrics weights,
                                         WeightGradients gradients) const
{
    const auto vertex = face.color_at(weights);
    const auto &factor = material.base_color_factor;
    LinearColor color{factor.r * vertex.r, factor.g * vertex.g, factor.b * vertex.b, factor.a * vertex.a};
    if (const auto &binding = material.base_color_texture)
    {
        const auto texel = sample(*binding, face, weights, gradients);
        color = {color.r * texel.r, color.g * texel.g, color.b * texel.b, color.a * texel.a};
    }
    return color;
}

SurfaceMaterial GltfScene::surface_material(const SphereInstance &sphere, Vec3 outward_normal) const
{
    const auto &mat = material(sphere.material_index);
    auto color = mat.base_color_factor;
    if (const auto &binding = mat.base_color_texture)
    {
        const auto texel = images_[binding->image]->sample(sphere_uv(outward_normal), binding->sampler);
        color.r *= texel.r;
        color.g *= texel.g;
        color.b *= texel.b;
    }
    // Both solid textures use the reference pose, so their patterns travel with a moving sphere.
    const Vec3 point = sphere.shape.center + outward_normal * sphere.shape.radius;
    if (mat.marble_texture)
    {
        color = scale_rgb(color, marble_textures_[*mat.marble_texture].sample(point));
    }
    if (mat.checker_texture)
    {
        const Vec3 tint = checker_textures_[*mat.checker_texture].sample(point);
        color.r *= static_cast<float>(tint.x);
        color.g *= static_cast<float>(tint.y);
        color.b *= static_cast<float>(tint.z);
    }
    return {color, {}, mat.metallic_factor, mat.roughness_factor};
}

SurfaceMaterial GltfScene::surface_material(const Triangle &face, Barycentrics weights, WeightGradients gradients,
                                            bool use_diffuse_transmission) const
{
    const auto &mat = material(face);
    auto color = sample_base_color(mat, face, weights, gradients);
    // A transmissive MASK layer is shaded after the depth-writing pass, including at its holes.
    if (mat.alpha_mode == AlphaMode::Mask)
    {
        color.a = color.a >= mat.alpha_cutoff ? 1.0f : 0.0f;
    }
    else
    {
        color.a = mat.alpha_mode == AlphaMode::Blend ? std::clamp(color.a, 0.0f, 1.0f) : 1.0f;
    }
    auto emission = mat.emission_multiplier;
    if (color.a > 0 && mat.emissive_texture)
    {
        const auto texel = sample(*mat.emissive_texture, face, weights, gradients);
        emission = {emission.r * texel.r, emission.g * texel.g, emission.b * texel.b};
    }
    double metallic = mat.metallic_factor;
    double roughness = mat.roughness_factor;
    if (const auto &binding = mat.metallic_roughness_texture)
    {
        const auto texel = sample(*binding, face, weights, gradients);
        metallic *= texel.b;
        roughness *= texel.g;
    }
    double occlusion = 1;
    if (const auto &binding = mat.occlusion_texture)
    {
        const auto texel = sample(*binding, face, weights, gradients);
        occlusion = std::lerp(1.0, static_cast<double>(texel.r), mat.occlusion_strength);
    }
    double transmission = mat.transmission_factor;
    if (const auto &binding = mat.transmission_texture)
    {
        transmission *= sample(*binding, face, weights, gradients).r;
    }
    auto volume = mat.volume;
    if (const auto &binding = mat.thickness_texture)
    {
        volume.thickness *= sample(*binding, face, weights, gradients).g;
    }
    DiffuseTransmission diffuse;
    if (use_diffuse_transmission && mat.diffuse_transmission.factor > 0)
    {
        diffuse = mat.diffuse_transmission;
        if (const auto &binding = mat.diffuse_transmission_texture)
        {
            diffuse.factor *= sample(*binding, face, weights, gradients).a;
        }
        if (const auto &binding = mat.diffuse_transmission_color_texture)
        {
            const auto texel = sample(*binding, face, weights, gradients);
            diffuse.color = component_product(diffuse.color, {texel.r, texel.g, texel.b});
        }
    }
    return {color, emission, metallic, roughness, occlusion, transmission, mat.ior, volume, diffuse};
}

VolumeRay volume_ray(const SurfaceMaterial &material, const AffineTransform &transform, Vec3 to_eye, Vec3 normal)
{
    if (material.volume.thickness == 0 || material.ior == 0)
    {
        return {};
    }
    const double eta = 1 / material.ior;
    const double cosine = std::clamp(dot(normal, to_eye), 0.0, 1.0);
    const double refracted_cosine = std::sqrt(1 - eta * eta * (1 - cosine * cosine));
    const Vec3 direction = (normal * cosine - to_eye) * eta - normal * refracted_cosine;
    const double distance = transform.world_length_along(direction, material.volume.thickness);
    return {direction * distance, distance};
}

Vec3 GltfScene::shading_normal(const MeshInstance &instance, const Triangle &face, Barycentrics weights,
                               WeightGradients gradients, bool back_face) const
{
    const auto n = instance.transform.to_world_normal(face.normal_at(weights));
    const double side = back_face ? -1 : 1;
    const auto &mat = material(face);
    if (!mat.normal_texture)
    {
        return n * side;
    }

    const auto &[a, b, c] = face.vertices;
    const auto tangent =
        instance.transform.to_world_vector(a.tangent * weights.a + b.tangent * weights.b + c.tangent * weights.c);
    const auto orthogonal = tangent - n * dot(n, tangent);
    const double length = std::hypot(orthogonal.x, orthogonal.y, orthogonal.z);
    if (!(length > 0))
    {
        return n * side;
    }
    const auto t = orthogonal / length;
    const auto bitangent = cross(n, t) * (a.tangent_sign * instance.transform.handedness());
    const auto texel = sample(*mat.normal_texture, face, weights, gradients);
    const Vec3 mapped = t * ((2.0 * texel.r - 1) * mat.normal_scale) +
                        bitangent * ((2.0 * texel.g - 1) * mat.normal_scale) + n * (2.0 * texel.b - 1);
    const double magnitude = std::hypot(mapped.x, mapped.y, mapped.z);
    return (magnitude > 0 ? mapped / magnitude : n) * side;
}

FaceCulling GltfScene::face_culling(CullFace single_sided) const &
{
    return [this, single_sided](SurfaceId id)
    {
        const auto &face = instance(id.instance).triangles[std::to_underlying(id.primitive)];
        return material(face).renders_back_faces() ? CullFace::None : single_sided;
    };
}

SurfaceFilter GltfScene::solid_filter() const &
{
    if (std::ranges::none_of(materials_, [](const auto &m) { return m && m->alpha_mode != AlphaMode::Opaque; }))
    {
        return {};
    }
    return [this](const TrianglePoint &point)
    {
        const auto &face = instance(point.id.instance).triangles[std::to_underlying(point.id.primitive)];
        const auto &mat = material(face);
        return mat.alpha_mode == AlphaMode::Opaque ||
               (mat.alpha_mode == AlphaMode::Mask &&
                sample_base_color(mat, face, point.weights, point.gradients).a >= mat.alpha_cutoff);
    };
}

bool GltfScene::needs_transmission_backdrop() const
{
    return std::ranges::any_of(materials_,
                               [](const auto &m)
                               {
                                   return m && m->transmission_factor > 0 &&
                                          (m->roughness_factor > 0 || m->volume.thickness > 0) &&
                                          (m->metallic_factor < 1 || m->metallic_roughness_texture);
                               });
}

ShadowTransmission GltfScene::shadow_transmission() const &
{
    if (std::ranges::none_of(materials_, [](const auto &m) { return m && m->transmission_factor > 0; }))
    {
        return {};
    }
    return [this](const TrianglePoint &p, Vec3 toward_light) -> Vec3
    {
        const auto &mesh = instance(p.id.instance);
        const auto &face = mesh.triangles[std::to_underlying(p.id.primitive)];
        const auto &mat = material(face);
        constexpr Vec3 clear{1, 1, 1};
        if (mat.transmission_factor == 0)
        {
            if (mat.alpha_mode == AlphaMode::Blend ||
                (mat.alpha_mode == AlphaMode::Mask &&
                 sample_base_color(mat, face, p.weights, p.gradients).a < mat.alpha_cutoff))
            {
                return clear;
            }
            return {};
        }
        const auto surface = surface_material(face, p.weights, p.gradients, false);
        const Vec3 normal = shading_normal(mesh, face, p.weights, p.gradients, false);
        const Vec3 entry_normal = dot(normal, toward_light) >= 0 ? normal : normal * -1;
        const auto ray = volume_ray(surface, mesh.transform, toward_light, entry_normal);
        const auto through = surface.transmittance(dot(entry_normal, toward_light), ray.world_distance);
        return clear + (through - clear) * surface.base_color.a;
    };
}
} // namespace formlight
