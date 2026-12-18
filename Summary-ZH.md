# 总结

## 一、方向变化决策

| #  | 原计划                                    | 最终调整                                                                                                                | 原因                                                                                                  |
|----|----------------------------------------|---------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------|
| 1  | x86 + x64 双构建                          | 仅 x64，`ColorBalance_x86.dll` 已删除                                                                                    | 因兼容问题决定放弃 32 位；且本机无任何 32 位 Avisynth 可验证                                                             |
| 2  | MinGW 工具链（msys2 g++）                   | MSVC（VS 2022 Community，MSVC 14.44，已安装无需新装）                                                                          | 官方 avisynth.dll 是 MSVC 构建：AVS_Linkage 成员函数指针 8 字节（MSVC PMF ABI）vs MinGW 16 字节（Itanium ABI），跨工具链必然崩溃 |
| 3  | master 头文件（接口 v15）                     | v3.7.5 标签头文件（与已装核心匹配），master 备份于 hdr_master/                                                                        | master 与 3.7.5 核心 vtable/枚举不一致；v15 环境创建直接返回 NULL                                                    |
| 4  | 含 IsFloatSample() 排除检查                 | 移除该检查                                                                                                               | 3.7.5 头文件无此 API（V15 才引入）；16 位整数检查已足够                                                                |
| 5  | 计划文件指定代码                               | v0.4 按 FFmpeg（libswscale / libavutil）系数；v0.5 第三步改为 `ITU-R BT.601 / BT.709 / BT.2020nc` 的 (Kr, Kg, Kb) 推导 16.16 定点系数 | 第三步要求矩阵通用化并消除 8-bit 截断；系数直接来自标准常量，便于新增矩阵                                                            |
| 6  | 未预见的核心行为                               | 插件/harness 的 PVideoFrame 一律 const 引用传参                                                                              | 新核心 GetWritePtr(PLANAR_G/Y) 有可写性检查（refcount==1），按值拷贝 AddRef 会返回 NULL 导致崩溃                           |
| 7  | 未预见                                    | ProcessYUV444 补 keep_luma 的 Y 平面拷贝                                                                                  | 端到端测试发现的真实 bug（420/422 有、444 漏）                                                                     |
| 8  | harness 直接链接核心                         | `avisynth.lib` 由 `avisynth.def` 生成                                                                                  | lib.exe 无法直接读 System32 的 `avisynth.dll`（LNK1107）                                                    |
| 9  | 计划文件指定代码                               | 新增可选 range 参数，同时保留旧 coring 布尔参数语义                                                                                   | 需要自动读取 _ColorRange，又不能破坏既有脚本中显式 coring=true/false 的行为                                               |
| 10 | 计划文件指定代码                               | matrix 省略时默认 auto；range 省略且 coring 也省略时默认 auto                                                                      | 让未指定元数据的脚本自动读取 _Matrix / _ColorRange；显式旧参数调用仍保持原行为                                                  |
| 11 | 计划文件指定代码（第四步）                          | 包裹层全部放在 `ColorBalance::Create()`，ColorBalance 类本身保持纯 16-bit GenericVideoFilter                                      | 核心零改动、MT_NICE_FILTER 不受影响；对外“输入什么位深/打包，输出就是什么”                                                      |
| 12 | 计划文件把降位抖动写死为 dither=0                  | 新增可选 dither 参数（-1 无 / 0 有序 / 1 Floyd-Steinberg，默认 0），并按命名参数调用 ConvertBits，老核心自动回退到默认抖动                              | 按计划“有需要也可以做成可选参数”；命名参数避免各版本 ConvertBits 参数顺序/类型差异（本核心 dither 为 int，传 bool 会报类型错误）                   |
| 13 | 计划文件指定代码（第五步 Fix #1：移植原版 v0.26 整数 HSL） | RGB keep_luma 亮度保持改用新版 GIMP / FFmpeg vf_colorbalance 浮点算法（用户提供参考代码），不移植原版整数 HSL 往返                                  | 原版整数算法有已知舍入/回绕 bug；浮点归一化版本对恒等变换数学上精确往返                                                              |

## 二、当前兼容列表

**运行时环境**
- Avisynth+ 3.7.5 x64（官方安装版，已端到端验证 274/274）；测试环境创建从 header 接口版本向下探测，当前 harness 要求 v8+ 以测试帧属性。
- 插件仅导入 KERNEL32.dll，无 VC++ 运行时依赖。
- 帧属性接口按 v8 探测；旧核心上跳过 copyFrameProps，auto 模式读不到属性时按规则回退（matrix 按分辨率，range 按 coring 参数）。
- 位深/打包转换依赖核心自带函数：`ConvertBits, ConvertToYUV422, ConvertToPlanarRGB/RGBA, ConvertToYUY2, ConvertToRGB24/32/48/64`；缺失时报明确错误（Avisynth+ 3.x 均具备）。
- 32 位 Avisynth（无构建）；MinGW 构建的插件与官方 MSVC 核心互不兼容（ABI 冲突，通用结论）。

**像素格式（核心只处理 16-bit 平面；包裹层负责位深/打包）**
- 16-bit：YUV420P16 / YUV422P16 / YUV444P16 / RGBP16 / RGBAP16（A 平面直接拷贝）
- Planar RGB/RGBA 的 keep_luma=true 生效（v0.7 修复）：新版 GIMP / FFmpeg vf_colorbalance 浮点 HSL 亮度保持（原版 v0.26 整数算法有已知 bug，未采用）；YUV 路径沿用 Y 平面原样拷贝。
- 8 / 10 / 12 / 14-bit 平面 YUV 420/422/444 与平面 RGB/RGBA：自动升到 16-bit 处理，再降回原深度
- 打包格式：YUY2（转 YUV422 平面）、RGB24/RGB48（转平面 RGB）、RGB32/RGB64（转平面 RGBA），处理完还原为原打包格式
- 输出位深与打包格式与输入一致（测试逐项校验 BitsPerComponent() 与 pixel_type）
- 新增可选 outSixteenBit（默认 false，v0.7）：true 时直接返回内核 16-bit 平面 clip（YUV420/422/444P16、RGBP16、RGBAP16），跳过降位深与打包还原（YUY2/RGB24/RGB32 仅支持 8-bit；RGB48/RGB64 输入同样返回 RGBP16/RGBAP16）。
- 各平面 pitch 分别取自 GetPitch(PLANAR_U/V/A)，不再复用 Y/R 平面 pitch（防对齐不一致帧越界）。
- 拒绝：灰度 Y8/Y16、YUVA420/422/444P16、32-bit float（RGBPS 等），构造时 ThrowError 拒绝；YUV 仅接受 420/422/444 布局，不做兜底分支。

**转换矩阵 / 范围**
- BT.601、BT.709、BT.2020nc（非恒定亮度）；matrix 支持 601、709、2020/2020nc、auto，大小写不敏感，并容忍 bt.709、Rec709、BT-2020nc 等别名；未知值报错。
- matrix=auto：读取帧属性 _Matrix，1 转 BT.709、5/6 转 BT.601、9 转 BT.2020nc；2（unspecified，ffms2/LSMASH 常见）与属性缺失同样按分辨率回退（height >= 720 转 709，否则 601）；其他不支持的 _Matrix 值报错。
- range（可选）：auto、full、limited（也接受 pc/tv/video/mpeg/jpeg 等别名）。auto 读取 _ColorRange：0 转 full、1 转 limited/TV；不支持值报错。
- 旧接口兼容：显式 coring=true/false 仍表示 limited/full；显式 coring 存在时优先作为 range 回退值；coring 与 range 都省略时使用 range=auto（属性缺失回退 limited）。
- limited/TV 范围钳位：Y 16..235、UV 16..240（16-bit 码值 4096..60160 / 4096..61440）；full 范围 0..65535。
- 输出帧通过 copyFrameProps 透传 _Matrix、_ColorRange 及其他帧属性（接口 v8+）；升/降位由 ConvertBits 继续透传。

**降位抖动与范围传递（第四步新增，第五步完善）**
- dither（可选，int）：-1 无抖动、0 有序抖动（默认，速度快、帧间稳定）、1 Floyd-Steinberg 误差扩散；仅对降位生效，升位不抖动。第五步起 dither 无条件显式传给 ConvertBits（含 -1），不再依赖核心默认值。
- 越界值（如 7）报错。
- 升位深时若 range 明确（显式 range 参数或显式 coring），按命名参数把 fulls/fulld 传给 ConvertBits（仅 YUV；RGB 恒为 full）：full range 源不再被按 limited 约定压缩（255 转 65280），而是全幅放大（255 转 65535）。
- 降位深无需显式 range：ConvertBits 输出自带 _ColorRange 属性，核心透传后降位自动探测一致。
- 老核心回退链：命名 dither+fulls/fulld 转 仅命名 dither 转 `ConvertBits(clip, bits)` 默认抖动，不会报错。

**数值精度 / 资源**
- YUV↔RGB 全程 16-bit 定点往返；444 图案往返误差不超过 +-2，并覆盖全部 65536 个 16-bit 中性灰码值。
- 8-bit 输入往返（YV12 / YUY2 / RGB24 / RGB32）在 in-gamut 数据上误差不超过 +-2；16-bit 打包 RGB48/RGB64 往返为精确一致。
- 每实例只保留 3 张 uint16_t[65536] LUT（384 KB）；6 张曲线表改为构造期临时 std::vector<double>，构造完成后释放。
- 矩阵/范围系数在构造函数中按 (Kr, Kg, Kb) 一次性生成。

**边界**
- ColorBalance 只处理输入原生矩阵/范围内的通道偏色，不做 BT.709↔BT.2020 色域转换，也不做 PQ/HLG/线性光 EOTF 转换；这些应交给 z_ConvertFormat / fmtconv。
- 位深/打包转换只做“同格式往返”，不做色彩空间或位深以外的语义变换；超出色域（out-of-gamut）像素仍按钳位处理，往返不保证恒等。

**构建**
- build.bat：MSVC x64 一键构建（/utf-8），产出 ColorBalance.dll（= ColorBalance_x64.dll）。
- 测试 harness：`cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp /Fe:TestHarness2.exe /link avisynth.lib`，运行 `TestHarness2.exe ColorBalance_x64.dll`。

## 三、第三步实现摘要

1. 矩阵通用化：{kr, kg, kb} 表 + 统一正/反变换公式；新增 BT.2020nc 与后续标准矩阵只需加一行常量。
2. 自动元数据：matrix=auto 与 range=auto 读取 _Matrix / _ColorRange；逐帧解析，兼容逐帧变化的元数据。
3. 属性透传：GetFrame 返回前复制输入帧属性。
4. 审查项修复：去掉 RGB16_to_YUV16 的 8-bit 截断；灰度/YUVA/未知 YUV 布局显式拒绝；矩阵字符串严格解析；LUT 内存降为约 1/8；TestHarness2 的 T5/T6 平面宽高参数已纠正。
5. 明确不做：HDR 传输函数、色域映射、线性光混合；保持滤镜职责单一。

## 四、第四步实现摘要

1. 包裹层位置：Create() 内完成“打包转平面、升位转 16-bit、核心处理、降回原深度、还原打包”，核心类不变。
2. 提前拒绝：32-bit float、灰度、YUVA 在转换前报错，避免无谓的 ConvertBits 开销。
3. 降位抖动：新增 dither 参数；命名参数调用 ConvertBits，失败自动回退。
4. 测试调整：原“8-bit 拒绝”断言改为“输出位深/打包与输入一致 + 往返误差检查”；新增 YUY2 / RGB24 / RGB32 / RGB48 / RGB64 / 8-14-bit 平面格式 / 帧属性透传 / dither 取值等用例（harness 共 223 项）。
5. 明确不做：不做位深以外的重采样、不做色域转换、不做 HDR 传输函数处理。

## 五、第五步实现摘要

1. RGB keep_luma 修复（高）：ProcessPlanarRGB 补上亮度保持，采用新版 GIMP / FFmpeg vf_colorbalance 浮点 HSL 算法（PreserveLightness16：H/S 取调整后像素、L 取原始像素、HueToRgb 重建、lrintf 舍入钳位）；未移植原版 v0.26 整数 HSL（有已知 bug）。
2. _Matrix=2 回退（高）：unspecified 按分辨率启发式回退（720 线），不再报错；其他不支持值仍报错。
3. ConvertBits 调用完善（中）：dither 无条件显式传递（含 -1）；升位深时显式 range 转为 fulls/fulld 命名参数（仅 YUV）；老核心回退链保持。
4. pitch 修复（中）：YUV420/422/444 的 V 平面与 RGB 的 A 平面分别取自身 GetPitch。
5. 死代码清理（低）：dither 解析简化为 AsInt(0)（签名 [dither]i，IsBool 分支不可能触发）。
6. 新增 outSixteenBit 参数：args[16]（默认 false）；true 时直接返回内核 16-bit 平面 clip，跳过降位深与打包还原。
7. 测试：T4 改为 keep_luma=false 纯 LUT 对比；新增 T19a-d（RGB 亮度保持精确镜像对比、L 保持 ≤1、灰色对称恒等）、T20a/b（outSixteenBit 各格式）；T15 的 _Matrix=2 改为回退验证；T18 补 10/12/14-bit 实际取帧。harness 共 274 项，全部通过。
8. 明确不做：亮度保持只针对 RGB 平面路径（YUV 路径维持 Y 平面拷贝语义）；outSixteenBit 不做任何格式转换，只跳过还原。