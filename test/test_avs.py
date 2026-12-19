#!/usr/bin/env python3
"""AviSynth+ check of the SIMD levels (Windows): opt=0, 2 and 3 against the scalar code (opt=1).

Usage: python test/test_avs.py path/to/ColorBalance.dll path/to/avs2yuv64.exe

Each case is rendered with avs2yuv (-raw) and compared by MD5. The source is deterministic noise
from Expr, converted to the pixel type of the case. Not part of CI: it needs an AviSynth+ install.
"""
import hashlib
import os
import subprocess
import sys
import tempfile

FAILURES = []
ARGS = "rs=30, gs=-20, bs=10, rm=-40, gm=60, bm=-15, rh=25, gh=-35, bh=45"
PIXEL_TYPES = ["YV12", "YUV420P10", "YUV422P10", "YUV444P16", "YUV420P16", "YV16", "YV24"]
SOURCE = '''LoadPlugin("{dll}")
BlankClip(width=70, height=46, length=3, pixel_type="YUV444P16", color_yuv=$808080)
Expr("sx 7919 * sy 104729 * + frameno 31 * + 2654435 * 65536 %",
\\    "sx 15485863 * sy 7919 * + frameno 17 * + 40503 * 65536 %",
\\    "sx 104729 * sy 15485863 * + frameno 13 * + 2246822 * 65536 %")
ConvertBits({bits})
{convert}
'''


def check(cond, msg):
    if not cond:
        FAILURES.append(msg)
        print("FAIL: " + msg)
        return
    print("ok  ", msg)


def render(avs2yuv, script):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "case.avs")
        with open(path, "w", encoding="utf-8") as f:
            f.write(script)
        res = subprocess.run([avs2yuv, "-raw", path, "-o", "-"], capture_output=True)
        if res.returncode != 0 or not res.stdout:
            return None, res.stderr.decode("utf-8", "replace").strip()
        return hashlib.md5(res.stdout).hexdigest(), ""


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    dll, avs2yuv = os.path.abspath(sys.argv[1]), sys.argv[2]
    for ptype in PIXEL_TYPES:
        bits = 8 if ptype.startswith("YV") else int(ptype.split("P")[-1])
        fmt = {"YV12": "420", "YV16": "422", "YV24": "444"}.get(ptype, ptype[3:6])
        base = SOURCE.format(dll=dll, bits=bits, convert="ConvertToYUV%s()" % fmt)
        plain, err = render(avs2yuv, base)
        check(plain is not None, "%s: source renders %s" % (ptype, err))
        for keep in ("true", "false"):
            call = "ColorBalance(%s, keep_luma=%s, opt=%%d)\n" % (ARGS, keep)
            want, err = render(avs2yuv, base + call % 1)
            check(want is not None, "%s keep_luma=%s: scalar code renders %s" % (ptype, keep, err))
            check(want != plain, "%s keep_luma=%s: the filter changes the picture" % (ptype, keep))
            for opt in (0, 2, 3):
                got, err = render(avs2yuv, base + call % opt)
                check(got == want, "%s keep_luma=%s: opt=%d equals the scalar code %s" % (ptype, keep, opt, err))

    # Planar RGB through the float lightness preservation.
    for bits in (8, 16):
        base = SOURCE.format(dll=dll, bits=bits, convert="ConvertToPlanarRGB()")
        tail = "\nConvertToYUV444()\n"
        want, err = render(avs2yuv, base + "ColorBalance(%s, opt=1)" % ARGS + tail)
        check(want is not None, "RGBP%d: scalar code renders %s" % (bits, err))
        for opt in (0, 2, 3):
            got, err = render(avs2yuv, base + "ColorBalance(%s, opt=%d)" % (ARGS, opt) + tail)
            check(got == want, "RGBP%d: opt=%d equals the scalar code %s" % (bits, opt, err))

    _, err = render(avs2yuv, SOURCE.format(dll=dll, bits=8, convert="") + "ColorBalance(opt=4)\n")
    check("opt must be" in err, "opt=4 is rejected (%s)" % err.splitlines()[-1] if err else "opt=4 is rejected")

    print("%d failure(s)" % len(FAILURES))
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
