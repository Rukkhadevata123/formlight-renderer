# Formlight Renderer

Formlight 是一个用 C++23 编写的 CPU 渲染器。它可以在窗口里播放 glTF 动画，也可以离线追踪光线，渲染景深、间接光和参与介质。Viewer 与命令行共用 TOML 场景文件，暂停时看到的画面可以另存并重放。

![Many Balls：近处的镜面球映出周围的小球，远处的球逐渐失焦](docs/images/many-balls.png)

*Many Balls* 用薄透镜相机渲染了 484 个解析球：前景大球映出周围的小球，焦平面外的球体自然失焦；将光圈角设为零即可退回清晰的针孔成像。[场景与重拍参数](docs/scenes.md#many-balls-与薄透镜)

## 光照与路径追踪

| 方盒的半影 · `hybrid` | 雾中的 Final Scene · `path` |
| --- | --- |
| ![矩形灯照亮方盒，地面阴影从接触处向外变软](docs/images/box-shadow-area.png) | ![网格顶灯下的玻璃球、地球、千球群和体积雾](docs/images/final-scene.png) |
| 光栅器先确定可见表面，再从接收面向矩形灯发射阴影射线，灯面被部分遮挡的区域自然形成半影。[三种阴影的同机位对照](docs/box-shadows.md) | 相机射线穿过全局薄雾，投向前景蓝球的路径还可能在球内散射。网格顶灯照亮玻璃球和地面。[场景组成](docs/scenes.md#final-scene-与参与介质) |

## 模型预览

![通用预览灯组下的概念车、棋盘、植物、旧车、城市和头盔](docs/images/gltf-models.png)

使用 `raster` 模式打开外部 glTF 或 GLB。六张图沿用同一套通用预览灯组并各自自动取景：概念车前挡风玻璃后透出红色座椅，棋盘则适合近看厚玻璃带来的背景折射位移。[模型、机位与原帧对照](docs/gltf-gallery.md) · [素材署名](assets/README.md#gallery-image-credits)

| TransmissionTest · 磨砂与镂空 | CompareIor · 薄壳与厚玻璃 |
| --- | --- |
| ![十二个材质球展示光滑、磨砂和带金属度的透射，以及镂空投影](docs/images/transmission-test.png) | ![左球后方棋盘格保持原尺寸，右球内的棋盘格变大](docs/images/compare-ior.png) |

![同一黑棋兵，左侧厚度为零，右侧使用原模型厚度](docs/images/chess-pawn-volume.png)

留意兵顶左上方的格线：固定机位与折射率 1.5，厚度为零时格线笔直穿过球面，恢复模型原始厚度 0.22 后，格线明显向内弯折。[棋兵近景重拍](docs/gltf-gallery.md#棋兵的厚玻璃)

## 萤火虫动画

![两只萤火虫绕植株飞行，叶片和盆土上的光斑随它们移动](docs/images/firefly-playback.webp)

这是在 Viewer 中录制的完整一圈（约 16.67 秒）：萤火虫飞过前景大叶片背后时，叶脉处透出漫透射红光；固定机位下，花盆、土壤与叶片复用静态可见面，虫翼遮挡与两盏随动点灯逐帧更新。[播放这段动画、检查虫翼与叶背](docs/fireflies.md)

## 交互预览窗口

![Viewer 停在第 2 秒，左侧选中红色叶背，右侧可见时间滑块、漫透射开关及两盏点灯](docs/images/viewer-fireflies.png)

中键拖动环绕，Shift + 中键平移，滚轮缩放；左键点选像素可检视命中表面与各盏灯的贡献，按 **F** 聚焦所选实例。**Open Model** 用于切换模型并自动取景，**Save Scene As** 可保存当前相机与场景配置。

载入含受支持动画片段的模型后会出现 **Animation** 面板，支持播放、暂停、循环与拖动时间轴。路径模式分批累积样本，可随时 **Cancel / Resume** 中断或续算；修改渲染设置后点 **Apply** 生效，曝光与色调映射则即时刷新。

## 构建与运行

Windows x64，需准备 CMake 4.5+、Ninja、LLVM `clang-cl`、支持 `import std;` 的 MSVC 标准库与 Windows SDK，以及独立安装的 vcpkg。在仓库根目录的 PowerShell 中运行：

```powershell
$env:VCPKG_ROOT = 'D:\vcpkg'  # 改为本机路径
cmake --preset release -DFORMLIGHT_BUILD_VIEWER=ON
cmake --build --preset release --parallel 4
ctest --preset release --output-on-failure

.\build\release\formlight-viewer.exe --scene scenes/lighting/model-preview.toml
.\build\release\formlight-renderer.exe --preset many_balls --output build/release/many-balls.png
```

用上面的 `model-preview.toml` 启动 Viewer 会加载仓库自带的镂空板，可通过 **Open Model** 换入其他受支持的 glTF / GLB。个人 preset、vcpkg 缓存目录与无窗口 CLI 构建见[构建说明](docs/build.md)。

## 文档

| 想做什么 | 从哪里开始 |
| --- | --- |
| 找一个可运行的场景，出图或重放像素 | [场景与命令行](docs/scenes.md) |
| 重拍展示图、核对玻璃或动画材质 | [glTF 模型与玻璃](docs/gltf-gallery.md) · [萤火虫动画](docs/fireflies.md) |
| 理解一个像素收到多少光 | [渲染方程与采样](docs/rendering.md) · [方盒阴影实验](docs/box-shadows.md) |
| 从入口跟到加载、着色与窗口呈现 | [源码调用路径](docs/call-paths.md) |

[MIT 许可证](LICENSE) · [模型、纹理与字体许可](assets/README.md)
