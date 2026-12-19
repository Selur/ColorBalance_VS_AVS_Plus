# ColorBalance — AviSynth+ / VapourSynth color balance filter

A dual-host filter imitating GIMP's "Colors / Color Balance" tool. Both hosts share a pure 16-bit planar YUV/RGB core (`src/cb_core.cpp`): the AviSynth+ frontend uses a wrapper layer to automatically normalize any input bitdepth/packed format and restore it after processing; the VapourSynth frontend converts non-16-bit input to the same 16-bit working format via the built-in `resize.Point`, processes it, then restores it. The original creator of this filter is [Gavino](https://forum.doom9.org/member.php?u=141297), released as a zip file in the [Doom9 forum thread](https://forum.doom9.org/showthread.php?t=139361).

- 中文版：[README-ZH.md](README-ZH.md)
- Runtime: Avisynth+ 3.x x64; VapourSynth API R4 (requires the built-in `resize` plugin)
- Build: MSVC x64 + C++17; a single DLL exports entry points for both hosts (AVS-only / VS-only builds also supported)
- The plugin imports only `KERNEL32.dll`, with no VC++ runtime dependency; the AviSynth+ core ABI requires MSVC (MinGW builds are incompatible)

## Changes compared with the original (v0.26, Gavino / Mikeytown2)

| Aspect              | Original v0.26                                                | This implementation v0.9                                                                                                                  |
|---------------------|---------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------|
| Supported formats   | 8-bit RGB24/RGB32 only                                        | 8/10/12/14-bit planar YUV 420/422/444, planar RGB/RGBA, packed YUY2/RGB24/RGB32/RGB48/RGB64; restored to original format after processing |
| Color space         | RGB direct LUT only                                           | YUV↔RGB 16-bit fixed-point conversion throughout; BT.601 / BT.709 / BT.2020nc                                                             |
| Matrix/range        | None                                                          | `matrix`, `range` parameters; `auto` mode reads `_Matrix` / `_ColorRange` frame properties per frame                                      |
| RGB keep_luma       | Integer GIMP HSL round-trip (known rounding/wrap-around bugs) | New GIMP / FFmpeg `vf_colorbalance` floating-point lightness preservation (H/S from adjusted pixel, L from original pixel)                |
| Down-dither         | None (using 8-bit)                                            | `dither` parameter (`0` none / `1` ordered / `2` Floyd-Steinberg)                                                                         |
| 16-bit output       | None (`highcolor` was unfinished)                             | `out_sixteen_bit` parameter; returns kernel 16-bit planar clip directly                                                                   |
| Frame properties    | None                                                          | AviSynth+: `copyFrameProps` pass-through; VapourSynth: `newVideoFrame(..., propSrc, core)` auto-copies all properties (incl. `_Alpha`)    |
| Platform            | x86 / Avisynth 2.5-2.6                                        | x64 only / Avisynth+ 3.x and VapourSynth API R4                                                                                           |
| VapourSynth support | AviSynth only                                                 | VapourSynth API v4 `colorbalance.ColorBalance`                                                                                            |

**Rejected formats (throw error)**
- Gray `Y8/Y16`
- `YUVA420/422/444P16`
- 32-bit float
- VapourSynth:
  - Special YUV layouts
  - Special RGB layout (the Alpha channel is passed through)

**Excluded behavior — delegate to `z_ConvertFormat` / `fmtconv`**
- Gamut conversion (Bt.709 & Bt.2020)
- HDR transfer functions (PQ/HLG)
- Linear-light blending

## Parameters

```
ColorBalance(clip, rs, gs, bs, rm, gm, bm, rh, gh, bh,
             keep_luma, curve_mode, matrix, range, dither, out_sixteen_bit, opt)
```

| Parameter         | Type   | Default  | Description                                                                                                                                                                                                                                                         |
|-------------------|--------|----------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `clip`            | —      | implicit | Video source                                                                                                                                                                                                                                                        |
| `rs gs bs`        | float  | `0.0`    | Shadows: cyan-red / magenta-green / yellow-blue (-100..100)                                                                                                                                                                                                         |
| `rm gm bm`        | float  | `0.0`    | Midtones, same as above                                                                                                                                                                                                                                             |
| `rh gh bh`        | float  | `0.0`    | Highlights, same as above                                                                                                                                                                                                                                           |
| `keep_luma`       | bool   | `true`   | Lightness preservation. YUV: Y plane copied as-is; RGB: GIMP/FFmpeg floating-point HSL lightness preservation                                                                                                                                                       |
| `curve_mode`      | string | `gimp`   | `gimp` = GIMP transfer curve (default); `cinepaint` = CinePaint style; case-insensitive; other values throw                                                                                                                                                         |
| `matrix`          | string | `auto`   | `601` / `709` / `2020` (`2020nc`) / `auto`; case-insensitive, tolerates aliases such as `bt.709`, `Rec709`. `auto` reads `_Matrix`: `1`→709, `5/6`→601, `9`→2020nc; `2` (unspecified, common in ffms2/LSMASH) and missing both fall back to 709; other values throw |
| `range`           | string | `auto`   | `auto` / `full` / `limited` (aliases `pc/tv/video/mpeg/jpeg`). `auto` reads `_ColorRange`: `0`→full, `1`→limited; missing falls back to limited                                                                                                                     |
| `dither`          | int    | `1`      | Down-conversion only: `0` none / `1` ordered / `2` Floyd-Steinberg; out-of-range throws                                                                                                                                                                             |
| `out_sixteen_bit` | bool   | `false`  | `true` → returns a 16-bit planar clip directly (`YUV420/422/444P16`, `RGBP16`, `RGBAP16`), skipping bit-depth reduction and packing restoration; the upscaling step carries the resolved range, so the output keeps its `_ColorRange` (limited stays limited) and RGB is tagged full                                              |
| `opt`             | int    | `0`      | SIMD level: `0` best the CPU supports / `1` scalar C / `2` AVX / `3` AVX2; a level the CPU lacks falls back to the next lower one, on AArch64 every value except `1` selects NEON. All levels return identical pixels; out-of-range throws |

### VapourSynth support

The same DLL can be loaded from VapourSynth API R4, providing plugin ID `colorbalance.ColorBalance`, namespace `colorbalance` and function `ColorBalance`. Parameter names use snake_case, with defaults and semantics identical to AviSynth+; see the examples below for usage.

- **Input/output:** By default keeps the input format and bitdepth; non-16-bit conversion is done via the built-in `resize.Point` chain; `dither` 0/1/2 maps to resize's `none`/`ordered`/`error_diffusion` (always `none` when upscaling). Explicit `range` for YUV is passed as `range_in_s`/`range_s`; `range="auto"` lets `resize` read `_ColorRange` per frame.
- **Behavior:** RGB plane order follows the VapourSynth standard `0=R, 1=G, 2=B`; Alpha is preserved via the `_Alpha` frame property; `keep_luma`, per-frame `_Matrix`/`_ColorRange` parsing and all math operations are shared bit-for-bit with the AviSynth+ frontend. The filter runs under `fmParallel`.

### Examples

```aviscript
LoadPlugin("ColorBalance.dll")

# All defaults: auto matrix/range, lightness preservation, ordered dither
ColorBalance(clip)

# Named-parameter form (names as in signature)
ColorBalance(clip, rm=50.0, matrix="709", range="limited")

# Explicit BT.709 + limited, add green to midtones
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", "709", "limited")

# Explicit BT.2020 full, no dither, directly output 16-bit RGBP16/RGBAP16
ColorBalance(clip, 0,0,0, 0,50,0, 0,0,0, true, "gimp", "2020", "full", 0, true)
```

```python
# VapourSynth API R4 equivalent
import vapoursynth as vs
core = vs.core
core.std.LoadPlugin(path=r"ColorBalance_x64.dll")
clip = core.std.BlankClip(format=vs.YUV420P16, width=1280, height=720)
out = core.colorbalance.ColorBalance(clip, rm=50.0, matrix="709", range="limited")
out.set_output()
```

More examples in `ColorBalanceExample.avs` (AviSynth+) and `ColorBalanceExample.vpy` (VapourSynth).

## Build

The build uses [Meson](https://mesonbuild.com) (`pip install meson ninja`) and a C++17 compiler: MSVC on Windows, GCC or Clang on Linux and macOS. One plugin file carries the entry points of both hosts.

```
meson setup build
meson compile -C build
meson test -C build
```

- Windows: `build.bat` runs these steps with MSVC and a static runtime (`meson setup build --vsenv -Db_vscrt=mt`) and produces `build\ColorBalance.dll`, x64 or ARM64 depending on the Visual Studio environment
- Linux / macOS: `build/libColorBalance.so` / `build/libColorBalance.dylib`
- `-Dhosts=avs` builds the AviSynth+ entry only (`CB_ENABLE_VS=0`), `-Dhosts=vs` the VapourSynth entry only (`CB_ENABLE_AVS=0`, no AviSynth headers needed); the default `both` exports `AvisynthPluginInit3` and `VapourSynthPluginInit2`
- Windows ARM64 builds carry the VapourSynth entry only: the AviSynth+ 3.7.5 headers reject that platform (`avs/config.h`)
- The headers of both hosts are part of the repo (`avisynth.h`, `avs/`, `vapoursynth/`), ensuring reproducible builds
- Python wheel for VapourSynth: `pip wheel .` (meson-python); the plugin is installed into `site-packages/vapoursynth/plugins`, where the VapourSynth PyPI package autoloads it

### Release builds

`.github/workflows/build.yml` builds, tests and packages the plugin on GitHub Actions for Windows x64, Windows ARM64, Linux x86_64, Linux aarch64 (both manylinux_2_28) and macOS arm64. Each platform produces a wheel (`vapoursynth_colorbalance-<version>-py3-none-<platform>.whl`) and a zip with the bare plugin file (`ColorBalance-<version>-<platform>.zip`); a `v*` tag attaches both to a GitHub release.

### SIMD

| Platform | Levels                                   | Selection                     |
|----------|------------------------------------------|-------------------------------|
| x86-64   | AVX, AVX2 (scalar code on older CPUs)    | at run time from the CPU      |
| AArch64  | NEON                                     | always                        |

All levels return exactly the pixels of the scalar code; `opt=1` selects the scalar code for comparison. `meson test` checks this on the build machine and compares the scalar output with a fixed digest, so every platform and compiler produces the same result. Floating-point contraction (FMA) is disabled for that reason.

**AviSynth+ test program (optional)**
```
cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp src\cb_core.cpp src\cb_simd.cpp src\cb_x86_avx.cpp src\cb_x86_avx2.cpp /Fe:TestHarness2.exe /link avisynth.lib
TestHarness2.exe build\ColorBalance.dll
```
> Optional; requires `avisynth.lib` in this directory, generated from `avisynth.def`

**VapourSynth test program (optional)**
```
python TestVSConsistency.vpy build\ColorBalance.dll
```
> Requires Python, VapourSynth API R4, numpy, and the built-in `AvsCompat` plugin for cross-host comparison

## Tests

### AviSynth+ test program (TestHarness2.cpp, 273 items)

End-to-end verification against the real Avisynth+ core, covering:

- Numerical accuracy: identity round-trips for 16-bit layouts and 8-bit packed formats (tolerance ≤±2 LSB; all 65536 neutral-gray code values ≤±1), exact match for RGB48/RGB64; operation-by-operation comparison against reference mirrors (tolerance 0)
- `keep_luma`: Y-plane identity for YUV, RGB HSL L preservation, achromatic branch
- Parameter parsing and errors: matrix/range aliases, invalid values, explicit parameters overriding frame properties, auto fallback rules
- Wrapper layer: output format/bitdepth matches input, `out_sixteen_bit`, frame-property pass-through, `dither` acceptance and out-of-range errors, rejected items, `curve_mode` instance isolation

### VapourSynth test script (TestVSConsistency.vpy, 1394 checks)

Run `python TestVSConsistency.vpy` against the just-built `ColorBalance_x64.dll`:

- Cross-host 16-bit output pixel-identical (tolerance 0): covers all layouts, `keep_luma`, `curve_mode`, and all matrix/range combinations
- Bit-depth normalization (compared against explicit `resize.Point` chains), `_Matrix`/`_ColorRange`/custom property handling, `dither` and 16-bit output parameters, RGB plane order, and invalid-input errors

Cross-test notes:

- `AvsCompat` does not forward VS frame properties and does not implement `ConvertBits`, so `auto` parameter cases are compared against results with AviSynth given equivalent explicit parameters (AviSynth's own property parsing is covered by `TestHarness2.cpp`)
- `AvsCompat` maps AviSynth's RGB accessors to VS planes `2,0,1`; the tests rotate RGB before and after calling AviSynth

### SIMD and platform tests (`test/`)

- `test/test_core.cpp` (`meson test`): no host needed. Random 16-bit frames of every layout (4:4:4, 4:2:2, 4:2:0, RGB; odd sizes, code range edges, near-gray pixels, all matrix/range pairs, `keep_luma` on and off) through the scalar code and every SIMD level, compared byte for byte including the row padding; digest of the scalar output against a fixed value. `test_core --bench` times each level on 1920x1080 frames
- `test/test_vs.py [plugin]`: VapourSynth, 8/10/16-bit YUV and RGB; `opt=0/2/3` against `opt=1`, format handling and rejected input. Runs in CI on the installed wheel
- `test/test_avs.py plugin avs2yuv64.exe`: the same comparison through AviSynth+ (Windows, rendered with avs2yuv)

## File description

| File                                                                 | Description                                                                                                                 |
|----------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------|
| `src/cb_core.h` / `src/cb_core.cpp`                                  | Host-agnostic 16-bit core: matrix/fixed-point math, LUT, HSL lightness preservation, parameter parsing, strided pixel loops |
| `src/cb_avs.cpp`                                                     | AviSynth+ frontend: normalization wrapper, frame-property parsing, `AvisynthPluginInit3`                                    |
| `src/cb_vs.cpp`                                                      | VapourSynth API v4 frontend: parameter parsing, built-in `resize.Point` chain, frame handling, `VapourSynthPluginInit2`     |
| `src/cb_simd.h` / `src/cb_simd.cpp`                                  | SIMD kernel interface, CPU detection and level selection                                                                    |
| `src/cb_x86_kernel.inl`, `src/cb_x86_avx.cpp`, `src/cb_x86_avx2.cpp` | x86-64 row kernels: one source built as AVX and as AVX2                                                                     |
| `src/cb_neon.cpp`                                                    | AArch64 NEON row kernels                                                                                                    |
| `meson.build`, `meson_options.txt`, `pyproject.toml`                 | Build and Python wheel definition                                                                                           |
| `.github/workflows/build.yml`                                        | CI: build, test and package for five platforms                                                                              |
| `test/`                                                              | Core, VapourSynth and AviSynth+ tests of the SIMD levels                                                                    |
| `ColorBalance_old.cpp`                                               | Original v0.26 source, reference only, not part of the build                                                                |
| `avisynth.h` / `avs`                                                 | Avisynth+ 3.7.5 headers and dependencies                                                                                    |
| `ColorBalance_orig_32bit.dll`                                        | Original 32-bit DLL (for comparison)                                                                                        |

---

## Full Edit Summary

See [Summary.md](Summary.md)

## License and Credit

1. This project references the original ColorBalance project, which is licensed under GPL-2.0; therefore this project also uses the GPL-2.0 license.
2. I do not consider myself the author of this project. The code for this project was primarily written using the AI ​​model Qwen4-35b-a3b-Ukisai-GSQ-RCQ-IQ3_s (vibe coding).
3. I was mainly responsible for planning, documentation, research, and testing; I did not write any code.

### Contributors

[Selur (hybrid@selur.de)](https://github.com/Selur)
- SIMD Optimizations
- Speed testing
- GitHub Actions compile code
- Meson build code
- Python wheel packaging
- Windows ARM64 support (VapourSynth-only builds)