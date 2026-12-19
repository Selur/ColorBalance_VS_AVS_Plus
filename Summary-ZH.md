# ColorBalance 项目总结

## 方向变化与决策

| #  | 原计划                                                                               | 最终调整                                                                                                                                                                                                                                                                                                 | 原因                                                                                                  |                                                                                                                             |                                        |
|----|-----------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------|----------------------------------------|
| 1  | x86 + x64 双构建                                                                     | 仅 x64，`ColorBalance_x86.dll` 已删除                                                                                                                                                                                                                                                                     | 因兼容问题决定放弃 32 位；且本机无任何 32 位 Avisynth 可验证                                                             |                                                                                                                             |                                        |
| 2  | MinGW 工具链（msys2 g++）                                                              | MSVC（VS 2022 Community，MSVC 14.44，已安装无需新装）                                                                                                                                                                                                                                                           | 官方 avisynth.dll 是 MSVC 构建：AVS_Linkage 成员函数指针 8 字节（MSVC PMF ABI）vs MinGW 16 字节（Itanium ABI），跨工具链必然崩溃 |                                                                                                                             |                                        |
| 3  | master 头文件（接口 v15）                                                                | v3.7.5 标签头文件（与已装核心匹配），master 备份于 hdr_master/                                                                                                                                                                                                                                                         | master 与 3.7.5 核心 vtable/枚举不一致；v15 环境创建直接返回 NULL                                                    |                                                                                                                             |                                        |
| 4  | 含 IsFloatSample() 排除检查                                                            | 移除该检查                                                                                                                                                                                                                                                                                                | 3.7.5 头文件无此 API（V15 才引入）；16 位整数检查已足够                                                                |                                                                                                                             |                                        |
| 5  | 计划文件指定代码                                                                          | v0.4 按 FFmpeg（libswscale/libavutil）系数；v0.5 第三步改为 `ITU-R BT.601/BT.709/BT.2020nc` 的 (Kr, Kg, Kb) 推导 16.16 定点系数                                                                                                                                                                                        | 第三步要求矩阵通用化并消除 8bit 截断；系数直接来自标准常量，便于新增矩阵                                                             |                                                                                                                             |                                        |
| 6  | 核心代码行为                                                                            | 插件/harness 的 PVideoFrame 一律 const 引用传参                                                                                                                                                                                                                                                               | 新核心 GetWritePtr(PLANAR_G/Y) 有可写性检查（refcount==1），按值拷贝 AddRef 会返回 NULL 导致崩溃                           |                                                                                                                             |                                        |
| 7  | 未预见                                                                               | ProcessYUV444 补 keep_luma 的 Y 平面拷贝                                                                                                                                                                                                                                                                   | 端到端测试发现的真实 bug（420/422 有、444 漏）                                                                     |                                                                                                                             |                                        |
| 8  | harness 直接链接核心                                                                    | `avisynth.lib` 由 `avisynth.def` 生成                                                                                                                                                                                                                                                                   | lib.exe 无法直接读 System32 的 `avisynth.dll`（LNK1107）                                                    |                                                                                                                             |                                        |
| 9  | 计划文件指定代码                                                                          | 新增可选 range 参数，同时保留旧 coring 布尔参数语义                                                                                                                                                                                                                                                                    | 需要自动读取 _ColorRange，又不能破坏既有脚本中显式 coring=true/false 的行为                                               |                                                                                                                             |                                        |
| 10 | 计划文件指定代码                                                                          | matrix 省略时默认 auto；range 省略且 coring 也省略时默认 auto                                                                                                                                                                                                                                                       | 让未指定元数据的脚本自动读取 _Matrix/_ColorRange；显式旧参数调用仍保持原行为                                                    |                                                                                                                             |                                        |
| 11 | 计划文件指定代码（第四步）                                                                     | 包络层全部放在 `ColorBalance::Create()`，ColorBalance 类本身保持纯 16bit GenericVideoFilter                                                                                                                                                                                                                        | 核心零改动、MT_NICE_FILTER 不受影响；对外“输入什么位深/打包，输出就是什么”                                                      |                                                                                                                             |                                        |
| 12 | 计划文件把降位抖动写死为 dither=0                                                             | 新增可选 dither 参数（-1 无/0 有序/1 Floyd-Steinberg，默认 0），并按命名参数调用 ConvertBits，老核心自动回退到默认抖动                                                                                                                                                                                                                   | 按计划“有需要也可以做成可选参数”；命名参数避免各版本 ConvertBits 参数顺序/类型差异（本核心 dither 为 int，传 bool 会报类型错误）                   |                                                                                                                             |                                        |
| 13 | 计划文件指定代码（第五步 Fix #1：移植原版 v0.26 整数 HSL）                                            | RGB keep_luma 亮度保持改用新版 GIMP/FFmpeg vf_colorbalance 浮点算法（用户提供参考代码），不移植原版整数 HSL 往返                                                                                                                                                                                                                     | 原版整数算法有已知舍入/回绕 bug；浮点归一化版本对恒等变换数学上精确往返                                                              |                                                                                                                             |                                        |
| 14 | 第六步将 `ColorBalance.cpp` 拆为 `src/cb_core.{h,cpp}`+`src/cb_avs.cpp`+`src/cb_vs.cpp` | 单个 MSVC x64 DLL 同时导出 `AvisynthPluginInit3` 与 `VapourSynthPluginInit2`；AVS 代码迁入 `src/cb_avs.cpp`，源代码不再是 `ColorBalance.cpp`；核心循环用 `PlaneRO`/`PlaneRW` 泛化并钳位奇数尺寸                                                                                                                                        | 符合计划目录结构与双入口单 DLL 目标；AVS 既有行为保持 278/278                                                             |                                                                                                                             |                                        |
| 15 | 第六步 VS 非 16bit 转换使用内置 `resize` 插件                                                 | 通过 `vsapi->getPluginByID`/`vsapi->invoke` 串联 `com.vapoursynth.resize` 的 `Point`；不写自定义位深转换代码。`dither` `0/1/2` 映射 `"none"`/`"ordered"`/`"error_diffusion"`（升位恒为 `"none"`）；YUV 仅在显式固定范围时传 `range_in_s`/`range_s`，否则由 resize 逐帧读取 `_ColorRange`                                                          | 按用户澄清复用内置 `resize` 并按计划映射参数；避免重复实现转换/抖动逻辑                                                           |                                                                                                                             |                                        |
| 16 | 第六步 VS RGB 平面顺序与 Alpha                                                            | VS 前端直接按标准平面 `0=R, 1=G, 2=B` 读写；Alpha 通过帧属性复制（`_Alpha`）保留。实测本机 `AvsCompat` 把 AviSynth 的 RGB 访问器映射到 VS 平面 `2,0,1`，因此仅交叉测试在调用 AviSynth 前后旋转 RGB，并单独断言 VS 插件直接平面语义                                                                                                                                      | 符合计划规定与 VapourSynth 约定；避免把测试环境 workaround 写进插件                                                      |                                                                                                                             |                                        |
| 17 | 第六步 VS 参数与属性                                                                      | 保留插件 ID `com.github.colorbalancefilter.colorbalance`、命名空间 `colorbalance`、函数 `ColorBalance`、版本 `1.0`；同时接受 `out_sixteen_bit` 与 `outSixteenBit`（同时给出且不一致时报错）；保留 `coring` 回退；拒绝非有限调整值；逐帧解析 `_Matrix`/`_ColorRange`，错误通过 `setFilterError` 上报；`newVideoFrame(..., propSrc, core)` 复制全部属性；滤镜模式 `fmParallel` | 保留旧兼容性同时提供蛇形命名，安全逐帧报错并自动保留属性/Alpha                                                                  |                                                                                                                             |                                        |
| 18 | 第六步构建配置                                                                           | `build.bat [both                                                                                                                                                                                                                                                                                     | avs                                                                                                 | vs]` 用 `CB_ENABLE_AVS`/`CB_ENABLE_VS` 宏与 `/std:c++17`；VS API v4 头文件随仓库放在 `vapoursynth/`；默认产物 `ColorBalance_x64.dll` 同时导出双入口 | 默认双宿主构建、可复现 VS 头文件，并已分别验证仅 AVS/仅 VS 构建 |

---

## 当前兼容性

### 前端

**Avisynth+**
- Avisynth+ 3.7.5 x64
  - 测试环境创建从 header 接口版本向下探测，测试文件要求 v8+ 以验证帧属性
  - 插件仅导入 `KERNEL32.dll`，无 VC++ 运行时依赖
- 帧属性接口
  - 按 v8 探测
  - 旧核心上跳过 copyFrameProps
  - auto 模式读不到属性时按规则回退
    - matrix→BT.709，range→coring 参数
- 位深/打包转换依赖核心自带函数：
  - `ConvertBits, ConvertToYUV422, ConvertToPlanarRGB/RGBA, ConvertToYUY2, ConvertToRGB24/32/48/64`
  - 缺失时报明确错误（Avisynth+ 3.x 均具备）
- 放弃支持 32bit Avisynth
  - MinGW 构建的插件与官方 MSVC 核心互不兼容（ABI 冲突）

**VapourSynth (API R4)**
- 插件 ID `com.github.colorbalancefilter.colorbalance`
  - 非 16bit 输入/输出要求内置 `resize` 插件
- 输入
  - 8–16bit 整数平面 YUV420/422/444 与 RGB（3 平面）
  - 拒绝灰度、浮点、YUVA/非 3 平面布局及其他 YUV 布局（如 YUV411/410/440）
  - Alpha 通过 `_Alpha` 帧属性承载并由帧属性复制保留
- 输出
  - 格式/位深与输入一致
  - 16bit 输入或 `out_sixteen_bit=true`/`outSixteenBit=true` 返回 16bit 平面工作 clip
  - 非 16bit 升/降位串联内置 `resize.Point`
  - `dither` `0/1/2` 降位深时映射 `"none"`/`"ordered"`/`"error_diffusion"`，升位深用 `"none"`。
- YUV 显式指定 `range`/`coring`
  - 把 `range_in_s`/`range_s` 传给 `resize`
  - `range="auto"`（默认）则不传——`resize` 逐帧读取 `_ColorRange`
- 矩阵/范围自动解析与全部数学运算与 AviSynth+ 共用 `src/cb_core.cpp`
- 所有帧属性（`_Matrix`、`_ColorRange`、`_Alpha`、自定义属性）由 `newVideoFrame(..., propSrc, core)` 复制
- `auto` 模式下不支持的 `_Matrix`/`_ColorRange` 通过 `setFilterError` 报错
- 滤镜运行在 `fmParallel`；状态创建后只读
- RGB 平面顺序为 VapourSynth 格式 `0=R, 1=G, 2=B`
- 参数为蛇形命名并接受 `outSixteenBit` 别名（同时给出则报错）

### 格式兼容性

核心只处理 16bit 平面；包络层负责位深/打包压缩格式（Packed YUV/RGB）转换

**像素格式**
- 16bit：`YUV420P16/YUV422P16/YUV444P16/RGBP16/RGBAP16`（A 平面直接拷贝）
- Planar RGB/RGBA 的 `keep_luma=true` 生效（v0.7 修复）：
  - 新版 GIMP/FFmpeg vf_colorbalance 浮点 HSL 亮度保持；YUV 路径沿用 Y 平面原样拷贝
- 8/10/12/14bit 平面 YUV 420/422/444 与平面 RGB/RGBA：自动升到 16bit 处理，再降回原深度
- 打包格式：YUY2（转 YUV422 平面）、RGB24/RGB48（转平面 RGB）、RGB32/RGB64（转平面 RGBA），处理完还原为原打包格式
- 输出位深与打包格式与输入一致（测试逐项校验 BitsPerComponent() 与 pixel_type）
- 可选 `outSixteenBit`（默认 false，v0.7）：
  - true 时直接返回内核 16bit 平面 clip，跳过降位深与打包还原（但 RGB48/RGB64 输入同样返回 RGBP16/RGBAP16）
- 各平面 pitch 值分别取自 `GetPitch()`，不复用 Y/R 平面 pitch
- 报错拒绝（ThrowError）：
  - 灰度 Y8/Y16、YUVA420/422/444P16、32bit float（RGBPS 等）
  - YUV 仅接受 420/422/444 布局，拒收其它结构

**转换矩阵/范围**
- BT.601、BT.709、BT.2020nc（非恒定亮度）
  - matrix 支持 601、709、2020/2020nc、auto
  - 大小写不敏感
  - 容忍 bt.709、Rec709、BT-2020nc 等别名
  - 拒收未知值
- matrix=auto：
  - 读取帧属性 `_Matrix`
  - 1 → BT.709
  - 5/6 → BT.601
  - 9 → BT.2020nc
  - 2（unspecified，ffms2/LSMASH 常见）与属性缺失同样回退 BT.709
  - 拒收未知值
- range（可选）：
  - auto、full、limited
  - 接受 pc/tv/video/mpeg/jpeg 等别名
  - auto 读取 _ColorRange：
    - 0 → full
    - 1 → limited/TV
    - 拒收其它值
- 旧参数兼容：
  - 显式 `coring=true`/`false`
  - 仍表示 limited/full；显式 coring 存在时优先作为 range 回退值；coring 与 range 都省略时使用 range=auto（属性缺失回退 limited）。
- limited/TV 范围钳位：
  - Y 16~235, UV 16~240（16bit: 4096~60160/4096~61440）
  - full 0~65535
- 输出帧由 copyFrameProps 透传 _Matrix、_ColorRange 及其他帧属性（接口 v8+）
- 升/降位由 ConvertBits 继续透传

---
## 处理行为与技术边界

### 降位抖动与范围传递

- **dither（可选，int）**
  - `-1`：无抖动。
  - `0`：有序抖动（默认，速度快、帧间稳定）。
  - `1`：Floyd-Steinberg 误差扩散。
  - 仅降位深时生效，升位深不抖动；越界值（如 `7`）报错。
  - 第五步起无条件显式传给 `ConvertBits`（包括 `-1`），不再依赖核心默认值。
- **升位深范围处理**
  - 仅 YUV 在 `range` 或 `coring` 明确指定时，通过命名参数传递 `fulls`/`fulld`；RGB 恒为 full。
  - 避免 full range 源按 limited 约定压缩：`255 → 65280` 改为全幅放大 `255 → 65535`。
- **降位深范围处理**
  - 无需显式指定 `range`：`ConvertBits` 输出自带 `_ColorRange`，经核心属性透传后由降位转换自动探测。
- **老核心兼容**
  - 按以下顺序回退：
    1. 命名参数 `dither` + `fulls`/`fulld`。
    2. 仅命名参数 `dither`。
    3. `ConvertBits(clip, bits)`，使用默认抖动。

### 数值精度与资源

- **转换精度**
  - YUV↔RGB 全程采用 16bit 定点往返；444 图案往返误差不超过 ±2，并覆盖全部 65536 个 16bit 中性灰码值。
  - 8bit 输入（YV12/YUY2/RGB24/RGB32）在 in-gamut 数据上的往返误差不超过 ±2。
  - 16bit 打包 RGB48/RGB64 往返精确一致。
- **内存占用**
  - 每实例仅保留 3 张 `uint16_t[65536]` LUT（384 KB）。
  - 6 张曲线表改为构造期临时 `std::vector<double>`，构造完成后释放。
- **系数生成**
  - 矩阵/范围系数在构造函数中根据 `(Kr, Kg, Kb)` 一次性生成。

### 技术边界

- **色彩处理**
  - 仅处理输入原生矩阵/范围内的通道偏色。
  - 不负责 BT.709↔BT.2020 色域转换，也不处理 PQ/HLG/线性光 EOTF 转换；这些操作应交给 `z_ConvertFormat`/`fmtconv`。
- **格式转换**
  - 位深/打包转换仅做同格式往返，不执行色彩空间或其他语义变换。
  - 超出色域（out-of-gamut）像素仍按钳位处理，因此往返不保证恒等。

---

## 构建与测试

- **构建**
  - 命令：`build.bat [both|avs|vs]`，默认 `both`。
  - 使用 MSVC x64 C++17（`/std:c++17 /utf-8`），通过 `CB_ENABLE_AVS`/`CB_ENABLE_VS` 宏选择入口。
  - 默认产出 `ColorBalance_x64.dll`，同时导出 `AvisynthPluginInit3` 和 `VapourSynthPluginInit2`。
  - 支持单独构建 `avs` 或 `vs`；VS-only 不需要 AviSynth 头文件。
  - VS API v4 头文件随仓库提供于 `vapoursynth/`。
- **AviSynth+ 测试**
  - 编译：
    ```bat
    cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp /Fe:TestHarness2.exe /link avisynth.lib
    ```
  - 运行：`TestHarness2.exe ColorBalance_x64.dll`
  - 结果：278/278 项通过。
- **VapourSynth 测试**
  - 运行：`python TestVSConsistency.vpy [path\to\ColorBalance_x64.dll]`
  - 结果：1455 项检查，0 失败。
  - 依赖：numpy、Python VapourSynth API R4，以及用于交叉测试的 AvsCompat。

---

## 分阶段实现记录

第 1-2 步实现已忽略。

### 第三步实现摘要

- **矩阵通用化**
  - 引入 `{kr, kg, kb}` 表与统一正/反变换公式。
  - 新增 BT.2020nc；后续标准矩阵只需增加一行常量。
- **自动元数据**
  - `matrix=auto` 和 `range=auto` 读取 `_Matrix`/`_ColorRange`。
  - 逐帧解析，兼容逐帧变化的元数据。
- **帧属性透传**
  - `GetFrame` 返回前复制输入帧属性。
- **审查与修复**
  - 去除 `RGB16_to_YUV16` 的 8bit 截断。
  - 灰度、YUVA、未知 YUV 布局显式拒绝。
  - 矩阵字符串严格解析。
  - LUT 内存降低至原来的约 1/8。
  - 修正 `TestHarness2` 的 T5/T6 平面宽高参数。

### 第四步实现摘要

- **包络层调整**
  - 在 `Create()` 内完成完整处理流程：
    1. 打包格式转平面。
    2. 升位至 16bit。
    3. 核心处理。
    4. 降回原位深。
    5. 还原打包格式。
  - 核心类保持不变。
- **输入检查**
  - 32bit float、灰度、YUVA 在转换前拒绝，避免无谓的 `ConvertBits` 开销。
- **降位抖动**
  - 新增 `dither` 参数，使用命名参数调用 `ConvertBits`，失败时自动回退。
- **测试调整**
  - 将原来的「8bit 拒绝」行为改为：
    - 输出位深和打包格式与输入一致。
    - 检查往返误差。
  - 新增 `YUY2/RGB24/RGB32/RGB48/RGB64`、8–14bit 平面格式、帧属性透传及 dither 取值等测试。
  - 223 项测试。

### 第五步实现摘要

- **RGB keep_luma 修复**
  - `ProcessPlanarRGB` 增加亮度保持，采用新版 GIMP/FFmpeg `vf_colorbalance` 浮点 HSL 算法（`PreserveLightness16`）：
    - H/S 取调整后像素，L 取原始像素。
    - 使用 `HueToRgb` 重建。
    - `lrintf` 舍入并钳位。
  - 不移植原版 v0.26 整数 HSL（存在已知 bug）。
- **矩阵回退**
  - `_Matrix=2`（unspecified）回退 BT.709，不再报错；其他不支持值仍报错。
- **ConvertBits 调用完善**
  - dither 无条件显式传递（包括 `-1`）。
  - 升位深时将显式 range 转为 `fulls`/`fulld` 命名参数，仅适用于 YUV。
  - 保留老核心回退链。
- **pitch 修复**
  - YUV420/422/444 的 V 平面及 RGB 的 A 平面分别获取自身 `GetPitch()`。
- **参数清理**
  - dither 解析简化为 `AsInt(0)`；签名为 `[dither]i`，`IsBool` 分支不可能触发。
- **新增 outSixteenBit 参数**
  - `args[16]`，默认 `false`。
  - `true` 时直接返回内核 16bit 平面 clip，跳过降位深与打包还原。
- **测试**
  - T4 改为 `keep_luma=false` 纯 LUT 对比。
  - 新增：
    - T19a-d：RGB 亮度保持精确镜像对比、L 保持 ≤1、灰色对称恒等。
    - T20a/b：各格式的 `outSixteenBit`。
  - T15 改为验证 `_Matrix=2` 回退。
  - T18 补充 10/12/14bit 实际取帧。
  - harness 共 274 项，全部通过。

### 第六步实现摘要

- **源码拆分**
  - `src/cb_core.h` / `src/cb_core.cpp`：宿主无关的 16bit 核心，负责：
    - 定点矩阵转换、LUT 构建、`PreserveLightness16`。
    - 返回错误字符串的参数解析。
    - 按 stride 处理 `ProcessYUV`/`ProcessPlanarRGB`。
  - `src/cb_avs.cpp`：AviSynth+ 前端及 `AvisynthPluginInit3`。
  - `src/cb_vs.cpp`：VapourSynth API v4 前端及 `VapourSynthPluginInit2`。
  - 删除根目录过时的 `ColorBalance.cpp`；AVS 行为保持不变（TestHarness2.exe 278/278）。
- **VapourSynth 前端**
  - 支持 8–16bit 整数平面 YUV420/422/444/RGB。
  - 非 16bit 输入通过 `vsapi->getPluginByID(VSH_RESIZE_PLUGIN_ID)`/`vsapi->invoke` 调用内置 `resize.Point` 升至 16bit，使用共享核心处理后再按需降回原格式。
    - `out_sixteen_bit`/`outSixteenBit=true` 或输入已为 16bit 时不降位。
  - dither 映射：
    - `0` → `"none"`
    - `1` → `"ordered"`
    - `2` → `"error_diffusion"`
    - 升位深固定使用 `"none"`。
  - YUV 显式指定范围时传递 `range_in_s`/`range_s`；auto 不传，由 resize 读取 `_ColorRange`。
- **参数与 API**
  - 使用蛇形命名参数，同时接受 `outSixteenBit` 别名；两者同时给出且不一致时报错。
  - 保留 `coring` 作为 range 回退。
  - 拒绝非有限调整值。
  - 保留插件 ID、命名空间、函数名及版本。
  - 滤镜模式为 `fmParallel`；核心创建后只读。
- **帧处理**
  - 逐帧解析 `_Matrix`/`_ColorRange`；不支持的值通过 `setFilterError` 上报。
  - `newVideoFrame(..., src, core)` 复制全部帧属性，包括 `_Matrix`、`_ColorRange`、`_Alpha` 及自定义属性。
  - RGB 按 VS 标准平面顺序直接读写：`0=R, 1=G, 2=B`，不重映射。
  - YUV 通用循环处理 420/422/444 子采样 stride，并钳位奇数尺寸。
- **构建**
  - `build.bat [both|avs|vs]` 配合 `CB_ENABLE_AVS`/`CB_ENABLE_VS` 和 `/std:c++17`。
  - 默认双入口 DLL 导出 `AvisynthPluginInit3` 和 `VapourSynthPluginInit2`。
  - 已分别验证仅 AVS/仅 VS 构建模式；VS 头文件复制至 `vapoursynth/`。
- **测试**
  - 新增 `TestVSConsistency.vpy`：1455 项检查，0 失败。
  - 覆盖范围：
    - YUV420/422/444/RGB 的容差 0 跨宿主 16bit 输出。
    - `keep_luma`、`curve_mode`。
    - 矩阵/范围边界及 `_Matrix`/`_ColorRange` 自动解析与回退。
    - 8–14bit 对显式 `resize.Point` 链的归一化。
    - dither、参数别名及帧属性保留。
    - RGB 奇数尺寸与平面语义。
    - 非法输入、参数及属性拒绝。
  - **AvsCompat 测试环境限制**
    - 不转发 VS 帧属性。
    - 缺少 `ConvertBits`。
    - RGB 平面映射为 `2,0,1`。
    - 因此测试在 AviSynth 边界前后旋转 RGB 补偿，并使用 AviSynth 显式边界参数与 VS auto 对比。