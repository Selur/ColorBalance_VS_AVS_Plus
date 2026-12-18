# ColorBalance — AviSynth+ 色彩平衡滤镜

一款模仿 GIMP「颜色 / 色彩平衡」工具的 AviSynth+ 滤镜。核心为纯 16bit 平面 YUV/RGB 处理器；`Create()` 包裹层自动完成任意输入位深/打包格式的归一化与还原，输出位深与打包格式与输入一致。该滤镜的原始作者是 [Gavino](https://forum.doom9.org/member.php?u=141297)，并以 zip 文件的形式发布在 [Doom9 论坛帖子](https://forum.doom9.org/showthread.php?t=139361) 中。以克隆 GIMP 的色彩平衡滤镜。

- English: [README.md](README.md)
- 运行环境：Avisynth+ 3.x x64（已在官方 3.7.5 端到端验证 278/278）
- 构建：MSVC x64（必须与官方 MSVC 核心的 ABI 一致，MinGW 构建不兼容）
- 插件仅导入 `KERNEL32.dll`，无 VC++ 运行时依赖

## 相比原版（v0.26，Gavino / Mikeytown2）的改动

| 方面            | 原版 v0.26                    | 本实现 v0.7                                                                               |
|---------------|-----------------------------|----------------------------------------------------------------------------------------|
| 支持格式          | 仅 8bit RGB24/RGB32          | 8/10/12/14bit 平面 YUV 420/422/444、平面 RGB/RGBA、打包 YUY2/RGB24/RGB32/RGB48/RGB64，处理后还原为原格式 |
| 色彩空间          | 仅 RGB 直接 LUT                | YUV↔RGB 全程 16bit 定点转换；BT.601 / BT.709 / BT.2020nc                                      |
| 矩阵/范围         | 无                           | matrix、range 参数；auto 模式逐帧读取 _Matrix / _ColorRange 帧属性                                  |
| RGB keep_luma | 整数 GIMP HSL 往返（已知舍入/回绕 bug） | 新版 GIMP / FFmpeg vf_colorbalance 浮点亮度保持（H/S 取调整后像素、L 取原始像素）                            |
| 降位抖动          | 无                           | dither 参数（0 无 / 1 有序 / 2 Floyd-Steinberg）                                              |
| 16bit 输出      | 无（`highcolor` 未完成）          | outSixteenBit 参数，直接返回内核 16bit 平面 clip                                                  |
| 帧属性           | 无                           | copyFrameProps 透传（_Matrix、_ColorRange 及自定义属性）                                          |
| 平台            | x86 / Avisynth 2.5-2.6      | 仅 x64 / Avisynth+ 3.x                                                                  |

**拒收格式（报错）**
- Gray `Y8/Y16`
- `YUVA420/422/444P16`
- 32bit 浮点

**排除行为：应交给 `z_ConvertFormat` / `fmtconv`**
- 色域转换（Bt.709 与 Bt.2020）
- HDR 传输函数（PQ/HLG）
- 线性光混合

## 参数

```
ColorBalance(clip, rs, gs, bs, rm, gm, bm, rh, gh, bh,
             keep_luma, curve_mode, coring, matrix, range, dither, outSixteenBit)
```

| 参数             | 类型     | 默认         | 说明                                                                                                                                                    |
|----------------|--------|------------|-------------------------------------------------------------------------------------------------------------------------------------------------------|
| `clip`          | —      | 隐式赋值       | 视频源                                                                                                                                                   |
| `rs gs bs`      | float  | `0.0`      | 阴影：青 - 红 / 品红 - 绿 / 黄 - 蓝（-100..100）                                                                                                                  |
| `rm gm bm`      | float  | `0.0`      | 中间调，同上                                                                                                                                                |
| `rh gh bh`      | float  | `0.0`      | 高光，同上                                                                                                                                                 |
| `keep_luma`     | bool   | `true`     | 亮度保持。YUV：Y 平面原样拷贝；RGB：GIMP/FFmpeg 浮点 HSL 亮度保持                                                                                                         |
| `curve_mode`    | string | `gimp`     | gimp 为 GIMP 传递曲线（默认）；cinepaint 为 CinePaint 风格；大小写不敏感，其他值报错                                                                                            |
| `coring`        | bool   | `true`     | 旧参数：true=limited/TV，false=full。与 range 同时省略时按 range=auto 处理                                                                                           |
| `matrix`        | string | `auto`     | 601 / 709 / 2020（2020nc）/ auto；大小写不敏感，容忍 bt.709、Rec709 等别名。auto 读 _Matrix：1 转 709，5/6 转 601，9 转 2020nc；2（unspecified，ffms2/LSMASH 常见）与缺失均回退 709；其他值报错 |
| `range`         | string | 见 `coring` | auto / full / limited（别名 pc/tv/video/mpeg/jpeg）。auto 读 _ColorRange：0 转 full，1 转 limited；缺失回退 coring 值（默认 limited）                                     |
| `dither`        | int    | `1`        | 仅降位生效：0 无 / 1 有序 / 2 Floyd-Steinberg；越界报错                                                                                                             |
| `outSixteenBit` | bool   | `false `   | true 时直接返回 16bit 平面 clip（YUV420/422/444P16、RGBP16、RGBAP16），跳过降位深与打包还原（YUY2/RGB24/RGB32 仅 8bit；RGB48/RGB64 输入同样返回 RGBP16/RGBAP16）                      |


### 示例

```aviscript
LoadPlugin("ColorBalance.dll")

# 全默认：auto 矩阵/范围、亮度保持、有序抖动
ColorBalance(clip)

# 命名参数写法（参数名见签名）
ColorBalance(clip, rm=50.0, matrix="709", range="limited")

# 显式 BT.709 + limited（旧 coring 形式），中间调加绿
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", true, "709")

# 显式 BT.2020 full、无抖动、直接输出 16bit RGBP16/RGBAP16
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", false, "2020", "full", 0, true)
```

更多用例见 ColorBalanceExample.avs。

## 编译

```
build.bat
```

MSVC x64 一键构建（默认使用 VS 2022 Community 的 `vcvars64.bat`，回退 VS 2019 BuildTools），产出 `ColorBalance_x64.dll`。

测试 harness（可选，需要本目录的 `avisynth.lib`，由 `avisynth.def` 生成）：

```
cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp /Fe:TestHarness2.exe /link avisynth.lib
TestHarness2.exe ColorBalance_x64.dll
```

## 测试（TestHarness2.cpp，278 项）

对真实 Avisynth+ 核心（CreateScriptEnvironment2 + 插件 AvisynthPluginInit3 + Invoke）做端到端验证：

- 数值精确性：YUV420/422/444 恒等往返 ≤+-2 LSB；全部 65536 个 16bit 中性灰码值往返 ≤+-1；全部矩阵×范围组合往返；8bit 打包（`YV12/YUY2/RGB24/RGB32`）往返 ≤+-2；16bit RGB48/RGB64 精确一致
- 参考镜像精确对比：YUV420 red push、RGB LUT（red/mid）、RGB 亮度保持（新版 GIMP/FFmpeg 算法逐运算镜像，容差 0）
- `keep_luma`：YUV 各布局 Y 平面恒等；RGB HSL L 保持 ≤1；灰色对称调整恒等（achromatic 分支）；true/false 输出不同
- 参数解析：矩阵/范围/曲线别名与标点容忍、非法值报错、显式参数覆盖帧属性、全省略默认值、`_Matrix=2`/缺失时回退 709、不支持 `_Matrix` 值则报错
- 包络层：输出位深/打包与输入一致（8/10/12/14bit 平面、全部打包格式，并实际取帧渲染）
  - `outSixteenBit` 各格式（`YV12/YUY2/BGR24/BGR32 alpha/RGB48/10bit`）
  - 帧属性透传；`dither` `0/1/2` 接受、越界报错
- 拒绝项：灰度/YUVA/32bit float 报错
- 隔离性：`curve_mode` 实例间互不影响

## 文件说明

| 文件                                               | 说明                      |
|--------------------------------------------------|-------------------------|
| `ColorBalance.cpp`                               | 插件源码（v0.7）              |
| `ColorBalance_old.cpp`                           | 原版 v0.26 源码，仅作参考，不参与构建  |
| `TestHarness2.cpp`                               | 端到端测试 harness           |
| `avisynth.h` / `avs`                             | Avisynth+ 3.7.5 头文件及其依赖 |
| `avisynth.def` / `avisynth.lib` / `avisynth.dll` | 导入库生成定义与本地核心 DLL        |
| `build.bat`                                      | MSVC x64 构建脚本           |
| `ColorBalanceExample.avs`                        | 脚本用例与参数文档               |
| `ColorBalance_orig_32bit.dll`                    | 原版 32bit DLL（对比用）       |

---

## 完整修改总结

见 [Summary.md](Summary-ZH.md)

## 许可和署名

本人并不自认为本项目的作者，也不署名，原因如下：
1. 本项目主要由人工智能模型 Qwen4-35b-a3b-Ukisai-GSQ-RCQ-IQ3_s 进行编写（vibe coding）
2. 本人主要负责规划、文档编写、研究和测试，而没有编写代码