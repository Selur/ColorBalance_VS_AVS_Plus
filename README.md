# ColorBalance — AviSynth+ color balance filter

An AviSynth+ filter imitating GIMP’s “Colors / Color Balance” tool. The core is a pure 16-bit planar YUV/RGB processor; the `Create()` wrapper automatically normalizes and restores arbitrary input bit depth/packed formats. Output bit-depth and packed format match the input. The original creator of this filter is [Gavino](https://forum.doom9.org/member.php?u=141297), released as a zip file in [Doom9 thread](https://forum.doom9.org/showthread.php?t=139361). In an attempt to clone the GIMP Color Balance filter.

- 中文版：[README-ZH.md](README-ZH.md)
- Runtime: Avisynth+ 3.x x64 (end-to-end verified 278/278 on official 3.7.5)
- Build: MSVC x64 (must match the official MSVC core ABI; MinGW builds are incompatible)
- Plugin imports only `KERNEL32.dll`; no VC++ runtime dependency

## Changes compared with the original (v0.26, Gavino / Mikeytown2)

| Aspect            | Original v0.26                                                | This implementation v0.7                                                                                                                  |
|-------------------|---------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------|
| Supported formats | 8-bit RGB24/RGB32 only                                        | 8/10/12/14-bit planar YUV 420/422/444, planar RGB/RGBA, packed YUY2/RGB24/RGB32/RGB48/RGB64; restored to original format after processing |
| Color space       | RGB direct LUT only                                           | YUV↔RGB 16-bit fixed-point conversion throughout; BT.601 / BT.709 / BT.2020nc                                                             |
| Matrix/range      | None                                                          | `matrix`, `range` parameters; `auto` mode reads `_Matrix` / `_ColorRange` frame properties per frame                                      |
| RGB keep_luma     | Integer GIMP HSL round-trip (known rounding/wrap-around bugs) | New GIMP / FFmpeg `vf_colorbalance` floating-point lightness preservation (H/S from adjusted pixel, L from original pixel)                |
| Down-dither       | None                                                          | `dither` parameter (`0` none / `1` ordered / `2` Floyd-Steinberg)                                                                         |
| 16-bit output     | None (`highcolor` was unfinished)                             | `outSixteenBit` parameter; returns kernel 16-bit planar clip directly                                                                     |
| Frame properties  | None                                                          | `copyFrameProps` pass-through (`_Matrix`, `_ColorRange`, and custom properties)                                                           |
| Platform          | x86 / Avisynth 2.5-2.6                                        | x64 only / Avisynth+ 3.x                                                                                                                  |

**Rejected formats (throw error)**
- Gray `Y8/Y16`
- `YUVA420/422/444P16`
- 32-bit float

**Excluded behavior — delegate to `z_ConvertFormat` / `fmtconv`**
- Gamut conversion (Bt.709 & Bt.2020)
- HDR transfer functions (PQ/HLG)
- Linear-light blending

## Parameters

```
ColorBalance(clip, rs, gs, bs, rm, gm, bm, rh, gh, bh,
             keep_luma, curve_mode, coring, matrix, range, dither, outSixteenBit)
```

| Parameter       | Type   | Default      | Description                                                                                                                                                                                                                                                         |
|-----------------|--------|--------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `clip`          | —      | implicit     | Video source                                                                                                                                                                                                                                                        |
| `rs gs bs`      | float  | `0.0`        | Shadows: cyan-red / magenta-green / yellow-blue (-100..100)                                                                                                                                                                                                         |
| `rm gm bm`      | float  | `0.0`        | Midtones, same as above                                                                                                                                                                                                                                             |
| `rh gh bh`      | float  | `0.0`        | Highlights, same as above                                                                                                                                                                                                                                           |
| `keep_luma`     | bool   | `true`       | Lightness preservation. YUV: Y plane copied as-is; RGB: GIMP/FFmpeg floating-point HSL lightness preservation                                                                                                                                                       |
| `curve_mode`    | string | `gimp`       | `gimp` = GIMP transfer curve (default); `cinepaint` = CinePaint style; case-insensitive; other values throw                                                                                                                                                         |
| `coring`        | bool   | `true`       | Legacy parameter: `true`=limited/TV, `false`=full. When omitted together with `range`, handled as `range=auto`                                                                                                                                                      |
| `matrix`        | string | `auto`       | `601` / `709` / `2020` (`2020nc`) / `auto`; case-insensitive, tolerates aliases such as `bt.709`, `Rec709`. `auto` reads `_Matrix`: `1`→709, `5/6`→601, `9`→2020nc; `2` (unspecified, common in ffms2/LSMASH) and missing both fall back to 709; other values throw |
| `range`         | string | see `coring` | `auto` / `full` / `limited` (aliases `pc/tv/video/mpeg/jpeg`). `auto` reads `_ColorRange`: `0`→full, `1`→limited; missing falls back to `coring` value (default limited)                                                                                            |
| `dither`        | int    | `1`          | Down-conversion only: `0` none / `1` ordered / `2` Floyd-Steinberg; out-of-range throws                                                                                                                                                                             |
| `outSixteenBit` | bool   | `false`      | `true` → returns 16-bit planar clip directly (`YUV420/422/444P16`, `RGBP16`, `RGBAP16`), skipping down-conversion and packing restoration (`YUY2/RGB24/RGB32` only 8-bit; `RGB48/RGB64` inputs also return `RGBP16/RGBAP16`)                                        |

### Examples

```aviscript
LoadPlugin("ColorBalance.dll")

# All defaults: auto matrix/range, lightness preservation, ordered dither
ColorBalance(clip)

# Named-parameter form (names as in signature)
ColorBalance(clip, rm=50.0, matrix="709", range="limited")

# Explicit BT.709 + limited (legacy coring form), add green to midtones
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", true, "709")

# Explicit BT.2020 full, no dither, directly output 16-bit RGBP16/RGBAP16
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", false, "2020", "full", 0, true)
```

More examples in `ColorBalanceExample.avs`.

## Build

```
build.bat
```

One-click MSVC x64 build (uses VS 2022 Community’s `vcvars64.bat` by default, falls back to VS 2019 BuildTools); produces `ColorBalance_x64.dll`.

Test harness (optional; requires local `avisynth.lib`, generated from `avisynth.def`):

```
cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp /Fe:TestHarness2.exe /link avisynth.lib
TestHarness2.exe ColorBalance_x64.dll
```

## Tests (`TestHarness2.cpp`, 278 items)

End-to-end verification against the real Avisynth+ core (`CreateScriptEnvironment2` + plugin `AvisynthPluginInit3` + `Invoke`):

- Numerical accuracy: YUV420/422/444 identity round-trip ≤+-2 LSB; all 65536 16-bit neutral-gray code values round-trip ≤+-1; all matrix×range combinations round-trip; 8-bit packed (`YV12/YUY2/RGB24/RGB32`) round-trip ≤+-2; 16-bit `RGB48/RGB64` exact
- Reference mirror exact comparison: YUV420 red push, RGB LUT (red/mid), RGB lightness preservation (new GIMP/FFmpeg algorithm mirrored operation-by-operation, tolerance 0)
- `keep_luma`: YUV layouts keep Y plane identity; RGB HSL L preservation ≤1; gray symmetric adjustment identity (achromatic branch); `true`/`false` outputs differ
- Parameter parsing: matrix/range/curve aliases and punctuation tolerance, invalid values throw, explicit parameters override frame properties, all-omitted defaults, `_Matrix=2`/missing fallback to 709, unsupported `_Matrix` values throw
- Wrapper: output bit-depth/packing matches input (8/10/12/14-bit planar, all packed formats, with actual frame rendering)
  - `outSixteenBit` for each format (`YV12/YUY2/BGR24/BGR32 alpha/RGB48/10-bit`)
  - frame-property pass-through; `dither` `0/1/2` accepted, out-of-range throws
- Rejections: Gray/YUVA/32-bit float throw
- Isolation: `curve_mode` instances do not affect each other

## File description

| File                                             | Description                                                  |
|--------------------------------------------------|--------------------------------------------------------------|
| `ColorBalance.cpp`                               | Plugin source (v0.7)                                         |
| `ColorBalance_old.cpp`                           | Original v0.26 source, reference only, not part of the build |
| `TestHarness2.cpp`                               | End-to-end test harness                                      |
| `avisynth.h` / `avs`                             | Avisynth+ 3.7.5 headers and dependencies                     |
| `avisynth.def` / `avisynth.lib` / `avisynth.dll` | Import-library generation definition and local core DLL      |
| `build.bat`                                      | MSVC x64 build script                                        |
| `ColorBalanceExample.avs`                        | Script examples and parameter documentation                  |
| `ColorBalance_orig_32bit.dll`                    | Original 32-bit DLL (for comparison)                         |

---

## Full Edit Summary

See [Summary.md](Summary.md)

## License and Credit

I do not consider myself as the author of this project, nor taking project owner credits since:
1. It is mostly vibe-coded with an AI model: Qwen4-35b-a3b-Ukisai-GSQ-RCQ-IQ3_s
2. I instead worked on planning, documenting, researching and testing, rather than reading and writing the code