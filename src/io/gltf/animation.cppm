module;

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

export module formlight.gltf_animation;

import std;
import formlight.gltf_resources;
import formlight.scene_config;

namespace formlight::gltf_detail
{
namespace
{
struct KeyInterval
{
    std::size_t first, second;
    fastgltf::num fraction;
};

KeyInterval key_interval(const fastgltf::Asset &asset, const fastgltf::Accessor &input,
                         fastgltf::AnimationInterpolation interpolation, double time)
{
    if (input.count == 0 || input.type != fastgltf::AccessorType::Scalar ||
        input.componentType != fastgltf::ComponentType::Float)
    {
        throw std::runtime_error("Animation timestamps must be nonempty scalar floats");
    }
    std::vector<float> keys;
    keys.reserve(input.count);
    fastgltf::iterateAccessor<float>(
        asset, input,
        [&](float key)
        {
            if (!std::isfinite(key) || key < 0 || (!keys.empty() && key <= keys.back()))
            {
                throw std::runtime_error("Animation timestamps must be finite, nonnegative and strictly increasing");
            }
            keys.push_back(key);
        });
    const auto next = std::ranges::upper_bound(keys, time);
    if (next == keys.begin())
    {
        return {0, 0, 0};
    }
    const auto first = static_cast<std::size_t>(next - keys.begin() - 1);
    if (next == keys.end() || time == keys[first] || interpolation == fastgltf::AnimationInterpolation::Step)
    {
        return {first, first, 0};
    }
    return {first, first + 1, static_cast<fastgltf::num>((time - keys[first]) / (*next - keys[first]))};
}

fastgltf::math::nquat rotation_key(const fastgltf::Asset &asset, const fastgltf::Accessor &output, std::size_t key)
{
    const auto q = fastgltf::getAccessorElement<fastgltf::math::nquat>(asset, output, key);
    const auto square_length = dot(q, q);
    if (!(square_length > 0 && std::isfinite(square_length)))
    {
        throw std::runtime_error("Animation rotation must be a finite, nonzero quaternion");
    }
    return q / std::sqrt(square_length);
}

bool rotation_format(const fastgltf::Accessor &output)
{
    using enum fastgltf::ComponentType;
    const auto type = output.componentType;
    const bool packed = type == Byte || type == UnsignedByte || type == Short || type == UnsignedShort;
    return output.type == fastgltf::AccessorType::Vec4 && (type == Float || (output.normalized && packed));
}
} // namespace

// Apply a clip to local TRS before the normal scene traversal composes parent and child transforms.
export void sample_node_animation(ModelResources &resources, AnimationSettings pose)
{
    auto &asset = resources.asset;
    if (!std::isfinite(pose.time) || pose.time < 0 || pose.clip >= asset.animations.size())
    {
        throw std::runtime_error(std::format("Cannot sample animation clip {} at {} s (asset contains {} clips)",
                                             pose.clip, pose.time, asset.animations.size()));
    }
    const auto &clip = asset.animations[pose.clip];
    for (const auto &channel : clip.channels)
    {
        if (!channel.nodeIndex)
        {
            continue; // Core glTF ignores channels without a target node.
        }
        auto *trs = std::get_if<fastgltf::TRS>(&asset.nodes.at(*channel.nodeIndex).transform);
        if (!trs || channel.path == fastgltf::AnimationPath::Weights)
        {
            throw std::runtime_error("Node animation requires a TRS target; morph weights are unsupported");
        }
        const auto &sampler = clip.samplers.at(channel.samplerIndex);
        if (sampler.interpolation == fastgltf::AnimationInterpolation::CubicSpline)
        {
            throw std::runtime_error("CUBICSPLINE node animation is not supported");
        }
        const auto &input = resources.dense_accessor(sampler.inputAccessor);
        const auto &output = resources.dense_accessor(sampler.outputAccessor);
        const auto [first, second, t] = key_interval(asset, input, sampler.interpolation, pose.time);
        if (channel.path == fastgltf::AnimationPath::Rotation)
        {
            if (!rotation_format(output))
            {
                throw std::runtime_error("Animation rotation requires float or normalized integer VEC4 quaternions");
            }
            const auto a = rotation_key(asset, output, first);
            trs->rotation = first == second ? a : slerp(a, rotation_key(asset, output, second), t);
        }
        else
        {
            if (output.type != fastgltf::AccessorType::Vec3 || output.componentType != fastgltf::ComponentType::Float)
            {
                throw std::runtime_error("Animation translation and scale require float VEC3 values");
            }
            const auto a = fastgltf::getAccessorElement<fastgltf::math::nvec3>(asset, output, first);
            const auto b = fastgltf::getAccessorElement<fastgltf::math::nvec3>(asset, output, second);
            auto &value = channel.path == fastgltf::AnimationPath::Translation ? trs->translation : trs->scale;
            for (std::size_t i = 0; i < value.size(); ++i)
            {
                if (!std::isfinite(a[i]) || !std::isfinite(b[i]))
                {
                    throw std::runtime_error("Animation translation and scale must be finite");
                }
                value[i] = std::lerp(a[i], b[i], t);
            }
        }
    }
}
} // namespace formlight::gltf_detail
