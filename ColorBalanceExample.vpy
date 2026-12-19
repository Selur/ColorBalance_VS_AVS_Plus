# ColorBalance v0.8 example — VapourSynth API R4
#
# Load the dual AviSynth+/VapourSynth DLL manually, or copy
# ColorBalance_x64.dll into VapourSynth's plugins directory:
#   core.std.LoadPlugin(path=r"ColorBalance_x64.dll")
#
# Function: core.colorbalance.ColorBalance(clip, ...)
#   rs gs bs rm gm bm rh gh bh : float, -100..100 (default 0.0)
#   keep_luma    : int/bool, default True
#   curve_mode   : "gimp" (default) | "cinepaint"
#   coring       : int/bool, default True (legacy limited/full fallback)
#   matrix       : "auto" (default) | "601" | "709" | "2020"/"2020nc"
#   range        : "auto" | "full" | "limited" (default: see coring)
#   dither       : 0 = none, 1 = ordered (default), 2 = error_diffusion
#   out_sixteen_bit / outSixteenBit : bool, default False
#
# Input: 8-16 bit integer planar YUV420/422/444 or RGB (3 planes).
# Rejected: grayscale, floating point, YUVA and unsupported YUV layouts.
# Output matches the input bit depth/format; 16-bit input or
# out_sixteen_bit=True returns the 16-bit planar working clip.
# Sub-16-bit conversion uses the built-in resize.Point filter.
# Frame properties (_Matrix, _ColorRange, _Alpha, custom) are copied.

import os
import vapoursynth as vs

core = vs.core
plugin = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ColorBalance_x64.dll")
core.std.LoadPlugin(path=plugin)

clip = core.std.BlankClip(format=vs.YUV420P16, width=640, height=360,
                          length=24, color=[4096, 32768, 32768])

# All defaults: auto matrix/range, lightness preservation, ordered dither.
out = core.colorbalance.ColorBalance(clip)

# Named-parameter form:
# out = core.colorbalance.ColorBalance(clip, rm=50.0, matrix="709", range="limited")

# Explicit legacy coring form:
# out = core.colorbalance.ColorBalance(clip, coring=False, matrix="2020")

# Direct 16-bit output from an 8-bit source (skips down-conversion):
# out = core.colorbalance.ColorBalance(clip, rm=20.0, out_sixteen_bit=True)

out.set_output()
