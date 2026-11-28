export module formlight.test_support;

import std;
import formlight.preview;

export namespace formlight::test
{
[[nodiscard]] GltfScene load_scene_or_throw(const std::filesystem::path &path,
                                            GltfContent content = GltfContent::Materials,
                                            std::optional<AnimationSettings> pose = {})
{
    auto scene = GltfScene::load(path, content, pose);
    if (!scene)
    {
        throw std::runtime_error(scene.error());
    }
    return std::move(*scene);
}

[[nodiscard]] Vec3 rgb(LinearColor color)
{
    return {color.r, color.g, color.b};
}

void check_near(double actual, double expected, double tolerance, std::string_view label)
{
    if (!(std::abs(actual - expected) <= tolerance))
    {
        throw std::runtime_error(std::format("{}: expected {:.12g}, got {:.12g}", label, expected, actual));
    }
}

[[nodiscard]] ColorImage render_scene(const RenderRequest &request)
{
    const auto preview = load_preview(request);
    return PreviewRenderer{preview.scene, request.lighting, request.mode}.render(preview.view);
}

[[nodiscard]] PixelDiagnostic diagnose_pixel(const RenderRequest &request, PixelCoord pixel)
{
    const auto preview = load_preview(request);
    return PreviewRenderer{preview.scene, request.lighting, request.mode}.diagnose(preview.view, pixel);
}
} // namespace formlight::test
