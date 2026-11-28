# glTF 模型与玻璃

六模型图集用同一盏方向主灯、补光、点灯和矩形灯拍摄。要看清透射，最容易认的参照物是模型后方的格线或座椅。下面的像素坐标都对应 CLI 的原始画幅，首页拼图经过裁切和缩放。

## 打开模型并保存机位

从仓库根目录运行：

```powershell
.\build\release\formlight-viewer.exe --scene scenes/lighting/model-preview.toml
```

通用预览使用仓库自带的镂空板。准备好外部模型后，点 **Open Model** 切换到 Car Concept 或 A Beautiful Game，保留自动取景并用 **Save Scene As** 分别保存到 `build/car.toml` 或 `build/chess.toml`。六图沿用 800×600、2×2 SSAA 和 Reinhard 映射。[通用预览配置](../scenes/lighting/model-preview.toml) · [模型来源与许可](../assets/README.md#gallery-image-credits)

```powershell
$cli = ".\build\release\formlight-renderer.exe"
& $cli --scene build/car.toml --pixel 395 275
& $cli --scene build/chess.toml --pixel 452 370
& $cli --scene build/chess.toml --output build/chess.png
```

直接用 `--render MODEL` 载入含点灯的模型时，CLI 会自动启用模型点灯；通过 `--scene` 打开时则由 TOML 的 `[lighting]` 决定是否着色，可与场景灯叠加，也可在 Viewer 中按节点开关模型点灯。

## 光滑薄玻璃

`raster` 与 `hybrid` 支持 `KHR_materials_transmission`（要求该扩展的模型需在这两种模式下预览；`path` 的玻璃仍由路径材质表单独指定）。当厚度与粗糙度均为 `0` 时，玻璃沿同一相机子样本读取后方线性颜色，按底色、非金属份额与 Fresnel 透射叠加表面直接照明和自发光。

![同机位车窗对照，左图为基础材质，右图为光滑薄透射](images/car-concept-thin-transmission.png)

- 在通用预览自动取景下拾取 Car Concept 的 `(395, 275)`，会命中挡风玻璃，显示 **glTF transmission** 为 `1` 且 **Transmitted background** 给出座椅传入的线性 RGB；拾取 `(314, 306)` 的 4 个子样本全部命中雨刷。

## 磨砂玻璃与彩色投影

**TransmissionTest** 的三行依次展示光滑透射、粗糙透射与带金属度的透射材质；四列从左到右依次为均匀透射、均匀透射 + 覆盖遮罩、透射贴图、透射贴图 + 覆盖遮罩。最右列开孔直接露出背景、蓝色材质继续透光，幕布上的彩色投影也能清晰区分两种区域（模型由 Adobe 提供，CC0 许可，[模型说明](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/TransmissionTest)）。

![TransmissionTest 三行材质球透出的棋盘格与彩色投影](images/transmission-test.png)

- **重拍参数**：沿用通用预览灯组并设 `scene.ground = false`，将 `[camera]` 替换为以下参数以复现资产自带的 `render_camera`：
  ```toml
  [camera]
  auto_frame = false
  position = [-0.07675539702177048, 0.3394200801849365, 1.802846074104309]
  target = [-0.11526571024334285, 0.19903196081899857, 0.813498748018537]
  up = [-0.0054605596134611745, 0.990096548758427, -0.14028188175178194]
  vertical_fov_degrees = 34.515876027228366
  ```
- **独立夹具验证**：[条纹夹具](../tests/fixtures/frosted-stripes.gltf) 单独验证磨砂滤波与彩色投影；`blend_layers` 回归核对双层重叠玻璃的投影衰减以及磨砂条纹的整图与拾取一致性。

## 两个 glTF 标志球

**CompareIor** 将两个共用透射贴图的球置于棋盘格前方：左球为默认 IOR `1.5` 与零厚度薄壳，棋盘格保持原尺度；右球指定厚度 `1` 与 IOR `2.42`，折射位移使棋盘格在球内明显放大。[模型与标志署名](../assets/README.md#gallery-image-credits)

![CompareIor 的薄壳球与厚玻璃球，绿色标志后的棋盘格尺度不同](images/compare-ior.png)

- **重拍与拾取**：沿用通用预览灯组与画幅，设 `scene.ground = false`、`camera.auto_frame = false`、`position = [0, 0, 3]`、`target = [0, 0, 0]`、`up = [0, 1, 0]`、`vertical_fov_degrees = 32`。拾取右球 `(580, 187)` 可读到透射率约 `0.996`、IOR `2.42`、网格厚度 `1`。

## 棋兵的厚玻璃

固定 IOR `1.5` 单独观察厚度影响：左图将厚度置零，球顶左上方的棋盘格边线笔直穿过；右图恢复黑棋兵材质原始厚度 `0.22`，边线向内弯折、金色底座随之偏移。青绿色来自界面底色（模型未设置衰减距离，不产生体积吸收）。

![同一黑棋兵的两次光栅渲染，左为零厚度，右为模型原始厚度](images/chess-pawn-volume.png)

- **拾取与重拍**：通用预览打开 A Beautiful Game 后拾取 `(452, 370)` 可读到 IOR `1.5`、网格厚度 `0.22`。重拍近景时关闭主灯阴影，将画幅设为 `560×400`，关闭自动取景，并配置：
  ```toml
  [camera]
  auto_frame = false
  position = [0.03467629620603227, 0.16932758928835392, 0.009571823175870894]
  target = [-0.03132370379396773, 0.07032758928835392, 0.0935718231758709]
  vertical_fov_degrees = 23
  ```
- **体积吸收回归**：运行 `ctest --preset release-local -R blend_layers --output-on-failure` 可单独验证[玻璃板夹具](../tests/fixtures/volume-slab.gltf)（IOR `2`、线性 G 通道厚度贴图、非均匀缩放与有限衰减距离）的正入射 RGB、背景横向位移及整图/拾取一致性。[折射与吸收公式](rendering.md#gltf-玻璃的透射与折射)

## 六模型同机位验收

首页六模型拼图均基于[通用模型预览](../scenes/lighting/model-preview.toml)（自动取景、地面、`800×600`、`2×2 SSAA`、种子 `7`、Reinhard；拼图仅对最终帧裁切、缩放并加标题）。将同一配置分别在接入透射前的 `8b1aaf9` 与完成厚玻璃后的 `97c592b` 上渲染，统计整幅 RGB8 发生变化的像素数：

| 模型 | 变化像素 / 480,000 | 原画幅观察点 |
| --- | ---: | --- |
| **Car Concept** | `18,848` | 挡风玻璃 `(395, 275)` 由 RGB8 `(190, 189, 188)` 变为透出红色座椅的 `(114, 35, 29)`；雨刷 `(314, 306)` 两次均为 `(23, 22, 22)` |
| **A Beautiful Game** | `2,707` | 黑兵球顶 `(452, 370)` 由 `(127, 150, 143)` 变为 `(35, 40, 28)`；仍拾取到球顶，4 个子样本向下折射偏移 `2.30～5.16` 像素读取背景 |
| **其余四个模型**（Plant / Rusty Car / CCity / Damaged Helmet） | 每张 `0` | 四张基线均逐像素复现。植物图拍摄于叶背漫透射与萤火虫动画接入之前。 |

![同机位裁切，上排为概念车车窗，下排为棋兵，左列为接入透射前，右列为接入厚玻璃后的结果](images/gltf-glass-comparison.png)

在 `264a6af` 上按归档配置重新出图，六模型、十二球、双球与棋兵两档厚度共十张原帧的 RGB8 均逐像素一致。用当前版本复现这组基线中的植物时，在 `[scene]` 中设置 `disabled_light_nodes = [3, 14]`，并在 `[render]` 中设置 `diffuse_transmission = false`，即可重放拍摄六图时的灯光和材质。

## 可预览的几何与材质

- **几何与切线**（[网格导入](../src/io/gltf/mesh.cppm)）：
  - 支持 `TRIANGLES`、`TRIANGLE_STRIP` 与 `TRIANGLE_FAN`，导入时统一展开为三角形列表。
  - 网格实例可以随节点动画平移、旋转或缩放。带蒙皮的网格节点或带 morph target 的图元会在加载时报错，即使模型只用固定权重变形。
  - 缺少 `NORMAL` 属性时，加载器按相邻三角形面积加权生成平滑顶点法线（注意：glTF 2.0 规范对此约定逐面平面法线，共享顶点的折面外观会略有不同，见 [glTF 几何规范](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#meshes-overview)）。
  - 法线贴图优先使用自带 `TANGENT`；缺失时按法线贴图所选 UV 集自动生成 MikkTSpace 切线。
- **纹理与可见性**（[纹理变换](../src/io/gltf/texture_transform.cppm) · [纹理过滤](../src/texture.cppm) · [材质可见性](../src/io/gltf.cpp)）：
  - 每个贴图槽独立选择 `TEXCOORD_0` / `TEXCOORD_1`、采样器与 `KHR_texture_transform`（按缩放 → 旋转 → 平移顺序变换坐标）。
  - 底色与自发光按 sRGB 解码到线性空间；金属度、粗糙度、AO 与法线贴图保持线性读取（法线 Mipmap 降采样后自动重新单位化）。
  - 光栅片元用精确解析屏幕导数选择 Mip 层级；当前路径命中固定采样第 0 层。
  - `OPAQUE` 与通过阈值的 `MASK` 参与主可见性；光栅与混合模式在最近的不透光表面前方逐像素排序，合成透射与 `BLEND` 层。`doubleSided` 同时作用于相机与投影面，体积边界按正面入射计算一次烘焙厚度。

| 扩展 | 在预览中观察到的效果 |
| --- | --- |
| `KHR_texture_transform`、`KHR_materials_emissive_strength` | 每个纹理槽独立变换 UV，自发光可在线性空间超过 1。 |
| `KHR_materials_transmission`、`KHR_materials_ior`、`KHR_materials_volume` | 在 `raster` / `hybrid` 中计算薄片透射、屏幕空间折射和体积吸收。Cornell 场景使用 TOML 配置的路径电介质。 |
| `KHR_lights_punctual`、`KHR_materials_diffuse_transmission` | 导入节点点灯，并可用背面入射光照亮薄叶片。方向光和矩形灯可由 TOML 提供。[动画场景](fireflies.md) |
