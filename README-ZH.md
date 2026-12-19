# ColorBalance — AviSynth+ / VapourSynth 色彩平衡滤镜

一款模仿 GIMP「颜色 / 色彩平衡」工具的双宿主滤镜。两端共享纯 16bit 平面 YUV/RGB 核心（`src/cb_core.cpp`）：AviSynth+ 前端包裹层自动完成任意输入位深/打包格式的归一化与还原；VapourSynth 前端通过内置 `resize.Point` 把非 16bit 输入转到同一 16bit 工作格式处理后再还原。此滤镜的原始作者是 [Gavino](https://forum.doom9.org/member.php?u=141297)，并以 zip 文件的形式发布在 [Doom9 论坛帖子](https://forum.doom9.org/showthread.php?t=139361) 中。

- English: [README.md](README.md)
- 运行环境：Avisynth+ 3.x x64；VapourSynth API R4（需内置 `resize` 插件）
- 构建：MSVC x64 + C++17；单个 DLL 同时导出双宿主入口（也支持仅 AVS / 仅 VS 构建）
- 插件仅导入 `KERNEL32.dll`，无 VC++ 运行时依赖；AviSynth+ 核心 ABI 要求 MSVC（MinGW 构建不兼容）

## 相比原版（v0.26，Gavino / Mikeytown2）的改动

| 方面             | 原版 v0.26                    | 本实现 v0.9                                                                                               |
|----------------|-----------------------------|--------------------------------------------------------------------------------------------------------|
| 支持格式           | 仅 8bit RGB24/RGB32          | 8/10/12/14bit 平面 YUV 420/422/444、平面 RGB/RGBA、打包 YUY2/RGB24/RGB32/RGB48/RGB64，处理后还原为原格式                 |
| 色彩空间           | 仅 RGB 直接 LUT                | YUV↔RGB 全程 16bit 定点转换；BT.601 / BT.709 / BT.2020nc                                                      |
| 矩阵/范围          | 无                           | matrix、range 参数；auto 模式逐帧读取 _Matrix / _ColorRange 帧属性                                                  |
| RGB keep_luma  | 整数 GIMP HSL 往返（已知舍入/回绕 bug） | 新版 GIMP / FFmpeg vf_colorbalance 浮点亮度保持（H/S 取调整后像素、L 取原始像素）                                            |
| 降位抖动           | 无（使用 8bit）                | dither 参数（0 无 / 1 有序 / 2 Floyd-Steinberg）                                                              |
| 16bit 输出       | 无（`highcolor` 未完成）          | out_sixteen_bit 参数，直接返回内核 16bit 平面 clip                                                               |
| 帧属性            | 无                           | AviSynth+ 用 `copyFrameProps` 透传；VapourSynth 用 `newVideoFrame(..., propSrc, core)` 自动复制全部属性（含 `_Alpha`） |
| 平台             | x86 / Avisynth 2.5-2.6      | 仅 x64 / Avisynth+ 3.x 与 VapourSynth API R4                                                             |
| VapourSynth 支持 | 仅 AviSynth                  | VapourSynth API v4 `colorbalance.ColorBalance`                                                        |

**拒收格式（报错）**
- Gray `Y8/Y16`
- `YUVA420/422/444P16`
- 32bit 浮点
- VapourSynth：
  - 特殊 YUV 布局
  - 特殊 RGB 布局（Alpha 通道透传）

**排除行为：应交给 `z_ConvertFormat` / `fmtconv`**
- 色域转换（Bt.709 与 Bt.2020）
- HDR 传输函数（PQ/HLG）
- 线性光混合

## 参数

```
ColorBalance(clip, rs, gs, bs, rm, gm, bm, rh, gh, bh,
             keep_luma, curve_mode, matrix, range, dither, out_sixteen_bit, opt)
```

| 参数                | 类型     | 默认      | 说明                                                                                                                                                    |
|-------------------|--------|---------|-------------------------------------------------------------------------------------------------------------------------------------------------------|
| `clip`            | —      | 隐式赋值    | 视频源                                                                                                                                                   |
| `rs gs bs`        | float  | `0.0`   | 阴影：青 - 红 / 品红 - 绿 / 黄 - 蓝（-100..100）                                                                                                                  |
| `rm gm bm`        | float  | `0.0`   | 中间调，同上                                                                                                                                                |
| `rh gh bh`        | float  | `0.0`   | 高光，同上                                                                                                                                                 |
| `keep_luma`       | bool   | `true`  | 亮度保持。YUV：Y 平面原样拷贝；RGB：GIMP/FFmpeg 浮点 HSL 亮度保持                                                                                                         |
| `curve_mode`      | string | `gimp`  | gimp 为 GIMP 传递曲线（默认）；cinepaint 为 CinePaint 风格；大小写不敏感，其他值报错                                                                                            |
| `matrix`          | string | `auto`  | 601 / 709 / 2020（2020nc）/ auto；大小写不敏感，容忍 bt.709、Rec709 等别名。auto 读 _Matrix：1 转 709，5/6 转 601，9 转 2020nc；2（unspecified，ffms2/LSMASH 常见）与缺失均回退 709；其他值报错 |
| `range`           | string | `auto`  | auto / full / limited（别名 pc/tv/video/mpeg/jpeg）。auto 读 _ColorRange：0 转 full，1 转 limited；缺失回退 limited                                                  |
| `dither`          | int    | `1`     | 仅降位生效：0 无 / 1 有序 / 2 Floyd-Steinberg；越界报错                                                                                                             |
| `out_sixteen_bit` | bool   | `false` | true 时直接返回 16bit 平面 clip（YUV420/422/444P16、RGBP16、RGBAP16），跳过降位深与打包还原；升位步骤携带解析后的范围，输出保留 `_ColorRange`（limited 仍为 limited），RGB 标记为 full                                                                  |
| `opt`             | int    | `0`     | SIMD 级别：`0` CPU 支持的最高级别 / `1` 标量 C / `2` AVX / `3` AVX2；CPU 不支持的级别回退到次一级，AArch64 上除 `1` 外均为 NEON。所有级别输出逐像素一致；越界报错 |

### VapourSynth 支持

同 DLL 可由 VapourSynth API R4 加载，提供插件 ID `colorbalance.ColorBalance`、命名空间 `colorbalance` 与函数 `ColorBalance`。参数名使用蛇形命名，默认值与语义同 AviSynth+，用法见下文示例。

- **输入/输出：** 默认保持输入格式与位深；非 16bit 转换经由内置 `resize.Point` 链完成；`dither` 0/1/2 映射为 resize 的 `none`/`ordered`/`error_diffusion`（升位恒用 `none`）。YUV 的显式 `range` 传递为 `range_in_s`/`range_s`；`range="auto"` 让 `resize` 逐帧读取 `_ColorRange` 属性。
- **行为：** RGB 平面顺序为 VapourSynth 标准的 `0=R, 1=G, 2=B`；Alpha 经 `_Alpha` 帧属性保留；`keep_luma`、逐帧 `_Matrix`/`_ColorRange` 解析与全部数学运算与 AviSynth+ 前端逐位共用。滤镜运行在 `fmParallel`。

### 示例

```aviscript
LoadPlugin("ColorBalance.dll")

# 全默认：auto 矩阵/范围、亮度保持、有序抖动
ColorBalance(clip)

# 命名参数写法（参数名见签名）
ColorBalance(clip, rm=50.0, matrix="709", range="limited")

# 显式 BT.709 + limited，中间调加绿
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", "709", "limited")

# 显式 BT.2020 full、无抖动、直接输出 16bit RGBP16/RGBAP16
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", "2020", "full", 0, true)
```

```python
# VapourSynth API R4 等价写法
import vapoursynth as vs
core = vs.core
core.std.LoadPlugin(path=r"ColorBalance_x64.dll")
clip = core.std.BlankClip(format=vs.YUV420P16, width=1280, height=720)
out = core.colorbalance.ColorBalance(clip, rm=50.0, matrix="709", range="limited")
out.set_output()
```

更多用例见 `ColorBalanceExample.avs`（AviSynth+）与 `ColorBalanceExample.vpy`（VapourSynth）。

## 编译

使用 [Meson](https://mesonbuild.com)（`pip install meson ninja`）与 C++17 编译器：Windows 用 MSVC，Linux / macOS 用 GCC 或 Clang。单个插件文件同时包含两个宿主的入口。

```
meson setup build
meson compile -C build
meson test -C build
```

- Windows：`build.bat` 以 MSVC 与静态运行库执行上述步骤（`meson setup build --vsenv -Db_vscrt=mt`），生成 `build\ColorBalance.dll`（x64 或 ARM64，取决于 Visual Studio 环境）
- Linux / macOS：`build/libColorBalance.so` / `build/libColorBalance.dylib`
- `-Dhosts=avs` 仅 AviSynth+ 入口（`CB_ENABLE_VS=0`），`-Dhosts=vs` 仅 VapourSynth 入口（`CB_ENABLE_AVS=0`，无需 AviSynth 头文件）；默认 `both` 同时导出 `AvisynthPluginInit3` 与 `VapourSynthPluginInit2`
- Windows ARM64 构建仅包含 VapourSynth 入口：AviSynth+ 3.7.5 头文件不支持该平台（`avs/config.h`）
- 两个宿主的头文件已随仓库提供（`avisynth.h`、`avs/`、`vapoursynth/`），保证可复现构建
- VapourSynth 的 Python wheel：`pip wheel .`（meson-python）；插件安装到 `site-packages/vapoursynth/plugins`，由 VapourSynth PyPI 包自动加载

### 发布构建

`.github/workflows/build.yml` 在 GitHub Actions 上为 Windows x64、Windows ARM64、Linux x86_64、Linux aarch64（均为 manylinux_2_28）与 macOS arm64 构建、测试并打包。每个平台生成一个 wheel（`vapoursynth_colorbalance-<version>-py3-none-<platform>.whl`）和一个仅含插件文件的 zip（`ColorBalance-<version>-<platform>.zip`）；推送 `v*` 标签时两者会附加到 GitHub release。

### SIMD

| 平台     | 级别                              | 选择方式            |
|----------|-----------------------------------|---------------------|
| x86-64   | AVX、AVX2（旧 CPU 使用标量代码）  | 运行时按 CPU 检测   |
| AArch64  | NEON                              | 始终启用            |

所有级别的输出与标量代码逐像素一致；`opt=1` 可选择标量代码用于对比。`meson test` 在构建机器上验证这一点，并将标量输出与固定摘要比较，因此各平台和编译器的结果相同。为此禁用了浮点收缩（FMA）。

**AviSynth+ 测试程序（可选）**
```
cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp src\cb_core.cpp src\cb_simd.cpp src\cb_x86_avx.cpp src\cb_x86_avx2.cpp /Fe:TestHarness2.exe /link avisynth.lib
TestHarness2.exe build\ColorBalance.dll
```
> 可选；需要本目录下的 `avisynth.lib`（由 `avisynth.def` 生成）

**VapourSynth 测试程序（可选）**
```
python TestVSConsistency.vpy build\ColorBalance.dll
```
> 需要 Python、VapourSynth API R4、numpy，以及用于跨宿主对比的内置 `AvsCompat` 插件

## 测试

### AviSynth+ 测试程序（TestHarness2.cpp，273 项）

对 Avisynth+ 真实核心做端到端验证，覆盖：

- 数值精确性：16bit 各布局与 8bit 打包恒等往返（容差 ≤±2 LSB，全部 65536 个中性灰码值 ≤±1），RGB48/RGB64 精确一致；参考镜像逐运算对比（容差 0）
- `keep_luma`：YUV 的 Y 平面恒等、RGB HSL L 保持、achromatic 分支
- 参数解析与报错：矩阵/范围别名、非法值、显式参数覆盖帧属性、auto 回退规则
- 包络层：输出格式/位深与输入一致、`out_sixteen_bit`、帧属性透传、`dither` 接受与越界报错、拒绝项、`curve_mode` 实例隔离性

### VapourSynth 测试脚本（TestVSConsistency.vpy，1394 项检查）

对刚构建的 `ColorBalance_x64.dll` 运行 `python TestVSConsistency.vpy`：

- 跨宿主 16bit 输出逐像素一致（容差 0）：覆盖各布局、`keep_luma`、`curve_mode`、矩阵/范围各组合
- 位深归一化（对比显式 `resize.Point` 链）、`_Matrix`/`_ColorRange`/自定义属性处理、`dither` 与 16bit 输出参数、RGB 平面顺序及非法输入报错

交叉测试说明：

- `AvsCompat` 不转发 VS 帧属性且未实现 `ConvertBits`，故 `auto` 参数用例对比的是 AviSynth 传入等价显式参数的结果（AviSynth 自身的属性解析由 `TestHarness2.cpp` 覆盖）
- `AvsCompat` 把 AviSynth 的 RGB 访问器映射到 VS 平面 `2,0,1`，测试在调用 AviSynth 前后旋转 RGB

### SIMD 与平台测试（`test/`）

- `test/test_core.cpp`（`meson test`）：无需宿主。各种布局（4:4:4、4:2:2、4:2:0、RGB；奇数尺寸、码值边界、近灰像素、全部矩阵/范围组合、`keep_luma` 开与关）的随机 16bit 帧分别经过标量代码与每个 SIMD 级别，逐字节比较（含行填充）；标量输出的摘要与固定值比较。`test_core --bench` 在 1920x1080 帧上为各级别计时
- `test/test_vs.py [插件]`：VapourSynth，8/10/16bit YUV 与 RGB；`opt=0/2/3` 对比 `opt=1`，格式处理与拒绝项。CI 中针对已安装的 wheel 运行
- `test/test_avs.py 插件 avs2yuv64.exe`：通过 AviSynth+ 做同样的对比（Windows，用 avs2yuv 渲染）

## 文件说明

| 文件                                                      | 说明                                                                          |
|---------------------------------------------------------|-----------------------------------------------------------------------------|
| `src/cb_core.h` / `src/cb_core.cpp`                     | 宿主无关 16bit 核心：矩阵/定点运算、LUT、HSL 亮度保持、参数解析、按 stride 的像素循环 |
| `src/cb_avs.cpp`                                        | AviSynth+ 前端：归一化包裹层、帧属性解析、`AvisynthPluginInit3`                             |
| `src/cb_vs.cpp`                                         | VapourSynth API v4 前端：参数解析、内置 `resize.Point` 链、帧处理、`VapourSynthPluginInit2` |
| `src/cb_simd.h` / `src/cb_simd.cpp`                     | SIMD 内核接口、CPU 检测与级别选择                                                          |
| `src/cb_x86_kernel.inl`、`src/cb_x86_avx.cpp`、`src/cb_x86_avx2.cpp` | x86-64 行内核：同一源码分别构建为 AVX 与 AVX2                                    |
| `src/cb_neon.cpp`                                       | AArch64 NEON 行内核                                                                      |
| `meson.build`、`meson_options.txt`、`pyproject.toml`      | 构建与 Python wheel 定义                                                                 |
| `.github/workflows/build.yml`                           | CI：为五个平台构建、测试并打包                                                             |
| `test/`                                                 | SIMD 级别的核心、VapourSynth 与 AviSynth+ 测试                                             |
| `ColorBalance_old.cpp`                                  | 原版 v0.26 源码，仅作参考，不参与构建                                                      |
| `avisynth.h` / `avs`                                    | Avisynth+ 3.7.5 头文件及其依赖                                                     |
| `ColorBalance_orig_32bit.dll`                           | 原版 32bit DLL（对比用）                                                           |

---

## 完整修改总结

见 [Summary-ZH.md](Summary-ZH.md)

## 许可和署名

1. 本项目引用的原版 ColorBalance 项目使用了 GPL-2.0 许可，因此本项目同样使用 GPL-2.0 许可
2. 本人并不自认为本项目的作者，本项目的代码主要由人工智能模型 Qwen4-35b-a3b-Ukisai-GSQ-RCQ-IQ3_s 进行编写（vibe coding）
3. 本人主要负责规划、文档编写、研究和测试，没有编写代码

### 贡献者

[Selur (hybrid@selur.de)](https://github.com/Selur)
- SIMD 优化
- 速度测试
- GitHub Actions 编译指令
- Meson 构建指令
- Python wheel 打包
- Windows ARM64 支持（仅构建 VapourSynth 入口）
