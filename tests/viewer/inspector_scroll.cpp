#include <imgui.h>
#include <imgui_internal.h>

import std;
import formlight.scene_toml;
import formlight.viewer.document;
import formlight.viewer.session;
import formlight.viewer.window;

namespace
{
ImGuiWindow &child_window(const char *name)
{
    for (auto *window : ImGui::GetCurrentContext()->Windows)
    {
        if (window->Active && window->ParentWindow && window->ChildId == window->ParentWindow->GetID(name))
        {
            return *window;
        }
    }
    throw std::runtime_error(std::format("Missing viewer child {}", name));
}
} // namespace

int inspector_scroll(int argc, char **argv)
{
    using namespace formlight;
    if (argc != 2)
    {
        return 1;
    }
    auto config = load_scene_config(argv[1]);
    config.render.extent = {81, 61};
    ViewerDocument document{argv[1], std::move(config)};
    auto &session = document.session();
    ViewerWindow window{std::move(document)};
    const auto draw = [&]
    {
        if (!window.poll())
        {
            throw std::runtime_error("Viewer closed while inspecting a pixel");
        }
        window.draw();
    };
    while (session.updating())
    {
        draw();
    }

    auto mouse = child_window("Viewport").InnerRect.GetCenter();
    const auto click = [&]
    {
        auto &io = ImGui::GetIO();
        io.AddMousePosEvent(mouse.x, mouse.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        draw();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        draw();
        while (!session.report())
        {
            draw();
        }
        draw();
    };
    click();
    const auto first = session.report()->pixel;
    auto &inspector = child_window("Inspector");
    ImGui::SetScrollY(&inspector, inspector.ScrollMax.y);
    draw();
    const float before = inspector.Scroll.y;
    if (before <= 0)
    {
        throw std::runtime_error("Expected a scrollable pixel report");
    }
    mouse.x += 20;
    click();
    if (session.report()->pixel.x == first.x)
    {
        throw std::runtime_error("The second click did not select a different pixel");
    }
    if (inspector.Scroll.y != before)
    {
        throw std::runtime_error(std::format("Picking the adjacent surface pixel moved the inspector from {} to {}",
                                             before, inspector.Scroll.y));
    }
    return 0;
}
