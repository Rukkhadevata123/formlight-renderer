export module formlight.viewer.session;

import std;
import formlight.preview;
import formlight.viewer.orbit_camera;

namespace formlight
{
export struct ViewportInput
{
    ImagePoint orbit_pixels{};
    ImagePoint pan_heights{};
    double wheel{};
    bool focus{};
    std::optional<PixelCoord> picked{};
};

export struct PathProgress
{
    std::uint32_t completed{}, target{};
};

template <class T, class Request = std::uint64_t> class PreviewJob
{
  public:
    explicit PreviewJob(Request request, auto work) : request(std::move(request))
    {
        std::packaged_task<T(std::stop_token)> task{std::move(work)};
        result_ = task.get_future();
        worker_ = std::jthread{std::move(task)};
    }
    [[nodiscard]] bool ready() const
    {
        return result_.valid() && result_.wait_for(std::chrono::seconds{0}) == std::future_status::ready;
    }
    T take()
    {
        return result_.get();
    }
    void cancel()
    {
        worker_.request_stop();
    }
    [[nodiscard]] bool stop_requested() const
    {
        return worker_.get_stop_token().stop_requested();
    }
    const Request request;

  private:
    std::future<T> result_;
    std::jthread worker_;
};

// Render and inspection jobs borrow the mesh and texture storage at this stable address.
struct ViewerScene
{
    static std::shared_ptr<ViewerScene> load(const RenderRequest &request)
    {
        auto scene = load_render_scene(request, true);
        std::shared_ptr<const GltfScene> source;
        if (scene.animation_duration())
        {
            // Keep the imported subject separate from the floor fitted to each sampled pose.
            source = std::make_shared<const GltfScene>(scene);
        }
        return std::make_shared<ViewerScene>(std::move(source), prepare_preview(std::move(scene), request));
    }

    ViewerScene(std::shared_ptr<const GltfScene> source, ScenePreview pose)
        : animation_source(std::move(source)), preview(std::move(pose)), orbit(preview.view.camera)
    {
    }
    ViewerScene(const ViewerScene &) = delete;
    ViewerScene &operator=(const ViewerScene &) = delete;
    std::shared_ptr<const GltfScene> animation_source;
    ScenePreview preview;
    OrbitCamera orbit;

    void resize(ImageExtent extent, bool auto_frame)
    {
        auto &camera = preview.view.camera;
        if (camera.extent().width == extent.width && camera.extent().height == extent.height)
        {
            return;
        }
        if (auto_frame)
        {
            preview.view = frame_bounds(preview.bounds, preview.subject, extent, camera.view().vertical_fov_radians);
            orbit = OrbitCamera{preview.view.camera};
            return;
        }
        camera = PinholeCamera{camera.view(), extent};
        orbit.resize(extent);
    }
};

export class ViewerSession
{
  public:
    using Clock = std::chrono::steady_clock;
    explicit ViewerSession(SceneConfig config);
    ~ViewerSession();
    [[nodiscard]] const SceneConfig &applied_config() const
    {
        return applied_.config;
    }
    [[nodiscard]] RenderSettings &render_settings()
    {
        return draft_.render;
    }
    [[nodiscard]] LensSettings &lens_settings()
    {
        return draft_.camera.lens;
    }
    [[nodiscard]] ShutterInterval &shutter_settings()
    {
        return draft_.camera.shutter;
    }
    [[nodiscard]] std::optional<LightingSettings> &light_settings()
    {
        return draft_.lighting;
    }
    [[nodiscard]] std::span<const GltfPointLight> point_lights() const &
    {
        return scene_ ? scene_->preview.scene.point_lights() : std::span<const GltfPointLight>{};
    }
    [[nodiscard]] std::vector<std::uint32_t> &disabled_light_nodes()
    {
        return draft_.scene.disabled_light_nodes;
    }
    [[nodiscard]] std::optional<double> animation_duration() const
    {
        return scene_ ? scene_->preview.scene.animation_duration() : std::nullopt;
    }
    [[nodiscard]] std::string_view animation_error() const
    {
        if (!playback_error_.empty())
        {
            return playback_error_;
        }
        return scene_ ? std::string_view{scene_->preview.scene.animation_error()} : std::string_view{};
    }
    void seek_animation(double seconds);
    void play_animation(Clock::time_point now = Clock::now());
    void pause_animation();
    [[nodiscard]] bool playing() const
    {
        return playback_.has_value();
    }
    bool loop_animation{true};
    [[nodiscard]] std::optional<AnimationSettings> displayed_animation() const
    {
        return frame_ ? frame_->request.animation : std::nullopt;
    }
    void apply_settings();
    void cancel_path_render();
    void resume_path_render()
    {
        path_cancelled_ = false;
    }
    [[nodiscard]] bool path_cancelled() const
    {
        return path_cancelled_;
    }
    void set_display_settings(DisplaySettings display);
    [[nodiscard]] SceneConfig scene_snapshot() const;
    void check_output_path(const std::filesystem::path &path) const
    {
        if (scene_)
        {
            scene_->preview.scene.check_output_path(path);
        }
    }
    // Consume input against the displayed view before publishing a replacement image.
    [[nodiscard]] const ColorImage *update(const ViewportInput &input, Clock::time_point now = Clock::now());
    [[nodiscard]] ImageExtent display_extent() const
    {
        return frame_ ? frame_->request.full_extent : applied_.request.extent;
    }
    [[nodiscard]] auto selection() const
    {
        return selection_;
    }
    [[nodiscard]] const std::optional<PixelDiagnostic> &report() const
    {
        return report_;
    }
    [[nodiscard]] bool updating() const
    {
        return !path_cancelled_ && (!frame_ || frame_->request.revision != requested_ || showing_preview() ||
                                    frame_->request.view.path_sampling.samples < frame_->path_target);
    }
    // Counts describe the image currently on screen, including its SSAA and navigation settings.
    [[nodiscard]] std::optional<PathProgress> path_progress() const
    {
        if (!frame_ || frame_->path_target == 0)
        {
            return std::nullopt;
        }
        return PathProgress{frame_->request.view.path_sampling.samples, frame_->path_target};
    }
    [[nodiscard]] bool showing_preview() const
    {
        return frame_ && frame_->request.quality != Quality::Full;
    }

  private:
    enum class Quality
    {
        Full,
        LightCenter,
        HalfResolution
    };
    struct FrameRequest
    {
        std::shared_ptr<const ViewerScene> scene;
        std::uint64_t revision;
        Quality quality;
        bool navigation;
        ImageExtent full_extent;
        PreviewView view;
        RenderMode mode;
        std::optional<AnimationSettings> animation;
    };
    struct TimedImage
    {
        ColorImage image;
        Clock::duration elapsed;
        PreviewRenderer renderer;
        std::optional<PathFrame> accumulation{};
    };
    struct Frame
    {
        FrameRequest request;
        TimedImage result;
        std::uint32_t path_target{}; // The displayed goal can increase while the next batch is running.
    };
    struct Playback
    {
        Clock::time_point started;
        double start_seconds;
    };
    void set_animation_pose(std::optional<AnimationSettings> pose);
    void advance_playback(Clock::time_point now);
    void select(std::optional<PixelCoord> pixel);
    void invalidate_report();
    void navigate(const ViewportInput &input, Clock::time_point now);
    void schedule_render(Clock::time_point now);
    [[nodiscard]] Quality navigation_quality(Clock::duration budget) const;

    struct AppliedSettings
    {
        SceneConfig config;
        RenderRequest request{prepare_render(config)};
    };
    SceneConfig draft_;
    AppliedSettings applied_;
    std::shared_ptr<ViewerScene> scene_;
    std::optional<Frame> frame_;
    std::optional<Playback> playback_;
    std::string playback_error_;
    bool redisplay_{};
    bool path_cancelled_{};
    std::optional<PixelCoord> selection_;
    std::optional<PixelDiagnostic> report_;
    bool focus_pending_{};
    std::uint64_t requested_{1}, settings_revision_{1}, pick_revision_{};
    Clock::time_point refine_after_{Clock::time_point::min()};
    Quality gesture_quality_{Quality::Full};
    Clock::duration full_cost_{}, light_center_cost_{};
    AnimationRasterCache animation_visibility_;
    // Destroy workers before the scene, visibility cache and published frame.
    PreviewJob<std::shared_ptr<ViewerScene>> loading_;
    std::optional<PreviewJob<TimedImage, FrameRequest>> rendering_;
    std::optional<PreviewJob<PixelDiagnostic>> inspecting_;
};

ViewerSession::ViewerSession(SceneConfig config)
    : draft_(std::move(config)), applied_{draft_},
      loading_(0, [request = applied_.request](std::stop_token) { return ViewerScene::load(request); })
{
}

void ViewerSession::set_display_settings(DisplaySettings display)
{
    display.validate();
    applied_.config.display = display;
    draft_.display = display;
    redisplay_ = true;
}

SceneConfig ViewerSession::scene_snapshot() const
{
    if (!scene_)
    {
        throw std::logic_error("The scene camera is still loading");
    }
    auto snapshot = applied_.config;
    const bool use_displayed = playing() && frame_;
    if (use_displayed)
    {
        snapshot.scene.animation = displayed_animation();
    }
    const auto camera = use_displayed ? frame_->request.view.camera.view() : scene_->preview.view.camera.view();
    // Navigation changes the pose but preserves the authored vertical FOV in degrees.
    snapshot.camera.auto_frame = false;
    snapshot.camera.position = camera.position;
    snapshot.camera.target = camera.target;
    snapshot.camera.up = camera.up;
    return snapshot;
}

void ViewerSession::select(std::optional<PixelCoord> pixel)
{
    selection_ = pixel;
    focus_pending_ = false;
    invalidate_report();
}

void ViewerSession::invalidate_report()
{
    ++pick_revision_;
    report_.reset();
    if (inspecting_)
    {
        inspecting_->cancel();
    }
}

ViewerSession::Quality ViewerSession::navigation_quality(Clock::duration budget) const
{
    if (full_cost_ <= budget)
    {
        return Quality::Full;
    }
    const auto &lighting = applied_.request.lighting;
    const auto multisampled = [](const ActiveLight &light)
    {
        const auto *area = std::get_if<AreaLighting>(&light.source);
        return area && area->sampling.samples > 1;
    };
    if (lighting && light_center_cost_ <= budget && std::ranges::any_of(lighting->direct, multisampled))
    {
        return Quality::LightCenter;
    }
    return Quality::HalfResolution;
}

void ViewerSession::navigate(const ViewportInput &input, Clock::time_point now)
{
    auto &camera = scene_->orbit;
    bool changed = false;
    if (focus_pending_ && report_)
    {
        focus_pending_ = false;
        // Focus the nearest visible sample when the selected pixel straddles a silhouette.
        const auto closest = std::ranges::min_element(
            report_->samples, {}, [](const SampleDiagnostic &sample)
            { return sample.surface ? sample.surface->hit.view_depth : std::numeric_limits<double>::infinity(); });
        if (closest != report_->samples.end() && closest->surface)
        {
            const auto &point = closest->surface->hit.surface;
            const auto &scene = frame_->request.scene->preview.scene;
            if (const auto *sphere = std::get_if<SphereCoordinates>(&point.coordinates))
            {
                camera.focus(scene.spheres()[sphere->index].shape.bounds());
            }
            else
            {
                const auto &instance = scene.instance(point.id.instance);
                camera.focus(world_bounds(std::span{&instance, 1}));
            }
            changed = true;
        }
    }
    if (input.orbit_pixels.x != 0 || input.orbit_pixels.y != 0)
    {
        camera.orbit(input.orbit_pixels.x, input.orbit_pixels.y);
        changed = true;
    }
    if (input.pan_heights.x != 0 || input.pan_heights.y != 0)
    {
        camera.pan(input.pan_heights.x, input.pan_heights.y);
        changed = true;
    }
    if (input.wheel != 0)
    {
        camera.zoom(input.wheel);
        changed = true;
    }
    if (changed)
    {
        scene_->preview.view = camera.view(scene_->preview.bounds);
        path_cancelled_ = false;
        ++requested_;
        // Start with headroom for presentation. During a drag, only downgrade on sustained slow frames.
        if (now >= refine_after_)
        {
            gesture_quality_ = navigation_quality(std::chrono::milliseconds{25});
        }
        else
        {
            gesture_quality_ = std::max(gesture_quality_, navigation_quality(std::chrono::milliseconds{40}));
        }
        refine_after_ = now + std::chrono::milliseconds{120};
        if (rendering_ && (!rendering_->request.navigation || rendering_->request.mode == RenderMode::Path))
        {
            rendering_->cancel();
        }
    }
}
} // namespace formlight
