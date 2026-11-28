#pragma once

import std;
import formlight.ray_query;

namespace formlight::test
{
// Traversal order does not determine which surface owns an exact tie.
inline void keep_nearest(std::optional<RayHit> &nearest, const RayHit &hit) noexcept
{
    if (!nearest || std::tie(hit.t, hit.surface.id) < std::tie(nearest->t, nearest->surface.id))
    {
        nearest = hit;
    }
}

// Brute-force nearest hit in (min, max).
[[nodiscard]] inline std::optional<RayHit> intersect(const Ray &ray, std::span<const MeshInstance> instances,
                                                     RayInterval interval, const SurfaceFilter &accept = {},
                                                     const FaceCulling &culling = {})
{
    std::optional<RayHit> nearest;
    for (const auto &instance : instances)
    {
        const Ray local = instance.transform.to_local_ray(ray);
        for (const auto &triangle : instance.triangles)
        {
            const auto cull = culling ? culling({instance.id, triangle.id}) : CullFace::None;
            if (const auto hit = intersect_triangle(local, triangle, instance.id, interval, accept, cull))
            {
                keep_nearest(nearest, *hit);
            }
        }
    }
    return nearest;
}

// Any accepted hit in the open interval blocks the ray.
[[nodiscard]] inline bool occluded(const Ray &ray, std::span<const MeshInstance> instances, RayInterval interval,
                                   const SurfaceFilter &accept = {}, const FaceCulling &culling = {})
{
    for (const auto &instance : instances)
    {
        const Ray local = instance.transform.to_local_ray(ray);
        for (const auto &triangle : instance.triangles)
        {
            const auto cull = culling ? culling({instance.id, triangle.id}) : CullFace::None;
            if (intersect_triangle(local, triangle, instance.id, interval, accept, cull))
            {
                return true;
            }
        }
    }
    return false;
}
} // namespace formlight::test
