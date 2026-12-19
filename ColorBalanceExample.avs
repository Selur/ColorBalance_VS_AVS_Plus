### ColorBalance v0.9 example — AviSynth+ ###
### (VapourSynth users: see ColorBalanceExample.vpy.)
### Any input bit depth / packing: 8/10/12/14-bit planar YUV & RGB, and packed
### YUY2 / RGB24 / RGB32 / RGB48 / RGB64 are converted internally, processed at
### 16-bit, then scaled back to the original bit depth and packing.
### Rejected: grayscale (Y8/Y16), YUVA*, 32-bit float.
### Parameters: clip, rs gs bs rm gm bm rh gh bh, keep_luma, curve_mode, coring,
###             matrix, range, dither, outSixteenBit ###
###
### matrix: "601" | "709" | "2020" ("2020nc") | "auto" (default; case-insensitive)
###   auto reads frame property _Matrix: 1 -> BT.709, 5/6 -> BT.601, 9 -> BT.2020nc;
###   2 (unspecified, common with ffms2/LSMASH) and absent both fall back to BT.709.
### curve_mode: "gimp" (default; GIMP transfer curves) | "cinepaint"
###   (replaces the old clone_gimp bool; case-insensitive).
### range: "auto" | "full" | "limited" (optional; case-insensitive)
###   auto reads frame property _ColorRange: 0 -> full, 1 -> limited/TV;
###   when absent, uses the coring parameter (default: limited).
### Legacy coring=true/false still explicitly selects limited/full range.
### dither (optional, int, scale-down only): 0 = none, 1 = ordered (default),
###   2 = Floyd-Steinberg. Requires Avisynth+ 3.x ConvertBits; older cores fall
###   back to the default dither.
### outSixteenBit (optional, bool, default false): when true, returns the 16-bit
###   planar clip directly (YUV420/422/444P16, RGBP16, RGBAP16) without scaling
###   back down or re-packing (YUY2/RGB24/RGB32 are 8-bit only; RGB48/RGB64
###   inputs also come back as RGBP16/RGBAP16).
### keep_luma=true preserves luminosity for YUV (Y plane untouched) and RGB
###   (modern GIMP/FFmpeg float HSL lightness preservation).
### ColorBalance does not convert between color spaces or transfer functions.
### Use avsresize (z_ConvertFormat) / fmtconv for 709 <-> 2020, PQ/HLG, etc.

#LoadPlugin("ColorBalance.dll")

ColorYUV(BlankClip(pixel_type="YUY2"),showyuv=true).BilinearResize(448,600).ConvertBits(16).ConvertToPlanarRGB()

### Automatic matrix/range detection from frame properties:
ColorBalance(last, \
 0.0,0.0,0.0, \
 0.0,0.0,0.0, \
 0.0,0.0,0.0, \
 true, "gimp", true, "auto", "auto")

### Explicit BT.709, limited/TV range (legacy coring form):
#ColorBalance(last, 0,0,0, 0,50,0, 0,0,0, true, "gimp", true, "709")

### Explicit BT.2020 non-constant luminance, full range:
#ColorBalance(last, 0,0,0, 0,50,0, 0,0,0, true, "gimp", false, "2020")

### 8-bit / packed input works as-is (no manual ConvertBits needed):
#ColorBalance(last, 0,0,0, 0,50,0, 0,0,0, false, "gimp", true, "auto", "auto", 1)

### 16-bit YUV example:
#ColorYUV(BlankClip(pixel_type="YUY2"),showyuv=true).BilinearResize(448,600).ConvertBits(16)
#ColorBalance(last, 0,0,0, 0,50,0, 0,0,0, false, "gimp", true, "auto", "auto")

### AvsP marked script ###
# ColorYUV(BlankClip(pixel_type="YUY2"),showyuv=true).BilinearResize(448,600).ConvertBits(16).ConvertToPlanarRGB()
#
# [ColorBalance=1]
# ColorBalance(last, \
# [<separator="Shadows">] \
# [<"S: Cyan-Red", -100.0, 100.0, 0.0>],[<"S: Magenta-Green", -100.0, 100.0, 0.0>],[<"S: Yellow-Blue", -100.0, 100.0, 0.0>], \
# [<separator="Midtones">] \
# [<"M: Cyan-Red", -100.0, 100.0, 0.0>],[<"M: Magenta-Green", -100.0, 100.0, 0.0>],[<"M: Yellow-Blue", -100.0, 100.0, 0.0>], \
# [<separator="Highlights">] \
# [<"H: Cyan-Red", -100.0, 100.0, 0.0>],[<"H: Magenta-Green", -100.0, 100.0, 0.0>],[<"H: Yellow-Blue", -100.0, 100.0, 0.0>], \
# Select([<"Keep Luma", 0, 1, 0>], false, true), \
# Select([<"Curve mode: GIMP / CinePaint", 0, 1, 1>], "cinepaint", "gimp"), \
# Select([<"Coring (TV range)", 0, 1, 0>], false, true), \
# "auto", 1) \
# [/ColorBalance]
### AvsP marked script ###