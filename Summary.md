# ColorBalance Project Summary

## Direction Changes and Decisions

| #  | Original Plan                                                                               | Final Adjustment                                                                                                                                                                                                                                                                                                                                                                                                                                                         | Reason                                                                                                                                                                                                                         |                                                                                                                                                                                                  |                                                                                                   |
|----|---------------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------|
| 1  | Dual x86 + x64 builds                                                                       | x64 only; `ColorBalance_x86.dll` has been deleted                                                                                                                                                                                                                                                                                                                                                                                                                        | Decided to drop 32-bit due to compatibility issues; no 32-bit AviSynth is installed on this machine for verification                                                                                                           |                                                                                                                                                                                                  |                                                                                                   |
| 2  | MinGW toolchain (msys2 g++)                                                                 | MSVC (VS 2022 Community, MSVC 14.44; already installed, no new installation needed)                                                                                                                                                                                                                                                                                                                                                                                      | Official `avisynth.dll` is built with MSVC: `AVS_Linkage` member function pointers are 8 bytes (MSVC PMF ABI) vs. 16 bytes in MinGW (Itanium ABI); cross-toolchain calls will crash                                            |                                                                                                                                                                                                  |                                                                                                   |
| 3  | `master` headers (interface v15)                                                            | `v3.7.5` tag headers (matching the installed core); `master` backed up in `hdr_master/`                                                                                                                                                                                                                                                                                                                                                                                  | `master` and the 3.7.5 core have mismatched vtables/enums; v15 environment creation returns `NULL` directly                                                                                                                    |                                                                                                                                                                                                  |                                                                                                   |
| 4  | Include `IsFloatSample()` exclusion check                                                   | Removed this check                                                                                                                                                                                                                                                                                                                                                                                                                                                       | The 3.7.5 headers do not have this API (introduced in v15); the 16-bit integer check is sufficient                                                                                                                             |                                                                                                                                                                                                  |                                                                                                   |
| 5  | Code specified by the plan document                                                         | v0.4 used FFmpeg (`libswscale`/`libavutil`) coefficients; v0.5 Step 3 switched to deriving 16.16 fixed-point coefficients from `(Kr, Kg, Kb)` of `ITU-R BT.601/BT.709/BT.2020nc`                                                                                                                                                                                                                                                                                         | Step 3 required generalizing matrices and eliminating 8-bit truncation; deriving coefficients directly from standard constants makes adding new matrices easier                                                                |                                                                                                                                                                                                  |                                                                                                   |
| 6  | Core code behavior                                                                          | Pass `PVideoFrame` by `const` reference throughout the plugin and harness                                                                                                                                                                                                                                                                                                                                                                                                | The new core's `GetWritePtr(PLANAR_G/Y)` checks writability (`refcount==1`); passing by value calls `AddRef`, returning `NULL` and causing a crash                                                                             |                                                                                                                                                                                                  |                                                                                                   |
| 7  | Unforeseen                                                                                  | Added Y-plane copy for `keep_luma` in `ProcessYUV444`                                                                                                                                                                                                                                                                                                                                                                                                                    | Real bug caught by end-to-end testing (present in 420/422, missing in 444)                                                                                                                                                     |                                                                                                                                                                                                  |                                                                                                   |
| 8  | Harness links directly against core                                                         | `avisynth.lib` generated from `avisynth.def`                                                                                                                                                                                                                                                                                                                                                                                                                             | `lib.exe` cannot read System32's `avisynth.dll` directly (`LNK1107`)                                                                                                                                                           |                                                                                                                                                                                                  |                                                                                                   |
| 9  | Code specified by the plan document                                                         | Added optional `range` parameter while preserving the legacy `coring` boolean parameter semantics                                                                                                                                                                                                                                                                                                                                                                        | Needed automatic `_ColorRange` reading without breaking existing scripts that explicitly pass `coring=true/false`                                                                                                              |                                                                                                                                                                                                  |                                                                                                   |
| 10 | Code specified by the plan document                                                         | Default `matrix` to `auto` when omitted; default `range` to `auto` when both `range` and `coring` are omitted                                                                                                                                                                                                                                                                                                                                                            | Lets scripts without metadata automatically read `_Matrix`/`_ColorRange`; explicit legacy parameter calls keep their original behavior                                                                                         |                                                                                                                                                                                                  |                                                                                                   |
| 11 | Code specified by the plan document (Step 4)                                                | Placed the entire wrapper layer in `ColorBalance::Create()`, keeping the `ColorBalance` class itself a pure 16-bit `GenericVideoFilter`                                                                                                                                                                                                                                                                                                                                  | Zero changes to the core, `MT_NICE_FILTER` unaffected; externally "whatever bitdepth/packing goes in, the same comes out"                                                                                                      |                                                                                                                                                                                                  |                                                                                                   |
| 12 | Plan hardcoded downscaling dither to `dither=0`                                             | Added optional `dither` parameter (`-1` none / `0` ordered / `1` Floyd-Steinberg, default `0`), invoking `ConvertBits` with named arguments; older cores automatically fall back to default dithering                                                                                                                                                                                                                                                                    | Plan noted "can also be made an optional parameter if needed"; named arguments avoid parameter order/type differences across `ConvertBits` versions (this core uses `int` for `dither`, so passing `bool` causes a type error) |                                                                                                                                                                                                  |                                                                                                   |
| 13 | Code specified by the plan document (Step 5 Fix #1: port original v0.26 integer HSL)        | RGB `keep_luma` lightness preservation switched to the newer GIMP/FFmpeg `vf_colorbalance` floating-point algorithm (reference code provided by user) instead of porting the original integer HSL round-trip                                                                                                                                                                                                                                                             | The original integer algorithm had known rounding/wrap-around bugs; the normalized floating-point version is mathematically exact on the identity transform                                                                    |                                                                                                                                                                                                  |                                                                                                   |
| 14 | Step 6 split `ColorBalance.cpp` into `src/cb_core.{h,cpp}`+`src/cb_avs.cpp`+`src/cb_vs.cpp` | MSVC x64 DLL exports both `AvisynthPluginInit3` and `VapourSynthPluginInit2`; AVS code moved into `src/cb_avs.cpp`, and the source file is no longer `ColorBalance.cpp`; core loops generalized with `PlaneRO`/`PlaneRW` and odd-dimension clamping                                                                                                                                                                                                                      | Matches the planned directory structure and single-DLL dual-entry goal; existing AVS behavior remains at 278/278                                                                                                               |                                                                                                                                                                                                  |                                                                                                   |
| 15 | Step 6 VS non-16-bit conversion uses the built-in `resize` plugin                           | Chains `com.vapoursynth.resize`'s `Point` via `vsapi->getPluginByID`/`vsapi->invoke`; no custom bitdepth conversion code. `dither` `0/1/2` maps to `"none"`/`"ordered"`/`"error_diffusion"` (upscaling is always `"none"`); YUV only passes `range_in_s`/`range_s` when range is explicitly fixed, otherwise `resize` reads `_ColorRange` per frame                                                                                                                      | Reuses built-in `resize` per user clarification and maps parameters per plan; avoids reimplementing conversion/dithering logic                                                                                                 |                                                                                                                                                                                                  |                                                                                                   |
| 16 | Step 6 VS RGB plane order and Alpha                                                         | The VS frontend reads and writes directly in standard plane order `0=R, 1=G, 2=B`; Alpha is preserved via frame property copying (`_Alpha`). Testing on this machine showed `AvsCompat` maps AviSynth RGB accessors to VS planes `2,0,1`, so only cross-tests rotate RGB before/after calling AviSynth, and VS plugin direct plane semantics are asserted separately                                                                                                     | Matches plan requirements and VapourSynth conventions; keeps test-environment workarounds out of the plugin                                                                                                                    |                                                                                                                                                                                                  |                                                                                                   |
| 17 | Step 6 VS parameters and properties                                                         | Keeps plugin ID `com.github.colorbalancefilter.colorbalance`, namespace `colorbalance`, function `ColorBalance`, version `1.0`; accepts both `out_sixteen_bit` and `outSixteenBit` (errors if both are given and disagree); retains `coring` fallback; rejects non-finite adjustment values; resolves `_Matrix`/`_ColorRange` per frame, reporting errors via `setFilterError`; copies all properties with `newVideoFrame(..., propSrc, core)`; filter mode `fmParallel` | Preserves legacy compatibility while providing snake_case naming, safe per-frame error reporting, and automatic property/Alpha preservation                                                                                    |                                                                                                                                                                                                  |                                                                                                   |
| 18 | Step 6 build configuration                                                                  | `build.bat [both\                                                                                                                                                                                                                                                                                                                                                                                                                                                        | avs\                                                                                                                                                                                                                           | vs]` using `CB_ENABLE_AVS`/`CB_ENABLE_VS` macros and `/std:c++17`; VS API v4 headers bundled in the repo under `vapoursynth/`; default artifact `ColorBalance_x64.dll` exports both entry points | Default dual-host build, reproducible VS headers, and separate AVS-only / VS-only builds verified |

---

## Current Compatibility

### Frontends

**Avisynth+**
- Avisynth+ 3.7.5 x64
  - Test environment creation probes downward from the header interface version; test files require v8+ to verify frame properties
  - Plugin imports only `KERNEL32.dll`, with no VC++ runtime dependency
- Frame property interface
  - Probed for v8
  - Skips `copyFrameProps` on older cores
  - Falls back according to rules when properties cannot be read in `auto` mode:
    - `matrix` → BT.709, `range` → `coring` parameter
- bitdepth/packed conversions rely on built-in core functions:
  - `ConvertBits, ConvertToYUV422, ConvertToPlanarRGB/RGBA, ConvertToYUY2, ConvertToRGB24/32/48/64`
  - Reports an explicit error if missing (all are present in Avisynth+ 3.x)
- 32-bit Avisynth support dropped
  - MinGW-built plugins are incompatible with the official MSVC core (ABI conflict)

**VapourSynth (API R4)**
- Plugin ID `com.github.colorbalancefilter.colorbalance`
  - Non-16-bit input/output requires the built-in `resize` plugin
- Input
  - 8–16-bit integer planar YUV420/422/444 and RGB (3 planes)
  - Rejects grayscale, floating-point, YUVA/non-3-plane layouts, and other YUV layouts (e.g., YUV411/410/440)
  - Alpha is carried via the `_Alpha` frame property and preserved by frame property copying
- Output
  - Matches input format/bitdepth
  - 16-bit input or `out_sixteen_bit=true`/`outSixteenBit=true` returns the 16-bit planar working clip
  - Non-16-bit up/down-scaling chains the built-in `resize.Point`
  - `dither` `0/1/2` maps to `"none"`/`"ordered"`/`"error_diffusion"` when downscaling; upscaling uses `"none"`.
- Explicit `range`/`coring` for YUV
  - Passes `range_in_s`/`range_s` to `resize`
  - When `range="auto"` (default), omits them—`resize` reads `_ColorRange` per frame
- Automatic matrix/range resolution and all math operations are shared with AviSynth+ in `src/cb_core.cpp`
- All frame properties (`_Matrix`, `_ColorRange`, `_Alpha`, custom properties) are copied by `newVideoFrame(..., propSrc, core)`
- Unsupported `_Matrix`/`_ColorRange` values in `auto` mode report errors via `setFilterError`
- Filter runs in `fmParallel`; state is read-only after creation
- RGB plane order follows VapourSynth convention `0=R, 1=G, 2=B`
- Parameters use snake_case and accept the `outSixteenBit` alias (errors if both are given and disagree)

### Format Compatibility

The core processes only 16-bit planar formats; the wrapper layer handles bitdepth and packed format (Packed YUV/RGB) conversions.

**Pixel Formats**
- 16-bit: `YUV420P16/YUV422P16/YUV444P16/RGBP16/RGBAP16` (A plane copied directly)
- `keep_luma=true` works for Planar RGB/RGBA (fixed in v0.7):
  - Newer GIMP/FFmpeg `vf_colorbalance` floating-point HSL lightness preservation; YUV path continues to copy the Y plane verbatim
- 8/10/12/14-bit planar YUV 420/422/444 and planar RGB/RGBA: automatically upscaled to 16-bit for processing, then downscaled back to the original bitdepth
- Packed formats: YUY2 (converted to planar YUV422), RGB24/RGB48 (converted to planar RGB), RGB32/RGB64 (converted to planar RGBA), converted back to the original packed format after processing
- Output bitdepth and packed format match input (tests check `BitsPerComponent()` and `pixel_type` item by item)
- Optional `outSixteenBit` (default `false`, v0.7):
  - When `true`, directly returns the core 16-bit planar clip, skipping downscaling and re-packing (RGB48/RGB64 inputs likewise return RGBP16/RGBAP16)
- Each plane's pitch is retrieved independently of `GetPitch()`, never reusing the Y/R plane pitch
- Rejected with error (`ThrowError`):
  - Grayscale Y8/Y16, YUVA420/422/444P16, 32-bit float (RGBPS, etc.)
  - YUV accepts only 420/422/444 layouts; other subsampling structures are rejected

**Conversion Matrix / Range**
- BT.601, BT.709, BT.2020nc (non-constant luminance)
  - `matrix` supports `601`, `709`, `2020`/`2020nc`, `auto`
  - Case-insensitive
  - Tolerates aliases such as `bt.709`, `Rec709`, `BT-2020nc`
  - Rejects unknown values
- `matrix=auto`:
  - Reads frame property `_Matrix`
  - `1` → BT.709
  - `5`/`6` → BT.601
  - `9` → BT.2020nc
  - `2` (unspecified, common in ffms2/LSMASH) and missing property also fall back to BT.709
  - Rejects unknown values
- `range` (optional):
  - `auto`, `full`, `limited`
  - Accepts aliases such as `pc`/`tv`/`video`/`mpeg`/`jpeg`
  - `auto` reads `_ColorRange`:
    - `0` → full
    - `1` → limited/TV
    - Rejects other values
- Legacy parameter compatibility:
  - Explicit `coring=true`/`false`
  - Still means limited/full; when explicit `coring` is present, it takes priority as the `range` fallback; when both `coring` and `range` are omitted, `range=auto` is used (missing property falls back to limited).
- Limited/TV range clamping:
  - Y `16~235`, UV `16~240` (16-bit: `4096~60160` / `4096~61440`)
  - Full `0~65535`
- Output frames pass through `_Matrix`, `_ColorRange`, and other frame properties via `copyFrameProps` (interface v8+)
- `ConvertBits` continues to pass properties through during up/down-scaling

---

## Processing Behavior and Technical Boundaries

### Downscaling Dither and Range Propagation

- **`dither` (optional, int)**
  - `-1`: No dithering.
  - `0`: Ordered dithering (default; fast and temporally stable).
  - `1`: Floyd-Steinberg error diffusion.
  - Applies only when downscaling; upscaling never dithers; out-of-range values (e.g., `7`) raise an error.
  - Starting in Step 5, passed unconditionally and explicitly to `ConvertBits` (including `-1`), no longer relying on core defaults.
- **Upscaling Range Handling**
  - Only for YUV with explicit `range` or `coring`, passes `fulls`/`fulld` via named arguments; RGB is always full.
  - Prevents full-range sources from being compressed under limited-range assumptions: scales full swing `255 → 65535` instead of `255 → 65280`.
- **Downscaling Range Handling**
  - No need to specify `range` explicitly: `ConvertBits` outputs carry `_ColorRange`, which passes through the core and is automatically detected during downscaling.
- **Older Core Compatibility**
  - Falls back in the following order:
    1. Named arguments `dither` + `fulls`/`fulld`.
    2. Named argument `dither` only.
    3. `ConvertBits(clip, bits)`, using default dithering.

### Numerical Precision and Resources

- **Conversion Precision**
  - YUV↔RGB round-trips stay in 16-bit fixed-point throughout; 444 pattern round-trip error is within ±2, covering all 65,536 16-bit neutral gray code values.
  - 8-bit inputs (YV12/YUY2/RGB24/RGB32) have round-trip error within ±2 on in-gamut data.
  - 16-bit packed RGB48/RGB64 round-trips are exact.
- **Memory Usage**
  - Each instance retains only 3 `uint16_t[65536]` LUTs (384 KB).
  - The 6 curve tables were changed to temporary `std::vector<double>` during construction and freed once built.
- **Coefficient Generation**
  - Matrix/range coefficients are generated once in the constructor from `(Kr, Kg, Kb)`.

### Technical Boundaries

- **Color Processing**
  - Only handles channel color-balance adjustments within the input's native matrix/range.
  - Does not perform BT.709↔BT.2020 gamut conversion or PQ/HLG/linear-light EOTF conversion; delegate those operations to `z_ConvertFormat`/`fmtconv`.
- **Format Conversion**
  - bitdepth/packed conversions perform same-format round-trips only, without colorspace or other semantic transforms.
  - Out-of-gamut pixels are still clamped, so round-trips are not guaranteed to be identical.

---

## Build and Testing

- **Build**
  - Command: `build.bat [both|avs|vs]`, defaulting to `both`.
  - Uses MSVC x64 C++17 (`/std:c++17 /utf-8`), selecting entry points via `CB_ENABLE_AVS`/`CB_ENABLE_VS` macros.
  - Default output `ColorBalance_x64.dll` exports both `AvisynthPluginInit3` and `VapourSynthPluginInit2`.
  - Supports standalone `avs` or `vs` builds; VS-only does not require AviSynth headers.
  - VS API v4 headers are bundled in the repo under `vapoursynth/`.
- **AviSynth+ Tests**
  - Compile:
    ```bat
    cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp /Fe:TestHarness2.exe /link avisynth.lib
    ```
  - Run: `TestHarness2.exe ColorBalance_x64.dll`
  - Result: 278/278 checks passed.
- **VapourSynth Tests**
  - Run: `python TestVSConsistency.vpy [path\to\ColorBalance_x64.dll]`
  - Result: 1,455 checks, 0 failures.
  - Dependencies: numpy, Python VapourSynth API R4, and `AvsCompat` for cross-testing.

---

## Staged Implementation Log

Steps 1–2 omitted.

### Step 3 Implementation Summary

- **Matrix Generalization**
  - Introduced `{kr, kg, kb}` table and unified forward/inverse transform formulas.
  - Added BT.2020nc; future standard matrices only require adding one row of constants.
- **Automatic Metadata**
  - `matrix=auto` and `range=auto` read `_Matrix`/`_ColorRange`.
  - Resolved per frame to handle dynamically changing metadata.
- **Frame Property Pass-through**
  - Copies input frame properties before `GetFrame` returns.
- **Review and Fixes**
  - Removed 8-bit truncation in `RGB16_to_YUV16`.
  - Explicitly rejected grayscale, YUVA, and unknown YUV layouts.
  - Enforced strict matrix string parsing.
  - Reduced LUT memory to ~1/8 of the original.
  - Fixed T5/T6 plane width/height arguments in `TestHarness2`.

### Step 4 Implementation Summary

- **Wrapper Layer Adjustment**
  - Completed the full pipeline inside `Create()`:
    1. Convert packed formats to planar.
    2. Upscale to 16-bit.
    3. Core processing.
    4. Downscale back to original bitdepth.
    5. Convert back to packed format.
  - Core class remains unchanged.
- **Input Validation**
  - Rejects 32-bit float, grayscale, and YUVA before conversion to avoid unnecessary `ConvertBits` overhead.
- **Downscaling Dither**
  - Added `dither` parameter, invoking `ConvertBits` with named arguments and automatically falling back on failure.
- **Test Adjustments**
  - Changed the previous "reject 8-bit" behavior to:
    - Output bitdepth and packed format match input.
    - Check round-trip error.
  - Added tests for `YUY2/RGB24/RGB32/RGB48/RGB64`, 8–14-bit planar formats, frame property pass-through, and `dither` values.
  - 223 total tests.

### Step 5 Implementation Summary

- **RGB `keep_luma` Fix**
  - Added lightness preservation to `ProcessPlanarRGB` using the newer GIMP/FFmpeg `vf_colorbalance` floating-point HSL algorithm (`PreserveLightness16`):
    - Take H/S from the adjusted pixel and L from the original pixel.
    - Reconstruct with `HueToRgb`.
    - Round with `lrintf` and clamp.
  - Did not port the original v0.26 integer HSL (known bugs).
- **Matrix Fallback**
  - `_Matrix=2` (unspecified) falls back to BT.709 instead of erroring; other unsupported values still error.
- **`ConvertBits` Invocation Polish**
  - `dither` is passed explicitly and unconditionally (including `-1`).
  - Explicit `range` is converted to `fulls`/`fulld` named arguments during upscaling for YUV only.
  - Retained the older-core fallback chain.
- **Pitch Fixes**
  - V planes of YUV420/422/444 and A planes of RGB each retrieve their own `GetPitch()`.
- **Parameter Cleanup**
  - Simplified `dither` parsing to `AsInt(0)`; with signature `[dither]i`, the `IsBool` branch is unreachable.
- **New `outSixteenBit` Parameter**
  - `args[16]`, default `false`.
  - When `true`, directly returns the core 16-bit planar clip, skipping downscaling and re-packing.
- **Tests**
  - Changed T4 to `keep_luma=false` pure LUT comparison.
  - Added:
    - T19a–d: RGB lightness preservation exact mirror comparison, L preservation ≤1, gray symmetric identity.
    - T20a/b: `outSixteenBit` across formats.
  - Updated T15 to verify `_Matrix=2` fallback.
  - Extended T18 to actually fetch 10/12/14-bit frames.
  - 274 total checks in harness, all passing.

### Step 6 Implementation Summary

- **Source Split**
  - `src/cb_core.h` / `src/cb_core.cpp`: host-agnostic 16-bit core handling:
    - Fixed-point matrix conversion, LUT construction, `PreserveLightness16`.
    - Parameter parsing returning error strings.
    - Stride-aware `ProcessYUV`/`ProcessPlanarRGB`.
  - `src/cb_avs.cpp`: AviSynth+ frontend and `AvisynthPluginInit3`.
  - `src/cb_vs.cpp`: VapourSynth API v4 frontend and `VapourSynthPluginInit2`.
  - Removed obsolete root `ColorBalance.cpp`; AVS behavior remains unchanged (`TestHarness2.exe` 278/278).
- **VapourSynth Frontend**
  - Supports 8–16-bit integer planar YUV420/422/444/RGB.
  - Non-16-bit inputs invoke built-in `resize.Point` via `vsapi->getPluginByID(VSH_RESIZE_PLUGIN_ID)`/`vsapi->invoke` to upscale to 16-bit, run through the shared core, and downscale back as needed.
    - No downscaling when `out_sixteen_bit`/`outSixteenBit=true` or input is already 16-bit.
  - `dither` mapping:
    - `0` → `"none"`
    - `1` → `"ordered"`
    - `2` → `"error_diffusion"`
    - Upscaling always uses `"none"`.
  - Passes `range_in_s`/`range_s` when YUV range is explicitly specified; omits them in `auto` mode so `resize` reads `_ColorRange`.
- **Parameters and API**
  - Uses snake_case parameters and accepts the `outSixteenBit` alias; errors if both are given and disagree.
  - Retains `coring` as `range` fallback.
  - Rejects non-finite adjustment values.
  - Preserves plugin ID, namespace, function name, and version.
  - Filter mode is `fmParallel`; core is read-only after creation.
- **Frame Processing**
  - Resolves `_Matrix`/`_ColorRange` per frame; unsupported values are reported via `setFilterError`.
  - `newVideoFrame(..., src, core)` copies all frame properties, including `_Matrix`, `_ColorRange`, `_Alpha`, and custom properties.
  - RGB reads/writes directly in standard VS plane order: `0=R, 1=G, 2=B`, with no remapping.
  - Generic YUV loop handles 420/422/444 subsampling strides and clamps odd dimensions.
- **Build**
  - `build.bat [both|avs|vs]` with `CB_ENABLE_AVS`/`CB_ENABLE_VS` and `/std:c++17`.
  - Default dual-entry DLL exports `AvisynthPluginInit3` and `VapourSynthPluginInit2`.
  - Verified standalone AVS-only and VS-only build modes; VS headers copied to `vapoursynth/`.
- **Tests**
  - Added `TestVSConsistency.vpy`: 1,455 checks, 0 failures.
  - Coverage:
    - Tolerance-0 cross-host 16-bit output for YUV420/422/444/RGB.
    - `keep_luma`, `curve_mode`.
    - Matrix/range boundaries and `_Matrix`/`_ColorRange` auto-resolution and fallbacks.
    - 8–14-bit normalization against explicit `resize.Point` chains.
    - `dither`, parameter aliases, and frame property preservation.
    - RGB odd dimensions and plane semantics.
    - Rejection of invalid inputs, parameters, and properties.
  - **`AvsCompat` Test Environment Limitations**
    - Does not forward VS frame properties.
    - Lacks `ConvertBits`.
    - Maps RGB planes to `2,0,1`.
    - Tests therefore rotate RGB around the AviSynth boundary to compensate and compare explicit AviSynth boundary parameters against VS `auto`.
