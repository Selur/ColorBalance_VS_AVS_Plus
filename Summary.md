# Summary

## 1. Direction-change decisions

| #  | Original plan                                                        | Actual change                                                                                                                                                                                      | Reason                                                                                                                                                                                    |
|----|----------------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| 1  | x86 + x64 dual build                                                 | **x64 only**; `ColorBalance_x86.dll` removed                                                                                                                                                       | Encoutered compatibility issue and no 32-bit Avisynth is available on this machine for verification                                                                                       |
| 2  | MinGW toolchain (msys2 g++)                                          | **MSVC** (VS 2022 Community, MSVC 14.44, already installed; no new install)                                                                                                                        | Official `avisynth.dll` is MSVC-built: `AVS_Linkage` member-function pointers are 8 bytes (MSVC PMF ABI) vs 16 bytes in MinGW (Itanium ABI); cross-toolchain builds inevitably crash      |
| 3  | master headers (interface v15)                                       | **v3.7.5 tag headers** (matching the installed core), master backed up in `hdr_master/`                                                                                                            | master and 3.7.5 core have inconsistent vtable/enums; v15 environment creation returns NULL directly                                                                                      |
| 4  | Include `IsFloatSample()` exclusion check                            | **Remove the check**                                                                                                                                                                               | 3.7.5 headers lack this API (introduced in V15); 16-bit integer checks are sufficient                                                                                                     |
| 5  | Plan-specified code                                                  | v0.4 used FFmpeg (`libswscale` / `libavutil`) coefficients; **v0.5 step 3 changed to deriving 16.16 fixed-point coefficients from ITU-R BT.601 / BT.709 / BT.2020nc `(Kr, Kg, Kb)`**               | Step 3 required generalizing the matrix and eliminating 8-bit truncation; coefficients come directly from standard constants, making new matrices easy to add                             |
| 6  | Unforeseen core behavior                                             | Plugin/harness `PVideoFrame` always passed by **const reference**                                                                                                                                  | New core `GetWritePtr(PLANAR_G/Y)` has a writability check (`refcount==1`); pass-by-value copy AddRef returns NULL and crashes                                                            |
| 7  | Unforeseen                                                           | `ProcessYUV444` missing `keep_luma` Y-plane copy                                                                                                                                                   | Real bug found by end-to-end tests (420/422 had it, 444 did not)                                                                                                                          |
| 8  | Harness directly linked core                                         | `avisynth.lib` generated from `avisynth.def`                                                                                                                                                       | `lib.exe` cannot directly read System32 `avisynth.dll` (`LNK1107`)                                                                                                                        |
| 9  | Plan-specified code                                                  | Added optional `range` parameter while preserving old `coring` boolean semantics                                                                                                                   | Need to automatically read `_ColorRange` without breaking existing scripts with explicit `coring=true/false`                                                                              |
| 10 | Plan-specified code                                                  | When `matrix` omitted default `auto`; when `range` omitted and `coring` also omitted default `auto`                                                                                                | Scripts without metadata automatically read `_Matrix` / `_ColorRange`; explicit legacy parameter calls keep old behavior                                                                  |
| 11 | Plan-specified code (step 4)                                         | All wrapping in `ColorBalance::Create()`; `ColorBalance` class remains pure 16-bit `GenericVideoFilter`                                                                                            | Zero core changes, `MT_NICE_FILTER` unaffected; externally “input bit-depth/packing, output the same”                                                                                     |
| 12 | Plan hard-coded down-dither as `dither=0`                            | Added optional `dither` parameter (`-1` none / `0` ordered / `1` Floyd-Steinberg, default `0`), and calls `ConvertBits` with named parameters; old cores automatically fall back to default dither | Per plan “can also be made optional”; named parameters avoid parameter order/type differences across `ConvertBits` versions (this core’s `dither` is int; passing bool causes type error) |
| 13 | Plan-specified code (step 5 Fix #1: port original v0.26 integer HSL) | RGB `keep_luma` lightness preservation changed to new GIMP / FFmpeg `vf_colorbalance` floating-point algorithm (reference code provided by user), not porting original integer HSL round-trip      | Original integer algorithm has known rounding/wrap-around bugs; floating-point normalized version is mathematically exact round-trip for identity transform                               |

## 2. Current compatibility list

**Runtime environment**
- Avisynth+ 3.7.5 x64 (official installer; end-to-end verified 274/274); test environment creation probes downward from header interface version; current harness requires v8+ to test frame properties.
- Plugin imports only `KERNEL32.dll`; no VC++ runtime dependency.
- Frame-property interface probed as v8; on old cores `copyFrameProps` is skipped; in `auto` mode when properties cannot be read, fallback follows rules (`matrix` by resolution, `range` by `coring` parameter).
- Bit-depth/packing conversion relies on core-provided functions: `ConvertBits, ConvertToYUV422, ConvertToPlanarRGB/RGBA, ConvertToYUY2, ConvertToRGB24/32/48/64`; if missing, a clear error is reported (all present in Avisynth+ 3.x).
- 32-bit Avisynth (no build); MinGW-built plugin and official MSVC core are mutually incompatible (ABI conflict; general conclusion).

**Pixel formats (core processes only 16-bit planar; wrapper handles bit-depth/packing)**
- 16-bit: `YUV420P16 / YUV422P16 / YUV444P16 / RGBP16 / RGBAP16` (A plane copied directly)
- Planar RGB/RGBA `keep_luma=true` works (fixed in v0.7): new GIMP / FFmpeg `vf_colorbalance` floating-point HSL lightness preservation (original v0.26 integer algorithm has known bugs and was not adopted); YUV path keeps Y-plane copy semantics.
- 8 / 10 / 12 / 14-bit planar YUV 420/422/444 and planar RGB/RGBA: automatically promoted to 16-bit, processed, then reduced back to original depth
- Packed formats: `YUY2` (to YUV422 planar), `RGB24/RGB48` (to planar RGB), `RGB32/RGB64` (to planar RGBA); restored to original packed format after processing
- Output bit-depth and packing format match input (tests check `BitsPerComponent()` and `pixel_type` individually)
- New optional `outSixteenBit` (default `false`, v0.7): when `true`, returns the kernel’s 16-bit planar clip directly (`YUV420/422/444P16`, `RGBP16`, `RGBAP16`), skipping down-conversion and packing restoration (`YUY2/RGB24/RGB32` only support 8-bit; `RGB48/RGB64` inputs also return `RGBP16/RGBAP16`).
- Each plane’s pitch is taken from `GetPitch(PLANAR_U/V/A)` separately; no longer reuses the Y/R plane pitch (prevents out-of-bounds on frames with mismatched alignment).
- Rejected: Gray `Y8/Y16`, `YUVA420/422/444P16`, 32-bit float (`RGBPS`, etc.) are rejected with `ThrowError` at construction; YUV accepts only 420/422/444 layouts, with no fallback branches.

**Conversion matrix / range**
- BT.601, BT.709, BT.2020nc (non-constant luminance); `matrix` supports `601`, `709`, `2020`/`2020nc`, `auto`; case-insensitive and tolerates aliases such as `bt.709`, `Rec709`, `BT-2020nc`; unknown values throw.
- `matrix=auto`: reads frame property `_Matrix`; `1`→BT.709, `5/6`→BT.601, `9`→BT.2020nc; `2` (unspecified, common in ffms2/LSMASH) and missing property both fall back by resolution (`height >= 720`→709, otherwise 601); other unsupported `_Matrix` values throw.
- `range` (optional): `auto`, `full`, `limited` (also accepts aliases `pc/tv/video/mpeg/jpeg`). `auto` reads `_ColorRange`: `0`→full, `1`→limited/TV; unsupported values throw.
- Legacy interface compatibility: explicit `coring=true/false` still means limited/full; when explicit `coring` exists it takes precedence as the `range` fallback; when both `coring` and `range` are omitted, `range=auto` is used (missing property falls back to limited).
- limited/TV range clamping: Y 16..235, UV 16..240 (16-bit code values 4096..60160 / 4096..61440); full range 0..65535.
- Output frames pass through `_Matrix`, `_ColorRange`, and other frame properties via `copyFrameProps` (interface v8+); up/down conversion continues to pass them through via `ConvertBits`.

**Down-dither and range propagation (added in step 4, refined in step 5)**
- `dither` (optional, int): `-1` no dither, `0` ordered dither (default; fast and temporally stable), `1` Floyd-Steinberg error diffusion; applies only to down-conversion, not up-conversion. Starting in step 5, `dither` is unconditionally passed explicitly to `ConvertBits` (including `-1`), no longer relying on core defaults.
- Out-of-range values (e.g. `7`) throw.
- When up-converting and range is explicit (explicit `range` parameter or explicit `coring`), pass `fulls`/`fulld` to `ConvertBits` as named parameters (YUV only; RGB is always full): full-range sources are no longer compressed under limited assumptions (`255`→`65280`), but scaled to full range (`255`→`65535`).
- Down-conversion needs no explicit range: `ConvertBits` output carries `_ColorRange`; after core pass-through, down-conversion auto-detects consistently.
- Old-core fallback chain: named `dither`+`fulls`/`fulld` → named `dither` only → `ConvertBits(clip, bits)` default dither; no error.

**Numerical precision / resources**
- YUV↔RGB uses 16-bit fixed-point round-trip throughout; 444 pattern round-trip error no more than +-2, covering all 65536 16-bit neutral-gray code values.
- 8-bit input round-trip (`YV12 / YUY2 / RGB24 / RGB32`) on in-gamut data has error no more than +-2; 16-bit packed `RGB48/RGB64` round-trip is exact.
- Each instance keeps only 3 `uint16_t[65536]` LUTs (384 KB); the 6 curve tables are changed to construction-time temporary `std::vector<double>` and released after construction.
- Matrix/range coefficients are generated once in the constructor from `(Kr, Kg, Kb)`.

**Boundaries**
- `ColorBalance` only handles channel color shifts within the input’s native matrix/range; it does not perform BT.709↔BT.2020 gamut conversion, nor PQ/HLG/linear-light EOTF conversion; those should be delegated to `z_ConvertFormat` / `fmtconv`.
- Bit-depth/packing conversion only does “same-format round-trip”, no semantic transformation beyond color space or bit-depth; out-of-gamut pixels are still clamped, and round-trip is not guaranteed to be identity.

**Build**
- `build.bat`: one-click MSVC x64 build (`/utf-8`), produces `ColorBalance.dll` (= `ColorBalance_x64.dll`).
- Test harness: `cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp /Fe:TestHarness2.exe /link avisynth.lib`, run `TestHarness2.exe ColorBalance_x64.dll`.

## 3. Step 3 implementation summary

1. Matrix generalization: `{kr, kg, kb}` table + unified forward/inverse transform formulas; adding BT.2020nc and future standard matrices requires only one constant row.
2. Automatic metadata: `matrix=auto` and `range=auto` read `_Matrix` / `_ColorRange`; parsed per frame, compatible with frame-varying metadata.
3. Property pass-through: copy input frame properties before returning from `GetFrame`.
4. Review fixes: removed 8-bit truncation in `RGB16_to_YUV16`; explicitly reject Gray/YUVA/unknown YUV layouts; strict matrix string parsing; LUT memory reduced to about 1/8; corrected plane width/height arguments for T5/T6 in `TestHarness2`.
5. Explicitly not done: HDR transfer functions, gamut mapping, linear-light blending; keep filter responsibility single.

## 4. Step 4 implementation summary

1. Wrapper location: `Create()` performs “packed→planar, up-convert→16-bit, core processing, down-convert to original depth, restore packing”; core class unchanged.
2. Early rejection: 32-bit float, Gray, YUVA throw before conversion to avoid unnecessary `ConvertBits` overhead.
3. Down-dither: added `dither` parameter; calls `ConvertBits` with named parameters, falls back automatically on failure.
4. Test adjustments: original “8-bit rejected” assertion changed to “output bit-depth/packing matches input + round-trip error check”; added cases for `YUY2 / RGB24 / RGB32 / RGB48 / RGB64 / 8-14-bit planar formats / frame-property pass-through / dither values` (harness total 223 items).
5. Explicitly not done: no resampling beyond bit-depth, no gamut conversion, no HDR transfer-function handling.

## 5. Step 5 implementation summary

1. RGB `keep_luma` fix (high): `ProcessPlanarRGB` now preserves lightness using new GIMP / FFmpeg `vf_colorbalance` floating-point HSL algorithm (`PreserveLightness16`: H/S from adjusted pixel, L from original pixel, `HueToRgb` reconstruction, `lrintf` rounding/clamping); original v0.26 integer HSL was not ported (known bugs).
2. `_Matrix=2` fallback (high): unspecified falls back heuristically by resolution (720 lines), no longer throws; other unsupported values still throw.
3. `ConvertBits` call refinement (medium): `dither` unconditionally passed explicitly (including `-1`); when up-converting, explicit range is converted to `fulls`/`fulld` named parameters (YUV only); old-core fallback chain preserved.
4. Pitch fix (medium): V plane for YUV420/422/444 and A plane for RGB each use their own `GetPitch`.
5. Dead-code cleanup (low): `dither` parsing simplified to `AsInt(0)` (signature `[dither]i`; `IsBool` branch cannot trigger).
6. New `outSixteenBit` parameter: `args[16]` (default `false`); when `true`, returns kernel 16-bit planar clip directly, skipping down-conversion and packing restoration.
7. Tests: T4 changed to `keep_luma=false` pure LUT comparison; added T19a-d (RGB lightness-preservation exact mirror comparison, L preservation ≤1, gray symmetric identity), T20a/b (`outSixteenBit` for each format); T15 `_Matrix=2` changed to fallback verification; T18 adds actual frame fetch for 10/12/14-bit. Harness total 274 items, all pass.
8. Explicitly not done: lightness preservation only for planar RGB path (YUV path keeps Y-plane copy semantics); `outSixteenBit` performs no format conversion, only skips restoration.