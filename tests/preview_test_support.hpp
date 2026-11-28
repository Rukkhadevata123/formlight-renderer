#pragma once

import formlight.preview;

namespace formlight::test
{
[[nodiscard]] inline ColorImage render_scene(const RenderRequest &request)
{
    const auto preview = load_preview(request);
    return PreviewRenderer{preview.scene, request.lighting, request.mode}.render(preview.view);
}

[[nodiscard]] inline PixelDiagnostic diagnose_pixel(const RenderRequest &request, PixelCoord pixel)
{
    const auto preview = load_preview(request);
    return PreviewRenderer{preview.scene, request.lighting, request.mode}.diagnose(preview.view, pixel);
}
} // namespace formlight::test
