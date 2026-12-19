# ColorBalance - VapourSynth front end cross-consistency and behavior tests
#
# Run from the repository root (uses the freshly built ColorBalance_x64.dll):
#     python TestVSConsistency.vpy
# or pass a DLL path explicitly:
#     python TestVSConsistency.vpy path\to\ColorBalance_x64.dll
#
# Requires Python VapourSynth (API R4) and numpy, plus the built-in AvsCompat
# plugin (C:\Program Files\VapourSynth\core\plugins\AvsCompat.dll) for the
# AviSynth+ <-> VapourSynth comparison. Native 16-bit AviSynth+ calls are
# compared bit-exactly (tolerance = 0); sub-16-bit conversion is verified
# against an explicit resize.Point chain because AvsCompat does not implement
# AviSynth's ConvertBits.
#
# Note: the installed AvsCompat build maps AviSynth's PLANAR_R/G/B accessors
# onto VapourSynth planes 2,0,1 for RGB. The helper below rotates RGB around
# the AviSynth call so both filters see semantic R/G/B; the first test section
# verifies the VapourSynth plugin itself uses the standard plane order
# 0=R, 1=G, 2=B.

import os
import sys
import traceback

import numpy as np
import vapoursynth as vs

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
DLL = sys.argv[1] if len(sys.argv) > 1 else os.path.join(SCRIPT_DIR, "ColorBalance_x64.dll")

core = vs.core
core.std.LoadPlugin(path=DLL)
core.avs.LoadPlugin(path=DLL)

checks = 0
fails = 0


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print("FAIL:", msg)


def make_format(family, bits, subw=0, subh=0):
    return core.query_video_format(family, vs.INTEGER, bits, subw, subh)


def rand_clip(fmt, w, h, frames=1, seed=123):
    base = core.std.BlankClip(format=fmt, width=w, height=h, length=frames, color=[0, 0, 0])
    rng = np.random.default_rng(seed)
    maxv = (1 << fmt.bits_per_sample) - 1
    f0 = base.get_frame(0)
    shapes = [np.asarray(f0[p]).shape for p in range(f0.format.num_planes)]
    datas = []
    for _ in range(frames):
        planes = []
        for sh in shapes:
            if fmt.bits_per_sample == 8:
                planes.append(rng.integers(0, 256, size=sh, dtype=np.uint8))
            elif fmt.bits_per_sample <= 16:
                planes.append(rng.integers(0, maxv + 1, size=sh, dtype=np.uint32).astype(np.uint16))
            else:
                planes.append(rng.integers(0, maxv + 1, size=sh, dtype=np.uint32))
        datas.append(planes)

    def mod(n, f):
        g = f.copy()
        for p in range(f.format.num_planes):
            arr = np.asarray(g[p])
            if arr.dtype.itemsize == 1:
                arr[:] = datas[n][p].astype(np.uint8)
            elif arr.dtype.itemsize == 2:
                arr[:] = datas[n][p].astype(np.uint16)
            else:
                arr[:] = datas[n][p]
        return g

    return core.std.ModifyFrame(base, [base], mod)


def arrs(clip, n=0):
    f = clip.get_frame(n)
    return [np.array(f[p], copy=True) for p in range(f.format.num_planes)]


def props_of(clip, n=0):
    f = clip.get_frame(n)
    return {k: f.props[k] for k in f.props}


def shuffle_rgb(clip, planes):
    return core.std.ShufflePlanes(clips=[clip], planes=planes, colorfamily=vs.RGB)


def avscompat_rgb_in(clip):
    # Rotate semantic VS (R,G,B) into the planes the installed AvsCompat
    # exposes to AviSynth's PLANAR_R/G/B accessors.
    return shuffle_rgb(clip, [1, 2, 0])


def avscompat_rgb_out(clip):
    return shuffle_rgb(clip, [2, 0, 1])


def call_avs(clip, rs=0, gs=0, bs=0, rm=0, gm=0, bm=0, rh=0, gh=0, bh=0,
             keep_luma=True, curve_mode="gimp", coring=True, matrix="auto",
             range="auto", dither=1, out16=False):
    is_rgb = clip.format.color_family == vs.RGB
    src = avscompat_rgb_in(clip) if is_rgb else clip
    out = core.avs.ColorBalance(
        src, rs, gs, bs, rm, gm, bm, rh, gh, bh,
        keep_luma, curve_mode, coring, matrix, range, dither, out16)
    return avscompat_rgb_out(out) if is_rgb else out


def call_vs(clip, **kw):
    return core.colorbalance.ColorBalance(clip, **kw)


def compare_clips(a, b, label, frames=1, prop_keys=None):
    fa = a.format
    fb = b.format
    check(fa.id == fb.id, f"{label}: format id {fa.id} != {fb.id}")
    for n in range(frames):
        xa = arrs(a, n)
        xb = arrs(b, n)
        check(len(xa) == len(xb), f"{label}: frame {n} plane count {len(xa)} != {len(xb)}")
        for p in range(min(len(xa), len(xb))):
            if xa[p].shape != xb[p].shape:
                check(False, f"{label}: frame {n} plane {p} shape {xa[p].shape} != {xb[p].shape}")
                continue
            if not np.array_equal(xa[p], xb[p]):
                diff = np.abs(xa[p].astype(np.int64) - xb[p].astype(np.int64))
                check(False, f"{label}: frame {n} plane {p} differs max={diff.max()} count={(diff > 0).sum()}")
            else:
                check(True, f"{label}: frame {n} plane {p} equal")
        if prop_keys:
            pa = props_of(a, n)
            pb = props_of(b, n)
            for k in prop_keys:
                check(pa.get(k) == pb.get(k),
                      f"{label}: frame {n} prop {k} {pa.get(k)!r} != {pb.get(k)!r}")


# ---------------------------------------------------------------------------
# 0. VapourSynth RGB plane semantics: plane 0=R, plane 1=G, plane 2=B.
# ---------------------------------------------------------------------------
rgb48 = make_format(vs.RGB, 16)
sem_clip = rand_clip(rgb48, 8, 6, frames=1, seed=5)
base_planes = arrs(sem_clip)
for pname, plane_idx in [("rm", 0), ("gm", 1), ("bm", 2)]:
    out = call_vs(sem_clip, keep_luma=False, **{pname: 50.0})
    out_planes = arrs(out)
    for p in range(3):
        same = np.array_equal(base_planes[p], out_planes[p])
        if p == plane_idx:
            check(not same, f"RGB semantic {pname} must change plane {p}")
            avs = call_avs(sem_clip, keep_luma=False, **{pname: 50.0})
            exp = arrs(avs)
            check(np.array_equal(out_planes[p], exp[p]),
                  f"RGB semantic {pname} matches AviSynth plane {p}")
        else:
            check(same, f"RGB semantic {pname} must not change plane {p}")

# ---------------------------------------------------------------------------
# 1. Native 16-bit cross consistency (AviSynth+ vs VapourSynth, tolerance 0)
#    across YUV420/422/444 and RGB, keep_luma, curve_mode, matrix and range.
# ---------------------------------------------------------------------------
formats = {
    "YUV420P16": make_format(vs.YUV, 16, 1, 1),
    "YUV422P16": make_format(vs.YUV, 16, 1, 0),
    "YUV444P16": make_format(vs.YUV, 16, 0, 0),
    "RGB48": make_format(vs.RGB, 16, 0, 0),
}
param_sets = [
    dict(rm=20, gm=-10, bm=5, rh=5, gh=10, bh=-5),
    dict(rs=-15, gs=12, bs=8, rm=30, gm=-25, bm=10, rh=-20, gh=10, bh=15, keep_luma=False),
    dict(rm=50, matrix="601", range="full", curve_mode="cinepaint"),
    dict(rm=-70, gm=60, bm=40, matrix="2020", range="limited", keep_luma=True),
    dict(rs=40, gs=-40, bs=40, rm=-40, gm=40, bm=-40, rh=40, gh=-40, bh=40,
         keep_luma=False, matrix="709", range="full"),
    dict(rm=10, gm=20, bm=30, keep_luma=True, range="auto", coring=False),
]
for fname, fmt in formats.items():
    clip = rand_clip(fmt, 32, 24, frames=2, seed=17)
    for i, kw in enumerate(param_sets):
        try:
            avs = call_avs(clip, **kw)
            vsn = call_vs(clip, **kw)
            compare_clips(avs, vsn, f"cross {fname} set{i}", frames=2)
        except Exception as e:
            check(False, f"cross {fname} set{i} raised {e}")
            traceback.print_exc()

# ---------------------------------------------------------------------------
# 2. _Matrix / _ColorRange boundaries and auto fallback (per frame property)
# ---------------------------------------------------------------------------
matrix_to_name = {1: "709", 2: "709", 5: "601", 6: "601", 9: "2020", None: "709"}
range_to_name = {0: "full", 1: "limited"}
for fname, fmt in formats.items():
    if fmt.color_family != vs.YUV:
        continue
    clip = rand_clip(fmt, 16, 16, frames=1, seed=7)
    for mprop in [1, 2, 5, 6, 9, None]:
        for cr in [0, 1, None]:
            cl = clip
            if mprop is not None:
                cl = core.std.SetFrameProp(cl, prop="_Matrix", intval=mprop)
            if cr is not None:
                cl = core.std.SetFrameProp(cl, prop="_ColorRange", intval=cr)
            label = f"meta {fname} M={mprop} CR={cr}"
            try:
                rname = range_to_name[cr] if cr is not None else "limited"
                mname = matrix_to_name[mprop]

                # The installed AvsCompat build does not forward VapourSynth
                # frame properties into the AviSynth side, so run AviSynth
                # with the equivalent explicit boundary values while VS
                # resolves matrix="auto"/range="auto" from the frame props.
                # AviSynth's own property resolution is covered by
                # TestHarness2.cpp against the real AviSynth core.
                avs_expl = call_avs(cl, rm=25, gm=-15, bm=10, keep_luma=False,
                                    matrix=mname, range=rname)
                vs_auto = call_vs(cl, rm=25, gm=-15, bm=10, keep_luma=False,
                                  matrix="auto", range="auto", coring=True)
                compare_clips(avs_expl, vs_auto, label + " cross")

                vs_expl = call_vs(cl, rm=25, gm=-15, bm=10, keep_luma=False,
                                  matrix=mname, range=rname)
                compare_clips(vs_expl, vs_auto, label + " auto vs explicit")

                po = props_of(vs_auto)
                if mprop is not None:
                    check(po.get("_Matrix") == mprop, f"{label}: _Matrix prop preserved")
                if cr is not None:
                    check(po.get("_ColorRange") == cr,
                          f"{label}: _ColorRange prop preserved (got {po.get('_ColorRange')})")
            except Exception as e:
                check(False, f"{label} raised {e}")
                traceback.print_exc()

# Explicit legacy coring overrides the fallback only when _ColorRange is absent.
for fname, fmt in formats.items():
    if fmt.color_family != vs.YUV:
        continue
    clip = rand_clip(fmt, 16, 16, frames=1, seed=8)
    for coring in [True, False]:
        label = f"coring fallback {fname} coring={coring}"
        try:
            rname = "limited" if coring else "full"
            avs_expl = call_avs(clip, rm=25, gm=-15, bm=10, keep_luma=False,
                                matrix="709", range=rname)
            vs_auto = call_vs(clip, rm=25, gm=-15, bm=10, keep_luma=False,
                              matrix="auto", range="auto", coring=int(coring))
            compare_clips(avs_expl, vs_auto, label + " cross")
            vs_expl = call_vs(clip, rm=25, gm=-15, bm=10, keep_luma=False,
                              matrix="709", range=rname)
            compare_clips(vs_expl, vs_auto, label + " vs explicit")
        except Exception as e:
            check(False, f"{label} raised {e}")
            traceback.print_exc()

# Explicit matrix/range parameters must ignore an unsupported frame property.
prop_clip = rand_clip(formats["YUV420P16"], 16, 16, frames=1, seed=12)
prop_clip = core.std.SetFrameProp(prop_clip, prop="_Matrix", intval=7)
prop_clip = core.std.SetFrameProp(prop_clip, prop="_ColorRange", intval=2)
try:
    ok = call_vs(prop_clip, rm=10, matrix="709", range="limited")
    a, b = arrs(ok), arrs(call_vs(rand_clip(formats["YUV420P16"], 16, 16, frames=1, seed=12),
                                  rm=10, matrix="709", range="limited"))
    # Same pixel data? prop_clip was derived from that same clip without
    # changing pixels, so the outputs must match.
    check(all(np.array_equal(x, y) for x, y in zip(a, b)),
          "explicit matrix/range ignores unsupported frame properties")
except Exception as e:
    check(False, f"explicit matrix/range with bad props raised {e}")

# ---------------------------------------------------------------------------
# 3. Bit-depth normalization (8/9/10/12/14-bit) via built-in resize.Point
#    compared against the equivalent explicit resize.Point + native chain,
#    including out_sixteen_bit / outSixteenBit aliases and dither 0/1/2.
# ---------------------------------------------------------------------------
dither_names = {0: "none", 1: "ordered", 2: "error_diffusion"}
deep_cases = [
    ("YUV420P8", make_format(vs.YUV, 8, 1, 1)),
    ("YUV420P9", make_format(vs.YUV, 9, 1, 1)),
    ("YUV420P10", make_format(vs.YUV, 10, 1, 1)),
    ("YUV420P12", make_format(vs.YUV, 12, 1, 1)),
    ("YUV420P14", make_format(vs.YUV, 14, 1, 1)),
    ("YUV422P8", make_format(vs.YUV, 8, 1, 0)),
    ("YUV422P10", make_format(vs.YUV, 10, 1, 0)),
    ("YUV444P8", make_format(vs.YUV, 8, 0, 0)),
    ("YUV444P10", make_format(vs.YUV, 10, 0, 0)),
    ("RGB24", make_format(vs.RGB, 8, 0, 0)),
    ("RGB27", make_format(vs.RGB, 9, 0, 0)),
    ("RGB30", make_format(vs.RGB, 10, 0, 0)),
    ("RGB36", make_format(vs.RGB, 12, 0, 0)),
    ("RGB42", make_format(vs.RGB, 14, 0, 0)),
]
for name, fmt in deep_cases:
    clip = rand_clip(fmt, 24, 16, frames=1, seed=11)
    wfmt = make_format(fmt.color_family, 16, fmt.subsampling_w, fmt.subsampling_h)
    is_yuv = fmt.color_family == vs.YUV

    def manual_up(c):
        if is_yuv:
            return core.resize.Point(c, format=wfmt.id, range_in_s="limited",
                                     range_s="limited", dither_type="none")
        return core.resize.Point(c, format=wfmt.id, dither_type="none")

    def manual_down(c, dither):
        if is_yuv:
            return core.resize.Point(c, format=fmt.id, range_in_s="limited",
                                     range_s="limited", dither_type=dither_names[dither])
        return core.resize.Point(c, format=fmt.id, dither_type=dither_names[dither])

    mid_manual = call_vs(manual_up(clip), rm=20, gm=-10, bm=5, keep_luma=False,
                         range="limited" if is_yuv else "auto")

    for dither in [0, 1, 2]:
        try:
            out = call_vs(clip, rm=20, gm=-10, bm=5, keep_luma=False,
                          range="limited", dither=dither)
            check(out.format.id == fmt.id, f"bitdepth {name} dither={dither} format preserved")
            expected = manual_down(mid_manual, dither)
            compare_clips(out, expected, f"bitdepth {name} dither={dither} manual chain")
        except Exception as e:
            check(False, f"bitdepth {name} dither={dither} raised {e}")
            traceback.print_exc()

    for key in ["out_sixteen_bit", "outSixteenBit"]:
        try:
            out16 = call_vs(clip, rm=20, gm=-10, bm=5, keep_luma=False,
                            range="limited", **{key: True})
            check(out16.format.id == wfmt.id, f"bitdepth {name} {key} -> 16-bit format")
            compare_clips(out16, mid_manual, f"bitdepth {name} {key} manual chain")
        except Exception as e:
            check(False, f"bitdepth {name} {key} raised {e}")
            traceback.print_exc()

# ---------------------------------------------------------------------------
# 4. Explicit full/limited/auto range propagation for 8-bit YUV
# ---------------------------------------------------------------------------
for name, fmt in [("YUV420P8", make_format(vs.YUV, 8, 1, 1)),
                  ("YUV422P8", make_format(vs.YUV, 8, 1, 0)),
                  ("YUV444P8", make_format(vs.YUV, 8, 0, 0))]:
    clip = rand_clip(fmt, 16, 16, frames=1, seed=31)
    wfmt = make_format(vs.YUV, 16, fmt.subsampling_w, fmt.subsampling_h)
    for rng in ["full", "limited", None]:
        label = f"range {name} {rng}"
        try:
            kw = dict(rm=10, gm=-5, bm=5, keep_luma=False)
            if rng is not None:
                kw["range"] = rng
            out = call_vs(clip, **kw)
            check(out.format.id == fmt.id, f"{label} format preserved")

            up_kw = dict(format=wfmt.id, dither_type="none")
            mid_kw = dict(rm=10, gm=-5, bm=5, keep_luma=False)
            down_kw = dict(format=fmt.id, dither_type="ordered")
            if rng is not None:
                up_kw.update(range_in_s=rng, range_s=rng)
                mid_kw.update(range=rng)
                down_kw.update(range_in_s=rng, range_s=rng)
            up = core.resize.Point(clip, **up_kw)
            mid = call_vs(up, **mid_kw)
            expected = core.resize.Point(mid, **down_kw)
            compare_clips(out, expected, f"{label} manual chain")
        except Exception as e:
            check(False, f"{label} raised {e}")
            traceback.print_exc()

# ---------------------------------------------------------------------------
# 5. Frame properties and auto metadata through the 8-bit resize path
# ---------------------------------------------------------------------------
fmt8 = make_format(vs.YUV, 8, 1, 1)
fmt16 = make_format(vs.YUV, 16, 1, 1)
for cr in [0, 1]:
    rname = range_to_name[cr]
    clip = rand_clip(fmt8, 16, 16, frames=1, seed=41)
    clip = core.std.SetFrameProp(clip, prop="_Matrix", intval=9)
    clip = core.std.SetFrameProp(clip, prop="_ColorRange", intval=cr)
    clip = core.std.SetFrameProp(clip, prop="CustomInt", intval=12345)
    clip = core.std.SetFrameProp(clip, prop="CustomStr", data="hello")
    for out16 in [False, True]:
        label = f"props 8bit CR={cr} out16={out16}"
        try:
            out = call_vs(clip, rm=25, keep_luma=False, matrix="auto", range="auto",
                          out_sixteen_bit=out16)
            po = props_of(out)
            check(po.get("CustomInt") == 12345, f"{label}: CustomInt preserved")
            check(po.get("CustomStr") == "hello", f"{label}: CustomStr preserved")
            check(po.get("_Matrix") == 9, f"{label}: _Matrix preserved (got {po.get('_Matrix')})")
            check(po.get("_ColorRange") == cr,
                  f"{label}: _ColorRange preserved (got {po.get('_ColorRange')})")

            expected = call_vs(clip, rm=25, keep_luma=False, matrix="2020",
                               range=rname, out_sixteen_bit=out16)
            compare_clips(out, expected, label + " auto vs explicit")

            up = core.resize.Point(clip, format=fmt16.id, range_in_s=rname,
                                   range_s=rname, dither_type="none")
            mid = call_vs(up, rm=25, keep_luma=False, matrix="2020", range=rname)
            if out16:
                manual = mid
            else:
                manual = core.resize.Point(mid, format=fmt8.id, range_in_s=rname,
                                           range_s=rname, dither_type="ordered")
            compare_clips(out, manual, label + " manual chain")
        except Exception as e:
            check(False, f"{label} raised {e}")
            traceback.print_exc()

# Odd RGB dimensions (VapourSynth does not allow odd subsampled YUV widths).
for bits in [8, 16]:
    fmt = make_format(vs.RGB, bits)
    clip = rand_clip(fmt, 9, 7, frames=1, seed=51)
    try:
        out = call_vs(clip, rm=20, gm=-10, bm=5, keep_luma=False)
        check(out.format.id == fmt.id, f"odd RGB{bits} format preserved")
        check(all(a.shape == b.shape for a, b in zip(arrs(out), arrs(clip))),
              f"odd RGB{bits} plane shapes preserved")
    except Exception as e:
        check(False, f"odd RGB{bits} raised {e}")

# ---------------------------------------------------------------------------
# 6. Rejected formats, invalid parameters and unsupported frame properties
# ---------------------------------------------------------------------------
error_cases = [
    ("gray", lambda: call_vs(core.std.BlankClip(format=vs.GRAY8, width=8, height=8, length=1), rm=10), "grayscale"),
    ("float", lambda: call_vs(core.std.BlankClip(format=vs.YUV420PS, width=8, height=8, length=1), rm=10), "floating-point"),
    ("YUV411", lambda: call_vs(core.std.BlankClip(format=vs.YUV411P8, width=8, height=8, length=1), rm=10), "YUV420/422/444"),
    ("bad matrix", lambda: call_vs(core.std.BlankClip(format=vs.YUV420P16, width=8, height=8, length=1), matrix="999"), "unknown matrix"),
    ("bad range", lambda: call_vs(core.std.BlankClip(format=vs.YUV420P16, width=8, height=8, length=1), range="weird"), "unknown range"),
    ("bad curve", lambda: call_vs(core.std.BlankClip(format=vs.YUV420P16, width=8, height=8, length=1), curve_mode="foo"), "unknown curve_mode"),
    ("bad dither", lambda: call_vs(core.std.BlankClip(format=vs.YUV420P16, width=8, height=8, length=1), dither=3), "dither"),
    ("disagree out", lambda: call_vs(core.std.BlankClip(format=vs.YUV420P16, width=8, height=8, length=1), out_sixteen_bit=True, outSixteenBit=False), "disagree"),
    ("nonfinite", lambda: call_vs(core.std.BlankClip(format=vs.YUV420P16, width=8, height=8, length=1), rm=float("nan")), "finite"),
]
for name, fn, substr in error_cases:
    try:
        fn()
        check(False, f"error case {name} did not raise")
    except Exception as e:
        check(substr.lower() in str(e).lower(), f"error case {name} unexpected message: {e!r}")

bad_prop_clip = rand_clip(formats["YUV420P16"], 8, 8, frames=1, seed=61)
for prop, val, substr in [("_Matrix", 7, "_Matrix=7"), ("_ColorRange", 2, "_ColorRange=2")]:
    cl = core.std.SetFrameProp(bad_prop_clip, prop=prop, intval=val)
    try:
        call_vs(cl, rm=10, matrix="auto", range="auto").get_frame(0)
        check(False, f"frame property {prop}={val} did not raise")
    except Exception as e:
        check(substr in str(e), f"frame property {prop}={val} unexpected message: {e!r}")

print(f"{checks} checks, {fails} failures")
sys.exit(1 if fails else 0)
