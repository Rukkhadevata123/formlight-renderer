# 萤火虫绕盆栽飞行

Diffuse Transmission Plant 的第 0 个动画片段长约 16.67 秒：两只萤火虫绕植株飞行，四片半透明翅膀随虫身改变方向，照亮盆土和叶背的两盏点灯各有一条位移轨道。首页动图录自 Viewer 的完整一圈播放（对 640×480 场景纹理做了横向裁切）。[完整动图](images/firefly-playback.webp) · [模型与动画署名](../assets/README.md#gallery-image-credits)

## 打开模型

准备 Khronos 的 `DiffuseTransmissionPlant.glb`，把[随仓库提供的场景配置](../scenes/external/fireflies.toml)复制到 GLB 所在目录。下面的命令假设两者都放在仓库的 `build/` 目录。如果模型保存在别处，也可以直接将 TOML 中的 `scene.asset` 改为模型路径。[模型来源](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/DiffuseTransmissionPlant)

```powershell
# 在仓库根目录运行，将配置放到 build/DiffuseTransmissionPlant.glb 旁
Copy-Item scenes/external/fireflies.toml build/fireflies.toml
.\build\release\formlight-viewer.exe --scene build/fireflies.toml
```

点 **Animation → Play** 从滑块位置开始播放，**Pause** 保留屏幕上已经显示的那一帧。拖动 **Time** 会暂停，Ctrl + 单击可直接输入秒数。**Loop** 默认开启；关闭后会停在片段末帧，再按 **Play** 从头播放。**Save Scene As** 同时保存时间和机位，随后可用 CLI 重新出图。

配置默认采用首页全景机位、640×480、单采样、Reinhard 和 0 EV。复现下文探针时，在复制的 TOML 里改 `[camera]` 的三个字段，保持 `auto_frame = false`。所有像素坐标均相对于完整的 640×480 原帧。

| 用途 | `position` | `target` | 垂直 FOV |
| --- | --- | --- | ---: |
| 首页全景 | `[0.68, 0.56, 0.38]` | `[0.07, 0.40, -0.012]` | 62° |
| 固定机位计时 | `[0.68, 0.62, 0.38]` | `[0.07, 0.52, -0.012]` | 49° |
| 点灯、叶背和虫翼探针 | 同上 | 同上 | 34° |
| 第一只虫的运动近景 | `[0.465, 0.667, -0.338]` | `[0.152, 0.640, 0.004]` | 20° |

## 萤火虫节点动画定格

![固定相机下第一只萤火虫飞过叶片](images/firefly-node-animation.gif)

这段近景每隔 0.05 秒从 CLI 采一帧，再放慢播放。原片用了[通用模型预览](../scenes/lighting/model-preview.toml)的四盏场景灯与地面。单独复制一份该配置到 `build/firefly-motion.toml`，把 `scene.asset` 改为同目录下的 `DiffuseTransmissionPlant.glb`。保留整套灯光和 `ground = true`，将相机改为上表 20° 机位并设 `auto_frame = false`。在 `[render]` 中设 `width = 640`、`height = 480`、`ssaa = 1`、`diffuse_transmission = false`，在 `[scene]` 中设 `disabled_light_nodes = [3, 14]`。可先对比 0 秒和 1 秒的翅膀方向。

```powershell
$cli = ".\build\release\formlight-renderer.exe"
& $cli --scene build/firefly-motion.toml --animation-time 0 --output build/firefly-0.png
& $cli --scene build/firefly-motion.toml --animation-time 1 --output build/firefly-1.png
```

`[scene.animation]` 中的 `clip` 从零编号，`time` 以秒为单位，CLI 的 `--animation-time` 可覆盖它。省略动画配置和 CLI 时间时会保留模型的默认静止姿态，在 Viewer 中点 **Sample at 0 s** 可切到首帧。每条轨道在自身首末关键帧之外保持钳制；加载器支持 `STEP` 和 `LINEAR`（后者对平移、缩放做线性插值，对旋转做短弧球面插值），若选中含 `CUBICSPLINE` 的片段会主动报错。节点的局部姿态沿父子层级合成世界变换，多个实例继续共享网格。[动画采样](../src/io/gltf/animation.cppm) · [层级与关键帧回归](../tests/gltf/scene_graph_animation.cpp)

## 萤火虫随动点灯

![左侧关闭两盏模型点灯，右侧开启；两栏是同一机位的前两秒](images/firefly-point-lights.gif)

回到双灯配置 `build/fireflies.toml`，切到 34° 机位，保留其中的方向补光与环境光，设 `render.diffuse_transmission = false`。左栏禁用节点 3、14，右栏两灯全开。注意上方叶片的亮斑和盆里的石子。两灯颜色相同、强度各 0.05 cd，位置分别取自节点 3、14 的世界变换。节点缩放影响位置，强度和作用范围沿用光源定义。

在 1 秒处拾取 `(333, 94)`，命中叶片实例 1 的三角形 9451。在 Viewer 的 **Lighting** 面板开关模型点灯并按 **Apply**，或直接编辑 `scene.disabled_light_nodes`，均可复现下表（数值含环境光与方向补光，单位为线性 RGB）：

| 开启的点灯 | R | G | B |
| --- | ---: | ---: | ---: |
| 全关 | 0.003265 | 0.006749 | 0.005756 |
| 只开节点 3 | 0.052712 | 0.105759 | 0.039251 |
| 只开节点 14 | 0.047171 | 0.076019 | 0.033991 |
| 全开 | 0.096618 | 0.175030 | 0.067486 |

点灯采用平方反比衰减。指定作用范围 $R$ 时，距离 $d$ 处的权重还乘以 $\max(1-(d/R)^4,0)$。默认关闭模型点灯阴影；在 `hybrid` 中开启 **glTF point shadows** 后，1 秒处的另一探针 `(354, 187)` 会显示叶片图元 7421 挡住了节点 3 通向图元 7410 的光。TOML 对应字段为 `lighting.gltf_point_shadows`。[点光求值](../src/lighting.cppm)

## 萤火虫照亮叶背

在 `build/fireflies.toml` 中使用 34° 机位，设 `scene.disabled_light_nodes = []`、`render.diffuse_transmission = true`，保持点灯阴影关闭。下面的命令把时间定在 2 秒。左图关闭 `render.diffuse_transmission`，右图开启。亮斑的红色来自叶片的透射色贴图。

![同一时刻的叶背，左侧关闭漫透射，右侧开启](images/firefly-leaf-transmission.png)

```powershell
.\build\release\formlight-renderer.exe --scene build/fireflies.toml --animation-time 2 --pixel 261 212
```

该像素命中叶片实例 1 的图元 190，漫透射因子为 0.1，透射色线性 RGB 约为 (0.9560, 0.0152, 0.0006)。开启透射后，主要贡献来自节点 3；单独禁用它，最终线性 R 降至 0.012348。[薄叶片的漫透射公式](rendering.md#薄叶片的漫透射)

| 漫透射 | 节点 3 的直接线性 RGB | 节点 14 的直接线性 RGB | 最终线性 RGB | 显示 RGB8 |
| --- | --- | --- | --- | --- |
| 关 | (0, 0, 0) | (0, 0, 0) | (0.005376, 0.005003, 0.001245) | (16, 16, 4) |
| 开 | (0.844996, 0.017031, 0.000332) | (0.005115, 0.000103, 0.000002) | (0.857344, 0.021691, 0.001464) | (181, 40, 5) |

## 虫翼遮挡与暂停重放

![两行分别取叶后和叶前的虫翼像素，三列为缓存画面、移除虫翼和只保留虫翼](images/firefly-wing-occlusion.png)

- **遮挡关系（2 秒定格）**：上排 `(260, 248)` 处叶片视深 `0.500`，挡住视深 `0.576` 的虫翼，移除四片虫翼后该像素仍为 `(79, 34, 29)`；下排 `(394, 323)` 处虫翼视深 `0.817`，比叶片的 `0.857` 更靠近相机，透明混合使叶片从 `(121, 105, 36)` 变为 `(97, 79, 28)`。
- **逐像素一致性**：0、1、2 和 3.225 秒的缓存帧与归档 CLI 定格、独立烘焙姿态的静态 GLB 逐像素一致，倒拖同样可复现旧帧；另在 `0.192071` 秒和 `2.059892` 秒暂停并保存 TOML，离线渲染后与 SDL 场景纹理比对，两次均有全部 **307,200** 个 RGB8 像素完全相同。叶背探针在 0、1、2 秒依次为 `(84, 90, 61)`、`(119, 118, 66)`、`(181, 40, 5)`。

## 萤火虫动画播放

固定机位下，花盆、泥土和叶片共 **68,273** 个三角形可复用命中图元、深度、重心坐标与插值导数（含叶片的镂空覆盖）；两只虫体及四片翅膀共 **136** 个三角形每帧重新参与深度测试，再与静态表面一起按当前灯位着色。改变相机、采样网格，或让裁剪面切入静态几何时，Viewer 会自动重算静态覆盖。[可见面缓存与透明合成](../src/preview/compositing.cpp)

同机位下“完整重绘”与“复用静态可见面”的实测对照如下（i5-13500H、Release、CPU 光栅、640×480、每像素单采样；49° 机位，0 秒时植物覆盖约 31% 画面，开启两盏点灯与叶背漫透射、关闭阴影；Windows SDL 窗口 1560×960、D3D11 呈现、240 Hz、垂直同步开启）：

| 一整圈 | 新帧数 | 耗时 | 平均 FPS | 新帧间隔 P50 | P95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 完整重绘 | 179 | 16.612 s | 10.78 | 91.9 ms | 110.0 ms |
| 复用静态可见面 | 411 | 16.647 s | 24.69 | 39.3 ms | 48.3 ms |

计时方法：每次先预热一圈，从一次回绕后首个新帧完成呈现开始计时，直到下一次回绕后首个新帧完成呈现；仅统计动画时间发生变化的帧（等待与重复显示仍计入总耗时）。播放按单调时钟推进，渲染线程空闲时才采样新姿态；每张已发布图像都记录自身对应的片段时间，因此暂停会精确冻结屏幕上正在显示的姿态。[播放与暂停](../src/viewer/session.cpp)
