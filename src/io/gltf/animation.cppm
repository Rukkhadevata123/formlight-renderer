module;

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

export module formlight.gltf_animation;

import std;
import formlight.gltf_resources;

namespace formlight::gltf_detail
{
namespace
{
using Vec = fastgltf::math::nvec3;
using Quat = fastgltf::math::nquat;
using Matrix = fastgltf::math::nmat4x4;
using PathKind = fastgltf::AnimationPath;
using Interpolation = fastgltf::AnimationInterpolation;

std::vector<float> read_times(const fastgltf::Asset &asset, const fastgltf::Accessor &input)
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
    return keys;
}

using Values = std::variant<std::vector<Vec>, std::vector<Quat>>;
Values read_values(const fastgltf::Asset &asset, const fastgltf::Accessor &output, PathKind path)
{
    using enum fastgltf::ComponentType;
    if (path == PathKind::Rotation)
    {
        const auto type = output.componentType;
        const bool packed = type == Byte || type == UnsignedByte || type == Short || type == UnsignedShort;
        if (output.type != fastgltf::AccessorType::Vec4 || !(type == Float || (output.normalized && packed)))
        {
            throw std::runtime_error("Animation rotation requires float or normalized integer VEC4 quaternions");
        }
        std::vector<Quat> keys;
        keys.reserve(output.count);
        fastgltf::iterateAccessor<Quat>(asset, output,
                                        [&](Quat q)
                                        {
                                            const auto length2 = dot(q, q);
                                            if (!(length2 > 0 && std::isfinite(length2)))
                                            {
                                                throw std::runtime_error(
                                                    "Animation rotation must be a finite, nonzero quaternion");
                                            }
                                            keys.push_back(q / std::sqrt(length2));
                                        });
        return keys;
    }
    if (output.type != fastgltf::AccessorType::Vec3 || output.componentType != Float)
    {
        throw std::runtime_error("Animation translation and scale require float VEC3 values");
    }
    std::vector<Vec> keys;
    keys.reserve(output.count);
    fastgltf::iterateAccessor<Vec>(asset, output,
                                   [&](Vec v)
                                   {
                                       if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]))
                                       {
                                           throw std::runtime_error("Animation translation and scale must be finite");
                                       }
                                       keys.push_back(v);
                                   });
    return keys;
}

struct Track
{
    std::size_t node;
    PathKind path;
    Interpolation interpolation;
    std::vector<float> times;
    Values values;

    void apply(fastgltf::TRS &trs, double time) const
    {
        const auto next = std::ranges::upper_bound(times, time);
        const auto first = next == times.begin() ? 0u : static_cast<std::size_t>(next - times.begin() - 1);
        const bool blend = interpolation == Interpolation::Linear && next != times.begin() && next != times.end() &&
                           time != times[first];
        const auto second = blend ? first + 1 : first;
        const auto t = blend ? static_cast<fastgltf::num>((time - times[first]) / (*next - times[first])) : 0;
        if (const auto *rotations = std::get_if<std::vector<Quat>>(&values))
        {
            trs.rotation = blend ? slerp((*rotations)[first], (*rotations)[second], t) : (*rotations)[first];
            return;
        }
        const auto &keys = std::get<std::vector<Vec>>(values);
        auto &v = path == PathKind::Translation ? trs.translation : trs.scale;
        for (std::size_t i = 0; i < v.size(); ++i)
        {
            v[i] = std::lerp(keys[first][i], keys[second][i], t);
        }
    }
};
} // namespace

// Own the selected clip independently of the parser, external buffers and image data.
export class NodeAnimation
{
  public:
    NodeAnimation(ModelResources &resources, std::size_t clip_index)
    {
        const auto &asset = resources.asset;
        if (clip_index >= asset.animations.size())
        {
            throw std::runtime_error(std::format("Cannot sample animation clip {} (asset contains {} clips)",
                                                 clip_index, asset.animations.size()));
        }
        for (const auto &node : asset.nodes)
        {
            rest_.push_back(node.transform);
        }
        const auto &clip = asset.animations[clip_index];
        for (const auto &channel : clip.channels)
        {
            if (!channel.nodeIndex)
            {
                continue;
            }
            if (!std::holds_alternative<fastgltf::TRS>(rest_.at(*channel.nodeIndex)) ||
                channel.path == PathKind::Weights)
            {
                throw std::runtime_error("Node animation requires a TRS target; morph weights are unsupported");
            }
            const auto &sampler = clip.samplers.at(channel.samplerIndex);
            if (sampler.interpolation == Interpolation::CubicSpline)
            {
                throw std::runtime_error("CUBICSPLINE node animation is not supported");
            }
            auto times = read_times(asset, resources.dense_accessor(sampler.inputAccessor));
            const auto &output = resources.dense_accessor(sampler.outputAccessor);
            if (times.size() != output.count)
            {
                throw std::runtime_error("Animation key counts differ");
            }
            duration = std::max(duration, static_cast<double>(times.back()));
            tracks_.push_back({*channel.nodeIndex, channel.path, sampler.interpolation, std::move(times),
                               read_values(asset, output, channel.path)});
        }
    }

    [[nodiscard]] std::vector<bool> targeted_nodes() const
    {
        std::vector<bool> nodes(rest_.size());
        for (const auto &track : tracks_)
        {
            nodes[track.node] = true;
        }
        return nodes;
    }

    [[nodiscard]] std::vector<Matrix> local_matrices(double time) const
    {
        if (!(std::isfinite(time) && time >= 0))
        {
            throw std::invalid_argument("Animation time must be finite and nonnegative");
        }
        auto locals = rest_;
        for (const auto &track : tracks_)
        {
            track.apply(std::get<fastgltf::TRS>(locals[track.node]), time);
        }
        std::vector<Matrix> matrices;
        matrices.reserve(locals.size());
        fastgltf::Node node;
        for (const auto &local : locals)
        {
            node.transform = local;
            matrices.push_back(fastgltf::getLocalTransformMatrix(node));
        }
        return matrices;
    }
    double duration{};

  private:
    std::vector<decltype(fastgltf::Node::transform)> rest_;
    std::vector<Track> tracks_;
};
} // namespace formlight::gltf_detail
