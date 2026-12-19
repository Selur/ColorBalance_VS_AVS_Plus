#!/usr/bin/env python3
"""Functional tests for the ColorBalance VapourSynth plugin (API 4); run in CI on every platform.

Usage: python test/test_vs.py [path/to/ColorBalance plugin]

Without an argument the plugin is expected to be autoloaded (e.g. from the installed wheel).
Every SIMD level (opt=2, 3 and the default) has to return the frames of the scalar code (opt=1).
"""
import hashlib
import sys

import vapoursynth as vs

core = vs.core
FAILURES = []
W, H, LENGTH = 70, 46, 3


def check(cond, msg):
    if not cond:
        FAILURES.append(msg)
        print("FAIL: " + msg)
        return
    print("ok  ", msg)


def expect_error(fn, msg, contains):
    try:
        fn()
    except vs.Error as e:
        check(contains in str(e), "%s (%s)" % (msg, str(e).strip().splitlines()[-1]))
    else:
        check(False, "no error raised: " + msg)


def source(fmt):
    """Deterministic noise in every plane, full code range of the format."""
    clip = core.std.BlankClip(format=fmt, width=W, height=H, length=LENGTH)
    peak = (1 << clip.format.bits_per_sample) - 1

    def fill(n, f):
        out = f.copy()
        state = 0x2545F491 + n * 7919
        for p in range(out.format.num_planes):
            plane = out[p]
            for y in range(plane.shape[0]):
                for x in range(plane.shape[1]):
                    state = (state * 1103515245 + 12345) & 0x7FFFFFFF
                    plane[y, x] = (state >> 8) & peak
        return out

    return core.std.ModifyFrame(clip, clip, fill)


def digest(clip):
    h = hashlib.md5()
    for f in clip.frames():
        for p in range(f.format.num_planes):
            h.update(bytes(f[p]))
    return h.hexdigest()


def main():
    if len(sys.argv) > 1:
        core.std.LoadPlugin(sys.argv[1])
    check(hasattr(core, "colorbalance"), "plugin loaded (namespace colorbalance)")
    if FAILURES:
        return 1
    cb = core.colorbalance.ColorBalance

    args = dict(rs=30, gs=-20, bs=10, rm=-40, gm=60, bm=-15, rh=25, gh=-35, bh=45)
    formats = [vs.YUV420P8, vs.YUV420P10, vs.YUV422P10, vs.YUV444P16, vs.YUV420P16, vs.RGB24, vs.RGB48]
    for fmt in formats:
        src = source(fmt)
        name = src.format.name
        for keep in (1, 0):
            ref = cb(src, keep_luma=keep, opt=1, **args)
            check(ref.format.id == src.format.id and ref.width == W and ref.height == H,
                  "%s keep_luma=%d: format and size unchanged" % (name, keep))
            want = digest(ref)
            check(want != digest(src), "%s keep_luma=%d: the filter changes the picture" % (name, keep))
            for opt in (0, 2, 3):
                check(digest(cb(src, keep_luma=keep, opt=opt, **args)) == want,
                      "%s keep_luma=%d: opt=%d equals the scalar code" % (name, keep, opt))
        full = dict(matrix="601", range="full", curve_mode="cinepaint")
        check(digest(cb(src, opt=0, **full, **args)) == digest(cb(src, opt=1, **full, **args)),
              "%s matrix=601 range=full cinepaint: default equals the scalar code" % name)

    src = source(vs.YUV420P16)
    check(cb(src, rm=50, out_sixteen_bit=1).format.id == vs.YUV420P16, "out_sixteen_bit keeps YUV420P16")
    check(cb(source(vs.YUV420P8), rm=50, out_sixteen_bit=1).format.id == vs.YUV420P16,
          "out_sixteen_bit returns 16 bit for 8 bit input")
    expect_error(lambda: cb(src, opt=4), "opt=4 is rejected", "opt must be")
    expect_error(lambda: cb(src, opt=-1), "opt=-1 is rejected", "opt must be")
    expect_error(lambda: cb(source(vs.GRAY8)), "GRAY8 is rejected", "grayscale")
    expect_error(lambda: cb(source(vs.YUV444PS)), "float is rejected", "floating-point")

    print("%d failure(s)" % len(FAILURES))
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
