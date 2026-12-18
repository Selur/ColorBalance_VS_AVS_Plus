// ColorBalance - AviSynth+ plugin mimicking GIMP's Color Balance tool
// v0.7 (2026)
// - ProcessPlanarRGB now honors keep_luma (GIMP "Preserve Luminosity") using
//   the modern GIMP / FFmpeg vf_colorbalance float HSL logic: adjust RGB
//   through the LUTs, take H and S from the adjusted pixel and L from the
//   original pixel, reconstruct. (The original 8bit plugin's integer HSL
//   round trip has known rounding/wrap bugs and is not used.) Previously RGB
//   input ignored keep_luma entirely.
// - New optional "outSixteenBit" argument (default false): when true, return
//   the 16bit planar clip produced by the core directly - no scale-down and
//   no re-packing (YUY2/RGB24/RGB32 are 8bit only; RGB48/RGB64 also come
//   back as RGBP16/RGBAP16).
// - matrix="auto" treats frame property _Matrix=2 (unspecified, common with
//   ffms2/LSMASH) as absent: BT.709 fallback instead of an error.
// - Scale-up passes the caller's explicit range to ConvertBits as
//   fulls/fulld so full-range YUV is not compressed to the limited range;
//   the dither argument is now always passed explicitly (core -1 = none for
//   scale-up included).
// - "curve_mode" string parameter replaces the old clone_gimp bool:
//   "gimp" (default) = GIMP transfer curves, "cinepaint" = CinePaint style.
// - "dither" values renumbered to non-negative: 0 = none, 1 = ordered
//   (default), 2 = Floyd-Steinberg (mapped to ConvertBits' -1/0/1).
// - Per-plane pitches are read from each plane (U/V/A) instead of reusing
//   Y/R pitches.
//
// v0.6 (2026)
// - Create() wraps any input: sub-16bit (8/10/12/14) and packed (YUY2,
//   RGB24/32/48/64) clips are normalized to a 16bit planar clip, processed by
//   the unchanged 16bit core, then scaled back to the caller's original bit
//   depth and packing. Input bit depth in == output bit depth out.
// - Optional "dither" argument for the scale-down: 0 = none, 1 = ordered
//   (default), 2 = Floyd-Steinberg. Requires Avisynth+ 3.x ConvertBits.
//
// v0.5 (2026)
// - Generic BT.601 / BT.709 / BT.2020nc matrix engine derived from (Kr, Kb);
//   full 16bit fixed-point YUV<->RGB conversions (no 8bit truncation).
// - matrix="601" | "709" | "2020" ("2020nc") | "auto" (case-insensitive
//   aliases; unknown values are rejected). "auto" reads the frame property
//   _Matrix (1 -> BT.709, 5/6 -> BT.601, 9 -> BT.2020nc) and falls back to
//   BT.709 when the property is absent or unspecified (=2).
// - range="auto" | "full" | "limited" (optional). Legacy coring=true/false
//   keeps explicit limited/full behavior. If both coring and range are
//   omitted, range="auto" reads _ColorRange (0 -> full, 1 -> limited) and
//   falls back to coring's default (limited) when the property is absent.
// - Frame properties are copied to the output frame (copyFrameProps).
// - Grayscale (Y8/Y16) and YUVA* clips are rejected explicitly.
// - Only the 3 uint16 pixel LUTs are kept per instance (384 KB); the six
//   double transfer curves are temporary construction-time vectors.
//
// Scope boundary: ColorBalance works on code values in the clip's native
// matrix/range (including PQ/HLG HDR clips when the matrix is set correctly).
// It deliberately does not perform gamut conversion (709 <-> 2020) or EOTF /
// transfer-function conversion; use avsresize (z_ConvertFormat) or fmtconv
// before/after this filter for that.
//
// Original 8bit prototype: Gavino / Mikeytown2 (GIMP Color Balance clone).
// GIMP - The GNU Image Manipulation Program, Copyright (C) 1995 Spencer Kimball and Peter Mattis
// AviSynth v2.5 Copyright 2002 Ben Rudiak-Gould et al.  http://www.avisynth.org
// GPL v2+ with the Avisynth linking exception (see avisynth.h).

#include "avisynth.h"
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <ctype.h>
#include <vector>

enum MatrixId { MATRIX_601 = 0, MATRIX_709 = 1, MATRIX_2020 = 2, MATRIX_AUTO = 3 };
enum RangeMode { RANGE_LIMITED = 0, RANGE_FULL = 1, RANGE_AUTO = 2 };

// ITU-R constants (non-constant luminance Y'CbCr matrix):
//   BT.601-7: Kr=0.2990, Kg=0.5870, Kb=0.1140
//   BT.709-6: Kr=0.2126, Kg=0.7152, Kb=0.0722
//   BT.2020-2 (NCL): Kr=0.2627, Kg=0.6780, Kb=0.0593
struct MatrixParams { double kr, kg, kb; };

static const MatrixParams kMatrixParams[3] = {
	{ 0.2990, 0.5870, 0.1140 }, // BT.601
	{ 0.2126, 0.7152, 0.0722 }, // BT.709
	{ 0.2627, 0.6780, 0.0593 }  // BT.2020nc
};

// 16.16 fixed-point conversion coefficients derived once per instance from
// (Kr, Kg, Kb) and the selected range (limited/TV or full/PC).
struct Conversion {
	bool limited;
	// YUV -> RGB (decode)
	int64_t yc;                 // luma scale
	int64_t rc, gd, ge, bd;     // chroma -> R/V, G/U, G/V, B/U
	// RGB -> YUV (encode)
	int64_t yr, yg, yb;         // luma
	int64_t ur, ug, ub;         // Cb
	int64_t vr, vg, vb;         // Cr
};

static inline int ClampInt(int v, int lo, int hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

// Round-to-nearest (ties away from zero) arithmetic shift by 16.
static inline int RoundShift16(int64_t v)
{
	return (int)(v >= 0 ? (v + 32768) >> 16 : -(((-v) + 32768) >> 16));
}

// Build normalized-range fixed point coefficients.
// Normalized [0,1] model:
//   Y = Kr*R + Kg*G + Kb*B
//   U = (B - Y) / (2*(1-Kb)),  V = (R - Y) / (2*(1-Kr))
//   R = Y + 2*(1-Kr)*V,        B = Y + 2*(1-Kb)*U
//   G = Y - 2*Kb*(1-Kb)/Kg*U - 2*Kr*(1-Kr)/Kg*V
// 16bit code ranges: full [0..65535], limited Y [4096..60160], UV [4096..61440].
static Conversion MakeConversion(const MatrixParams& m, bool limited)
{
	const double S = 65536.0;
	const double maxv = 65535.0;
	const double yRange = limited ? 56064.0 : 65535.0; // 219<<8 / 255<<8
	const double cRange = limited ? 57344.0 : 65535.0; // 224<<8 / 255<<8

	Conversion cv;
	cv.limited = limited;

	// --- decode: YUV16 -> RGB16 ---
	// Decode normalized values back to full 16bit RGB [0..65535].
	cv.yc = llround(S * (maxv / yRange));
	const double cd = S * (maxv / cRange);
	cv.rc = llround(cd * 2.0 * (1.0 - m.kr));
	cv.bd = llround(cd * 2.0 * (1.0 - m.kb));
	cv.gd = llround(-cd * (2.0 * m.kb * (1.0 - m.kb) / m.kg));
	cv.ge = llround(-cd * (2.0 * m.kr * (1.0 - m.kr) / m.kg));

	// --- encode: RGB16 -> YUV16 ---
	// Keep coefficient rows summing to the exact luma total so neutral gray
	// maps exactly to chroma center 32768 and to itself on luma.
	const int64_t yTotal = (int64_t)llround(S * (yRange / maxv));
	const int64_t yr = (int64_t)llround((double)yTotal * m.kr);
	const int64_t yb = (int64_t)llround((double)yTotal * m.kb);
	cv.yr = yr;
	cv.yb = yb;
	cv.yg = yTotal - yr - yb;

	const double cs = S * (cRange / maxv);
	const int64_t ur = (int64_t)llround(-cs * m.kr / (2.0 * (1.0 - m.kb)));
	const int64_t ug = (int64_t)llround(-cs * m.kg / (2.0 * (1.0 - m.kb)));
	cv.ur = ur;
	cv.ug = ug;
	cv.ub = -(ur + ug);

	const int64_t vb = (int64_t)llround(-cs * m.kb / (2.0 * (1.0 - m.kr)));
	const int64_t vg = (int64_t)llround(-cs * m.kg / (2.0 * (1.0 - m.kr)));
	cv.vr = -(vb + vg);
	cv.vg = vg;
	cv.vb = vb;

	return cv;
}

static inline void YUV16_to_RGB16(int y, int u, int v, const Conversion& cv,
								  int& r, int& g, int& b)
{
	const int ymin = cv.limited ? 4096 : 0;
	const int ymax = cv.limited ? 60160 : 65535;
	const int cmin = cv.limited ? 4096 : 0;
	const int cmax = cv.limited ? 61440 : 65535;

	y = ClampInt(y, ymin, ymax);
	u = ClampInt(u, cmin, cmax);
	v = ClampInt(v, cmin, cmax);

	const int64_t c = (int64_t)y - (cv.limited ? 4096 : 0);
	const int64_t d = (int64_t)u - 32768;
	const int64_t e = (int64_t)v - 32768;

	r = ClampInt(RoundShift16(cv.yc * c + cv.rc * e), 0, 65535);
	g = ClampInt(RoundShift16(cv.yc * c + cv.gd * d + cv.ge * e), 0, 65535);
	b = ClampInt(RoundShift16(cv.yc * c + cv.bd * d), 0, 65535);
}

static inline void RGB16_to_YUV16(int r, int g, int b, const Conversion& cv,
								  int& y, int& u, int& v)
{
	const int ymin = cv.limited ? 4096 : 0;
	const int ymax = cv.limited ? 60160 : 65535;
	const int cmin = cv.limited ? 4096 : 0;
	const int cmax = cv.limited ? 61440 : 65535;

	y = (cv.limited ? 4096 : 0) + RoundShift16(cv.yr * r + cv.yg * g + cv.yb * b);
	u = 32768 + RoundShift16(cv.ur * r + cv.ug * g + cv.ub * b);
	v = 32768 + RoundShift16(cv.vr * r + cv.vg * g + cv.vb * b);

	y = ClampInt(y, ymin, ymax);
	u = ClampInt(u, cmin, cmax);
	v = ClampInt(v, cmin, cmax);
}

// HSL lightness preservation for 16bit RGB, matching the modern GIMP /
// FFmpeg vf_colorbalance float logic. The original 8bit plugin's integer
// GIMP HSL round trip (gimp_rgb_to_hsl_8int & friends) has known rounding /
// wrap bugs, so this uses the normalized float formulation instead: H and S
// come from the adjusted pixel, L comes from the original pixel, and the
// standard CSS/GIMP HSL->RGB conversion reconstructs the result.
static inline float Clamp01(float x)
{
	return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

static inline float HueToRgb(float p, float q, float t)
{
	if (t < 0.0f) t += 1.0f;
	if (t > 1.0f) t -= 1.0f;
	if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
	if (t < 0.5f)        return q;
	if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
	return p;
}

// Preserve the original HSL lightness L. r/g/b are the adjusted values
// (in/out); orig_r/orig_g/orig_b are the source pixel.
static inline void PreserveLightness16(int orig_r, int orig_g, int orig_b,
									   int& r, int& g, int& b)
{
	const float inv = 1.0f / 65535.0f;

	// 1. Original lightness L in [0, 1]
	const float ro = orig_r * inv, go = orig_g * inv, bo = orig_b * inv;
	const float max_o = (ro > go) ? (ro > bo ? ro : bo) : (go > bo ? go : bo);
	const float min_o = (ro < go) ? (ro < bo ? ro : bo) : (go < bo ? go : bo);
	const float l_orig = 0.5f * (max_o + min_o);

	// 2. Adjusted pixel -> H, S (ignore adjusted L)
	const float rn = r * inv, gn = g * inv, bn = b * inv;
	const float max_n = (rn > gn) ? (rn > bn ? rn : bn) : (gn > bn ? gn : bn);
	const float min_n = (rn < gn) ? (rn < bn ? rn : bn) : (gn < bn ? gn : bn);
	const float d = max_n - min_n;

	if (d <= 0.0f) {
		// Achromatic: keep pure gray at original lightness
		const int v = ClampInt((int)lrintf(l_orig * 65535.0f), 0, 65535);
		r = g = b = v;
		return;
	}

	const float l_new = 0.5f * (max_n + min_n);
	const float s = (l_new <= 0.5f) ? (d / (max_n + min_n))
									: (d / (2.0f - max_n - min_n));

	float h;
	if (max_n == rn)      h = (gn - bn) / d + (gn < bn ? 6.0f : 0.0f);
	else if (max_n == gn) h = (bn - rn) / d + 2.0f;
	else                  h = (rn - gn) / d + 4.0f;
	h *= (1.0f / 6.0f);

	// 3. Reconstruct RGB with original lightness l_orig
	const float q = (l_orig < 0.5f) ? (l_orig * (1.0f + s))
									: (l_orig + s - l_orig * s);
	const float p = 2.0f * l_orig - q;

	r = ClampInt((int)lrintf(Clamp01(HueToRgb(p, q, h + 1.0f / 3.0f)) * 65535.0f), 0, 65535);
	g = ClampInt((int)lrintf(Clamp01(HueToRgb(p, q, h)) * 65535.0f), 0, 65535);
	b = ClampInt((int)lrintf(Clamp01(HueToRgb(p, q, h - 1.0f / 3.0f)) * 65535.0f), 0, 65535);
}

// Lowercase alphanumeric token for tolerant, explicit parameter parsing.
static bool NormalizeToken(const char* s, char* out, size_t cap)
{
	if (!s || cap == 0) return false;
	size_t n = 0;
	for (; *s; ++s) {
		const unsigned char c = (unsigned char)*s;
		if (isalnum(c)) {
			if (n + 1 >= cap) return false;
			out[n++] = (char)tolower(c);
		}
	}
	out[n] = 0;
	return n > 0;
}

static int ParseMatrixMode(const char* s, IScriptEnvironment* env)
{
	char t[64];
	if (NormalizeToken(s, t, sizeof(t))) {
		if (strcmp(t, "auto") == 0) return MATRIX_AUTO;
		if (strcmp(t, "601") == 0 || strcmp(t, "bt601") == 0 ||
			strcmp(t, "rec601") == 0 || strcmp(t, "smpte170m") == 0 ||
			strcmp(t, "bt470bg") == 0)
			return MATRIX_601;
		if (strcmp(t, "709") == 0 || strcmp(t, "bt709") == 0 ||
			strcmp(t, "rec709") == 0)
			return MATRIX_709;
		if (strcmp(t, "2020") == 0 || strcmp(t, "bt2020") == 0 ||
			strcmp(t, "rec2020") == 0 || strcmp(t, "2020nc") == 0 ||
			strcmp(t, "bt2020nc") == 0)
			return MATRIX_2020;
	}
	env->ThrowError("ColorBalance: unknown matrix '%s' (expected 601, 709, 2020/2020nc, or auto)",
					s ? s : "");
	return MATRIX_601; // unreachable
}

static int ParseRangeMode(const char* s, IScriptEnvironment* env)
{
	char t[64];
	if (NormalizeToken(s, t, sizeof(t))) {
		if (strcmp(t, "auto") == 0) return RANGE_AUTO;
		if (strcmp(t, "full") == 0 || strcmp(t, "pc") == 0 ||
			strcmp(t, "jpeg") == 0)
			return RANGE_FULL;
		if (strcmp(t, "limited") == 0 || strcmp(t, "tv") == 0 ||
			strcmp(t, "video") == 0 || strcmp(t, "mpeg") == 0)
			return RANGE_LIMITED;
	}
	env->ThrowError("ColorBalance: unknown range '%s' (expected auto, full, or limited)",
					s ? s : "");
	return RANGE_AUTO; // unreachable
}

// curve_mode: "gimp" (GIMP transfer curves, default) or "cinepaint".
// Returns true for GIMP-style curves.
static bool ParseCurveMode(const char* s, IScriptEnvironment* env)
{
	char t[64];
	if (NormalizeToken(s, t, sizeof(t))) {
		if (strcmp(t, "gimp") == 0) return true;
		if (strcmp(t, "cinepaint") == 0) return false;
	}
	env->ThrowError("ColorBalance: unknown curve_mode '%s' (expected \"gimp\" or \"cinepaint\")",
					s ? s : "");
	return true; // unreachable
}

class ColorBalance : public GenericVideoFilter
{
	bool preserve_luminosity;
	bool like_gimp;
	bool has_frame_props;   // interface >= v8 (frame properties available)
	bool fallback_coring;   // range="auto" fallback when _ColorRange is absent
	int  requested_matrix;  // MatrixId
	int  requested_range;   // RangeMode
	Conversion conversions[3][2]; // [matrix][0=limited, 1=full], built once
	double cyan_red[3];
	double magenta_green[3];
	double yellow_blue[3];

	// 16bit lookup tables (3 x 128 KB; full 16bit results, no truncation)
	uint16_t r16_lookup[65536];
	uint16_t g16_lookup[65536];
	uint16_t b16_lookup[65536];

	enum mode {SHADOWS=0, MIDTONES=1, HIGHLIGHTS=2};
	static double SQR(double d) { return d*d; }
	static int CLAMP065535(int i) { return i < 0 ? 0 : (i > 65535 ? 65535 : i); }

	void Create16BitLookupTables();

	bool GetIntProp(const PVideoFrame& src, IScriptEnvironment* env,
					const char* key, int64_t& value) const;
	int  ResolveMatrixId(const PVideoFrame& src, IScriptEnvironment* env) const;
	bool ResolveCoring(const PVideoFrame& src, IScriptEnvironment* env) const;

	// Per-format loops
	void ProcessYUV420(const PVideoFrame& src, const PVideoFrame& dst, const Conversion& cv);
	void ProcessYUV422(const PVideoFrame& src, const PVideoFrame& dst, const Conversion& cv);
	void ProcessYUV444(const PVideoFrame& src, const PVideoFrame& dst, const Conversion& cv);
	void ProcessPlanarRGB(const PVideoFrame& src, const PVideoFrame& dst);

public:
	ColorBalance(PClip _child,
				double rs, double gs, double bs, // shadows
				double rm, double gm, double bm, // midtones
				double rh, double gh, double bh, // highlights
				bool keep_luma, const char* curve_mode_str, bool coring_param,
				const char* matrix_str, int range_mode,
				IScriptEnvironment* env);

	~ColorBalance() {}
	virtual PVideoFrame __stdcall GetFrame(int n, IScriptEnvironment* env);
	virtual int __stdcall SetCacheHints(int cachehints, int frame_range) {
		if (cachehints == CACHE_GET_MTMODE)
			return MT_NICE_FILTER;  // all state is per-instance: MT-safe
		return GenericVideoFilter::SetCacheHints(cachehints, frame_range);
	}
	static AVSValue __cdecl Create(AVSValue args, void* user_data, IScriptEnvironment* env);
};

// ---------------------------------------------------------------------------
// Step 4 wrapper helpers: normalize sub-16bit / packed input to a 16bit
// planar clip, run the 16bit core, then restore the caller's original bit
// depth and packing. The core filter itself stays 16bit only.
// ---------------------------------------------------------------------------

// Invoke a core function that must return a clip; report failures clearly.
static PClip InvokeCoreClip(IScriptEnvironment* env, const char* fn, AVSValue args,
							const char* const* arg_names = 0)
{
	AVSValue r;
	try {
		r = env->Invoke(fn, args, arg_names);
	} catch (const AvisynthError& e) {
		env->ThrowError("ColorBalance: %s failed (%s); sub-16bit and packed input "
						"requires the Avisynth+ 3.x conversion functions", fn, e.msg);
	} catch (const IScriptEnvironment::NotFound&) {
		env->ThrowError("ColorBalance: %s is missing; sub-16bit and packed input "
						"requires the Avisynth+ 3.x conversion functions", fn);
	}
	if (!r.IsClip())
		env->ThrowError("ColorBalance: %s did not return a clip", fn);
	return r.AsClip();
}

// ConvertBits to an explicit bit depth. dither applies when scaling down and
// uses the ConvertBits convention: -1 = none, 0 = ordered, 1 =
// Floyd-Steinberg (error diffusion). Callers with the plugin's 0/1/2 scale
// map with (value - 1). It is always passed explicitly (3.7.x takes an int
// and accepts -1); cores without the named parameter fall back to the 2-arg
// call and its default dither.
// When the YUV range is explicitly known (have_range), fulls/fulld are passed
// too so a full-range source is scaled full-to-full (0..255 -> 0..65535)
// instead of being compressed by the limited-range default; full_range picks
// between the two.
static PClip ConvertBitsDepth(IScriptEnvironment* env, PClip clip, int bits, int dither,
							  bool have_range = false, bool full_range = false)
{
	AVSValue a[5];
	const char* names[5];
	int n = 0;
	a[n] = AVSValue(clip); names[n] = 0; ++n;
	a[n] = AVSValue(bits); names[n] = 0; ++n;
	a[n] = AVSValue(dither); names[n] = "dither"; ++n;
	if (have_range) {
		a[n] = AVSValue(full_range); names[n] = "fulls"; ++n;
		a[n] = AVSValue(full_range); names[n] = "fulld"; ++n;
	}
	try {
		AVSValue r = env->Invoke("ConvertBits", AVSValue(a, n), names);
		if (r.IsClip())
			return r.AsClip();
	} catch (const AvisynthError&) {
		// Older signature (bool dither / no dither / no fulls-fulld): retry below.
	} catch (const IScriptEnvironment::NotFound&) {
	}

	if (have_range) {
		// Named dither only, for cores that know it but not fulls/fulld.
		AVSValue a2[3] = { AVSValue(clip), AVSValue(bits), AVSValue(dither) };
		const char* names2[3] = { 0, 0, "dither" };
		try {
			AVSValue r = env->Invoke("ConvertBits", AVSValue(a2, 3), names2);
			if (r.IsClip())
				return r.AsClip();
		} catch (const AvisynthError&) {
		} catch (const IScriptEnvironment::NotFound&) {
		}
	}

	AVSValue a3[2] = { AVSValue(clip), AVSValue(bits) };
	return InvokeCoreClip(env, "ConvertBits", AVSValue(a3, 2));
}

AVSValue __cdecl ColorBalance::Create(AVSValue args, void* user_data, IScriptEnvironment* env)
{
	PClip clip = args[0].AsClip();
	const VideoInfo orig_vi = clip->GetVideoInfo();
	const int orig_bpc = orig_vi.BitsPerComponent();

	// Reject early so no conversion work is wasted on unsupported input.
	if (orig_bpc == 32)
		env->ThrowError("ColorBalance: 32bit float clips are not supported");
	if (orig_vi.IsY())
		env->ThrowError("ColorBalance: grayscale clips are not supported");
	if (orig_vi.IsYUVA())
		env->ThrowError("ColorBalance: YUVA clips are not supported");

	const bool keep_luma = args[10].AsBool(true);
	// curve_mode omitted -> "gimp" (old clone_gimp=true default)
	const char* curve_mode_str = args[11].Defined() ? args[11].AsString() : "gimp";
	const bool coring_param = args[12].AsBool(true);

	// matrix omitted -> "auto" (frame property driven, BT.709 fallback)
	const char* matrix_str = args[13].Defined() ? args[13].AsString() : "auto";

	// range explicit -> use it; else explicit legacy coring -> limited/full;
	// else both omitted -> auto from _ColorRange (fallback limited).
	int range_mode;
	if (args[14].Defined())
		range_mode = ParseRangeMode(args[14].AsString(), env);
	else if (args[12].Defined())
		range_mode = coring_param ? RANGE_LIMITED : RANGE_FULL;
	else
		range_mode = RANGE_AUTO;

	// Scale-down dither: 0 = none, 1 = ordered (default), 2 = Floyd-Steinberg.
	// ConvertBitsDepth takes the ConvertBits convention (-1/0/1).
	int dither = 1;
	if (args[15].Defined()) {
		dither = args[15].AsInt(1);
		if (dither < 0 || dither > 2)
			env->ThrowError("ColorBalance: dither must be 0 (none), 1 (ordered) or 2 (Floyd-Steinberg)");
	}

	// outSixteenBit=true: return the core's 16bit planar clip directly.
	const bool out_sixteen_bit = args[16].AsBool(false);

	// Packed input becomes planar first: the core is planar-only, and packed
	// YUY2 cannot leave 8bit samples.
	const bool was_yuy2  = orig_vi.IsYUY2();
	const bool was_rgb24 = orig_vi.IsRGB24();
	const bool was_rgb32 = orig_vi.IsRGB32();
	const bool was_rgb48 = orig_vi.IsRGB48();
	const bool was_rgb64 = orig_vi.IsRGB64();

	if (was_yuy2)
		clip = InvokeCoreClip(env, "ConvertToYUV422", AVSValue(clip));
	else if (was_rgb24 || was_rgb48)
		clip = InvokeCoreClip(env, "ConvertToPlanarRGB", AVSValue(clip));
	else if (was_rgb32 || was_rgb64)
		clip = InvokeCoreClip(env, "ConvertToPlanarRGBA", AVSValue(clip));

	// Scale anything below 16 bits up (dithering is meaningless when scaling up).
	// An explicitly known YUV range is passed to ConvertBits as fulls/fulld so
	// full-range data is not compressed into the limited-range convention
	// (RGB is always full-scale; the core ignores range for RGB anyway).
	if (clip->GetVideoInfo().BitsPerComponent() < 16) {
		const bool known_range = clip->GetVideoInfo().IsYUV() && range_mode != RANGE_AUTO;
		clip = ConvertBitsDepth(env, clip, 16, -1, known_range, range_mode == RANGE_FULL);
	}

	PClip out = new ColorBalance(clip,
							args[1].AsFloat(0.0), args[2].AsFloat(0.0), args[3].AsFloat(0.0),
							args[4].AsFloat(0.0), args[5].AsFloat(0.0), args[6].AsFloat(0.0),
							args[7].AsFloat(0.0), args[8].AsFloat(0.0), args[9].AsFloat(0.0),
							keep_luma, curve_mode_str, coring_param,
							matrix_str, range_mode,
							env);

	// outSixteenBit=true: keep the 16bit planar output directly without
	// scaling back down or re-packing (YUY2/RGB24/RGB32 are 8bit only;
	// RGB48/RGB64 also come back as RGBP16/RGBAP16).
	if (out_sixteen_bit)
		return out;

	// Back to the caller's bit depth, then to the original packing.
	if (orig_bpc < 16)
		out = ConvertBitsDepth(env, out, orig_bpc, dither - 1);

	if (was_yuy2)
		out = InvokeCoreClip(env, "ConvertToYUY2", AVSValue(out));
	else if (was_rgb24)
		out = InvokeCoreClip(env, "ConvertToRGB24", AVSValue(out));
	else if (was_rgb32)
		out = InvokeCoreClip(env, "ConvertToRGB32", AVSValue(out));
	else if (was_rgb48)
		out = InvokeCoreClip(env, "ConvertToRGB48", AVSValue(out));
	else if (was_rgb64)
		out = InvokeCoreClip(env, "ConvertToRGB64", AVSValue(out));

	return out;
}

ColorBalance::ColorBalance(PClip _child,
						double rs, double gs, double bs, // shadows
						double rm, double gm, double bm, // midtones
						double rh, double gh, double bh, // highlights
						bool keep_luma, const char* curve_mode_str, bool coring_param,
						const char* matrix_str, int range_mode,
						IScriptEnvironment* env): GenericVideoFilter(_child)
{
	if (vi.BitsPerComponent() != 16)
		env->ThrowError("ColorBalance: only 16bit clips are supported");

	if (vi.IsYUV()) {
		if (vi.IsY())
			env->ThrowError("ColorBalance: grayscale clips are not supported");
		if (vi.IsYUVA())
			env->ThrowError("ColorBalance: YUVA clips are not supported");
		if (!vi.Is420() && !vi.Is422() && !vi.Is444())
			env->ThrowError("ColorBalance: only YUV420/422/444, Planar RGB16 and Planar RGBA16 are supported");
	} else if (!vi.IsPlanarRGB() && !vi.IsPlanarRGBA()) {
		env->ThrowError("ColorBalance: only 16bit YUV420/422/444, Planar RGB16 and Planar RGBA16 are supported");
	}

	cyan_red[SHADOWS]		= rs;
	magenta_green[SHADOWS]	= gs;
	yellow_blue[SHADOWS]	= bs;

	cyan_red[MIDTONES]		= rm;
	magenta_green[MIDTONES]	= gm;
	yellow_blue[MIDTONES]	= bm;

	cyan_red[HIGHLIGHTS]	= rh;
	magenta_green[HIGHLIGHTS] = gh;
	yellow_blue[HIGHLIGHTS]	= bh;

	preserve_luminosity = keep_luma;
	like_gimp = ParseCurveMode(curve_mode_str, env);
	fallback_coring = coring_param;
	requested_range = range_mode;
	requested_matrix = ParseMatrixMode(matrix_str, env);
	for (int m = 0; m < 3; ++m) {
		conversions[m][0] = MakeConversion(kMatrixParams[m], true);
		conversions[m][1] = MakeConversion(kMatrixParams[m], false);
	}

	// Frame properties exist since AviSynth+ interface v8 (3.6.0).
	has_frame_props = true;
	try {
		env->CheckVersion(8);
	} catch (const AvisynthError&) {
		has_frame_props = false;
	}

	Create16BitLookupTables();
}

// The six curve tables are needed only while building the pixel LUTs, so
// keep them in a temporary vector instead of 3 MB of per-instance state.
void ColorBalance::Create16BitLookupTables()
{
	const int N = 65536;
	std::vector<double> curves((size_t)N * 6);
	double* shadows16_add    = &curves[(size_t)N * 0];
	double* shadows16_sub    = &curves[(size_t)N * 1];
	double* midtones16_add   = &curves[(size_t)N * 2];
	double* midtones16_sub   = &curves[(size_t)N * 3];
	double* highlights16_add = &curves[(size_t)N * 4];
	double* highlights16_sub = &curves[(size_t)N * 5];

	for (int i = 0; i < N; ++i) {
		double x = i / 65535.0;
		// 16.0*x mirrors the 8bit i/16.0 curve (was 0.0625*x)
		double low = 1.075 - 1.0 / (16.0 * x + 1.0);
		double mid = (2.0 / 3.0) * (1.0 - SQR(2.0 * x - 1.0));

		shadows16_sub[65535 - i] = low;
		shadows16_add[i]         = like_gimp ? low : mid;

		midtones16_sub[i] = mid;
		midtones16_add[i] = mid;

		highlights16_sub[i]         = like_gimp ? low : mid;
		highlights16_add[like_gimp ? (65535 - i) : i] = low;
	}

	const double SCALE = 65535.0 / 255.0; // 257.0

	double* cyan_red_transfer[3];
	double* magenta_green_transfer[3];
	double* yellow_blue_transfer[3];

	cyan_red_transfer[SHADOWS]    = (cyan_red[SHADOWS] > 0)       ? shadows16_add   : shadows16_sub;
	cyan_red_transfer[MIDTONES]   = (cyan_red[MIDTONES] > 0)      ? midtones16_add  : midtones16_sub;
	cyan_red_transfer[HIGHLIGHTS] = (cyan_red[HIGHLIGHTS] > 0)    ? highlights16_add : highlights16_sub;

	magenta_green_transfer[SHADOWS]    = (magenta_green[SHADOWS] > 0)     ? shadows16_add   : shadows16_sub;
	magenta_green_transfer[MIDTONES]   = (magenta_green[MIDTONES] > 0)    ? midtones16_add  : midtones16_sub;
	magenta_green_transfer[HIGHLIGHTS] = (magenta_green[HIGHLIGHTS] > 0)  ? highlights16_add : highlights16_sub;

	yellow_blue_transfer[SHADOWS]    = (yellow_blue[SHADOWS] > 0)       ? shadows16_add   : shadows16_sub;
	yellow_blue_transfer[MIDTONES]   = (yellow_blue[MIDTONES] > 0)      ? midtones16_add  : midtones16_sub;
	yellow_blue_transfer[HIGHLIGHTS] = (yellow_blue[HIGHLIGHTS] > 0)    ? highlights16_add : highlights16_sub;

	for (int i = 0; i < N; ++i) {
		int r_n = i, g_n = i, b_n = i;

		r_n = CLAMP065535(r_n + (int)(cyan_red[SHADOWS]       * cyan_red_transfer[SHADOWS][r_n]       * SCALE));
		r_n = CLAMP065535(r_n + (int)(cyan_red[MIDTONES]      * cyan_red_transfer[MIDTONES][r_n]      * SCALE));
		r_n = CLAMP065535(r_n + (int)(cyan_red[HIGHLIGHTS]    * cyan_red_transfer[HIGHLIGHTS][r_n]    * SCALE));

		g_n = CLAMP065535(g_n + (int)(magenta_green[SHADOWS]    * magenta_green_transfer[SHADOWS][g_n]    * SCALE));
		g_n = CLAMP065535(g_n + (int)(magenta_green[MIDTONES]   * magenta_green_transfer[MIDTONES][g_n]   * SCALE));
		g_n = CLAMP065535(g_n + (int)(magenta_green[HIGHLIGHTS] * magenta_green_transfer[HIGHLIGHTS][g_n] * SCALE));

		b_n = CLAMP065535(b_n + (int)(yellow_blue[SHADOWS]    * yellow_blue_transfer[SHADOWS][b_n]    * SCALE));
		b_n = CLAMP065535(b_n + (int)(yellow_blue[MIDTONES]   * yellow_blue_transfer[MIDTONES][b_n]   * SCALE));
		b_n = CLAMP065535(b_n + (int)(yellow_blue[HIGHLIGHTS] * yellow_blue_transfer[HIGHLIGHTS][b_n] * SCALE));

		r16_lookup[i] = (uint16_t)r_n;
		g16_lookup[i] = (uint16_t)g_n;
		b16_lookup[i] = (uint16_t)b_n;
	}
}

bool ColorBalance::GetIntProp(const PVideoFrame& src, IScriptEnvironment* env,
							  const char* key, int64_t& value) const
{
	if (!has_frame_props) return false;
	const AVSMap* map = env->getFramePropsRO(src);
	if (!map) return false;
	int error = 0;
	const int64_t v = env->propGetInt(map, key, 0, &error);
	if (error) return false;
	value = v;
	return true;
}

int ColorBalance::ResolveMatrixId(const PVideoFrame& src, IScriptEnvironment* env) const
{
	if (requested_matrix != MATRIX_AUTO) return requested_matrix;

	int64_t m = 0;
	if (GetIntProp(src, env, "_Matrix", m)) {
		switch (m) {
		case 1: return MATRIX_709;
		case 5:
		case 6: return MATRIX_601;
		case 9: return MATRIX_2020;
		case 2: // Unspecified (common with ffms2/LSMASH): BT.709 fallback.
			return MATRIX_709;
		default:
			env->ThrowError("ColorBalance: unsupported frame property _Matrix=%d for matrix=\"auto\" "
							"(supported: 1=BT.709, 2=unspecified, 5/6=BT.601, 9=BT.2020nc)",
							(int)m);
		}
	}
	// Property absent: BT.709 fallback.
	return MATRIX_709;
}

bool ColorBalance::ResolveCoring(const PVideoFrame& src, IScriptEnvironment* env) const
{
	if (requested_range == RANGE_LIMITED) return true;
	if (requested_range == RANGE_FULL) return false;

	int64_t r = 0;
	if (GetIntProp(src, env, "_ColorRange", r)) {
		if (r == 0) return false; // full range
		if (r == 1) return true;  // limited/TV range
		env->ThrowError("ColorBalance: unsupported frame property _ColorRange=%d for range=\"auto\" "
						"(supported: 0=full, 1=limited)",
						(int)r);
	}
	// Property absent: fall back to the legacy coring default/parameter.
	return fallback_coring;
}

PVideoFrame __stdcall ColorBalance::GetFrame(int n, IScriptEnvironment* env)
{
	PVideoFrame src = child->GetFrame(n, env);
	PVideoFrame dst = env->NewVideoFrame(vi);

	if (vi.IsYUV()) {
		const int matrix_id = ResolveMatrixId(src, env);
		const bool coring = ResolveCoring(src, env);
		const Conversion& cv = conversions[matrix_id][coring ? 0 : 1];

		if (vi.Is420())      ProcessYUV420(src, dst, cv);
		else if (vi.Is422()) ProcessYUV422(src, dst, cv);
		else if (vi.Is444()) ProcessYUV444(src, dst, cv);
		else env->ThrowError("ColorBalance: unsupported YUV layout");
	} else if (vi.IsPlanarRGB() || vi.IsPlanarRGBA()) {
		ProcessPlanarRGB(src, dst);
	} else {
		env->ThrowError("ColorBalance: unsupported pixel format");
	}

	if (has_frame_props)
		env->copyFrameProps(src, dst);
	return dst;
}

/* ---------------- YUV420P16: 2x2 blocks share one U/V pair ---------------- */
void ColorBalance::ProcessYUV420(const PVideoFrame& src, const PVideoFrame& dst, const Conversion& cv)
{
	uint16_t* y_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_Y);
	uint16_t* u_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_U);
	uint16_t* v_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_V);
	const uint16_t* s_y = (const uint16_t*)src->GetReadPtr(PLANAR_Y);
	const uint16_t* s_u = (const uint16_t*)src->GetReadPtr(PLANAR_U);
	const uint16_t* s_v = (const uint16_t*)src->GetReadPtr(PLANAR_V);
	const int y_pitch  = dst->GetPitch(PLANAR_Y) >> 1;
	const int uv_pitch = dst->GetPitch(PLANAR_U) >> 1;
	const int v_pitch  = dst->GetPitch(PLANAR_V) >> 1;
	const int s_y_pitch = src->GetPitch(PLANAR_Y) >> 1;
	const int s_uv_pitch = src->GetPitch(PLANAR_U) >> 1;
	const int s_v_pitch = src->GetPitch(PLANAR_V) >> 1;
	const int uv_w = dst->GetRowSize(PLANAR_U) >> 1;
	const int uv_h = dst->GetHeight(PLANAR_U);
	const int y_row_bytes = vi.width * 2;

	if (preserve_luminosity) {
		// keep_luma: copy the original luma plane untouched, only update U/V
		for (int h = 0; h < vi.height; ++h)
			memcpy(y_ptr + h * y_pitch, s_y + h * s_y_pitch, y_row_bytes);
	}

	for (int h = 0; h < uv_h; ++h) {
		const uint16_t* y0 = s_y + (h * 2) * s_y_pitch;
		const uint16_t* y1 = y0 + s_y_pitch;
		const uint16_t* up = s_u + h * s_uv_pitch;
		const uint16_t* vp = s_v + h * s_v_pitch;
		uint16_t* dup = u_ptr + h * uv_pitch;
		uint16_t* dvp = v_ptr + h * v_pitch;

		for (int w = 0; w < uv_w; ++w) {
			const int u_in = up[w], v_in = vp[w];
			uint32_t u_sum = 0, v_sum = 0;
			const uint16_t* y_samples[4] = { y0 + w * 2, y0 + w * 2 + 1, y1 + w * 2, y1 + w * 2 + 1 };
			uint16_t* y_out[4];
			if (!preserve_luminosity) {
				uint16_t* dy0 = y_ptr + (h * 2) * y_pitch;
				uint16_t* dy1 = dy0 + y_pitch;
				y_out[0] = dy0 + w * 2; y_out[1] = dy0 + w * 2 + 1;
				y_out[2] = dy1 + w * 2; y_out[3] = dy1 + w * 2 + 1;
			}

			for (int k = 0; k < 4; ++k) {
				int r, g, b;
				YUV16_to_RGB16(y_samples[k][0], u_in, v_in, cv, r, g, b);
				int rn = r16_lookup[r];
				int gn = g16_lookup[g];
				int bn = b16_lookup[b];
				int yo, uo, vo;
				RGB16_to_YUV16(rn, gn, bn, cv, yo, uo, vo);
				if (!preserve_luminosity)
					y_out[k][0] = (uint16_t)yo;
				u_sum += (uint32_t)uo;
				v_sum += (uint32_t)vo;
			}
			dup[w] = (uint16_t)((u_sum + 2) >> 2);
			dvp[w] = (uint16_t)((v_sum + 2) >> 2);
		}
	}
}

/* ---------------- YUV422P16: 2x1 pairs share one U/V pair ---------------- */
void ColorBalance::ProcessYUV422(const PVideoFrame& src, const PVideoFrame& dst, const Conversion& cv)
{
	uint16_t* y_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_Y);
	uint16_t* u_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_U);
	uint16_t* v_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_V);
	const uint16_t* s_y = (const uint16_t*)src->GetReadPtr(PLANAR_Y);
	const uint16_t* s_u = (const uint16_t*)src->GetReadPtr(PLANAR_U);
	const uint16_t* s_v = (const uint16_t*)src->GetReadPtr(PLANAR_V);
	const int y_pitch  = dst->GetPitch(PLANAR_Y) >> 1;
	const int uv_pitch = dst->GetPitch(PLANAR_U) >> 1;
	const int v_pitch  = dst->GetPitch(PLANAR_V) >> 1;
	const int s_y_pitch = src->GetPitch(PLANAR_Y) >> 1;
	const int s_uv_pitch = src->GetPitch(PLANAR_U) >> 1;
	const int s_v_pitch = src->GetPitch(PLANAR_V) >> 1;
	const int pair_w = dst->GetRowSize(PLANAR_U) >> 1;  // number of UV pairs per row
	const int height = dst->GetHeight();
	const int y_row_bytes = vi.width * 2;

	if (preserve_luminosity) {
		for (int h = 0; h < height; ++h)
			memcpy(y_ptr + h * y_pitch, s_y + h * s_y_pitch, y_row_bytes);
	}

	for (int h = 0; h < height; ++h) {
		const uint16_t* y0 = s_y + h * s_y_pitch;
		const uint16_t* up = s_u + h * s_uv_pitch;
		const uint16_t* vp = s_v + h * s_v_pitch;
		uint16_t* dup = u_ptr + h * uv_pitch;
		uint16_t* dvp = v_ptr + h * v_pitch;
		uint16_t* dy = y_ptr + h * y_pitch;

		for (int w = 0; w < pair_w; ++w) {
			const int u_in = up[w], v_in = vp[w];
			uint32_t u_sum = 0, v_sum = 0;

			for (int k = 0; k < 2; ++k) {
				int r, g, b;
				YUV16_to_RGB16(y0[w * 2 + k], u_in, v_in, cv, r, g, b);
				int rn = r16_lookup[r];
				int gn = g16_lookup[g];
				int bn = b16_lookup[b];
				int yo, uo, vo;
				RGB16_to_YUV16(rn, gn, bn, cv, yo, uo, vo);
				if (!preserve_luminosity)
					dy[w * 2 + k] = (uint16_t)yo;
				u_sum += (uint32_t)uo;
				v_sum += (uint32_t)vo;
			}
			dup[w] = (uint16_t)((u_sum + 1) >> 1);
			dvp[w] = (uint16_t)((v_sum + 1) >> 1);
		}
	}
}

/* ---------------- YUV444P16: 1:1 independent U/V ---------------- */
void ColorBalance::ProcessYUV444(const PVideoFrame& src, const PVideoFrame& dst, const Conversion& cv)
{
	uint16_t* y_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_Y);
	uint16_t* u_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_U);
	uint16_t* v_ptr = (uint16_t*)dst->GetWritePtr(PLANAR_V);
	const uint16_t* s_y = (const uint16_t*)src->GetReadPtr(PLANAR_Y);
	const uint16_t* s_u = (const uint16_t*)src->GetReadPtr(PLANAR_U);
	const uint16_t* s_v = (const uint16_t*)src->GetReadPtr(PLANAR_V);
	const int pitch  = dst->GetPitch(PLANAR_Y) >> 1;
	const int u_pitch = dst->GetPitch(PLANAR_U) >> 1;
	const int v_pitch = dst->GetPitch(PLANAR_V) >> 1;
	const int s_pitch = src->GetPitch(PLANAR_Y) >> 1;
	const int s_u_pitch = src->GetPitch(PLANAR_U) >> 1;
	const int s_v_pitch = src->GetPitch(PLANAR_V) >> 1;
	const int width = dst->GetRowSize(PLANAR_Y) >> 1;
	const int height = dst->GetHeight();
	const int y_row_bytes = vi.width * 2;

	if (preserve_luminosity) {
		// keep_luma: copy the original luma plane untouched, only update U/V
		for (int h = 0; h < height; ++h)
			memcpy(y_ptr + h * pitch, s_y + h * s_pitch, y_row_bytes);
	}

	for (int h = 0; h < height; ++h) {
		const uint16_t* sy = s_y + h * s_pitch;
		const uint16_t* su = s_u + h * s_u_pitch;
		const uint16_t* sv = s_v + h * s_v_pitch;
		uint16_t* dy = y_ptr + h * pitch;
		uint16_t* du = u_ptr + h * u_pitch;
		uint16_t* dv = v_ptr + h * v_pitch;

		for (int w = 0; w < width; ++w) {
			int r, g, b;
			YUV16_to_RGB16(sy[w], su[w], sv[w], cv, r, g, b);
			int rn = r16_lookup[r];
			int gn = g16_lookup[g];
			int bn = b16_lookup[b];
			int yo, uo, vo;
			RGB16_to_YUV16(rn, gn, bn, cv, yo, uo, vo);
			if (!preserve_luminosity)
				dy[w] = (uint16_t)yo;
			du[w] = (uint16_t)uo;
			dv[w] = (uint16_t)vo;
		}
	}
}

/* ---------------- Planar RGB / RGBA 16bit ---------------- */
void ColorBalance::ProcessPlanarRGB(const PVideoFrame& src, const PVideoFrame& dst)
{
	const uint16_t* s_r = (const uint16_t*)src->GetReadPtr(PLANAR_R);
	const uint16_t* s_g = (const uint16_t*)src->GetReadPtr(PLANAR_G);
	const uint16_t* s_b = (const uint16_t*)src->GetReadPtr(PLANAR_B);
	uint16_t* d_r = (uint16_t*)dst->GetWritePtr(PLANAR_R);
	uint16_t* d_g = (uint16_t*)dst->GetWritePtr(PLANAR_G);
	uint16_t* d_b = (uint16_t*)dst->GetWritePtr(PLANAR_B);
	const int r_pitch = dst->GetPitch(PLANAR_R) >> 1;
	const int g_pitch = dst->GetPitch(PLANAR_G) >> 1;
	const int b_pitch = dst->GetPitch(PLANAR_B) >> 1;
	const int s_r_pitch = src->GetPitch(PLANAR_R) >> 1;
	const int s_g_pitch = src->GetPitch(PLANAR_G) >> 1;
	const int s_b_pitch = src->GetPitch(PLANAR_B) >> 1;
	const int width = dst->GetRowSize(PLANAR_R) >> 1;
	const int height = dst->GetHeight();

	// alpha plane: direct copy (own pitch, not R's)
	if (vi.IsPlanarRGBA()) {
		const uint16_t* s_a = (const uint16_t*)src->GetReadPtr(PLANAR_A);
		uint16_t* d_a = (uint16_t*)dst->GetWritePtr(PLANAR_A);
		const int a_pitch = dst->GetPitch(PLANAR_A) >> 1;
		const int s_a_pitch = src->GetPitch(PLANAR_A) >> 1;
		for (int h = 0; h < height; ++h)
			memcpy(d_a + h * a_pitch, s_a + h * s_a_pitch, width * 2);
	}

	for (int h = 0; h < height; ++h) {
		const uint16_t* sr = s_r + h * s_r_pitch;
		const uint16_t* sg = s_g + h * s_g_pitch;
		const uint16_t* sb = s_b + h * s_b_pitch;
		uint16_t* dr = d_r + h * r_pitch;
		uint16_t* dg = d_g + h * g_pitch;
		uint16_t* db = d_b + h * b_pitch;
		for (int w = 0; w < width; ++w) {
			int rn = r16_lookup[sr[w]];
			int gn = g16_lookup[sg[w]];
			int bn = b16_lookup[sb[w]];
			if (preserve_luminosity) {
				// GIMP/FFmpeg preserve-luminosity: keep the original pixel's
				// HSL lightness L (H and S come from the adjusted pixel).
				PreserveLightness16(sr[w], sg[w], sb[w], rn, gn, bn);
			}
			dr[w] = (uint16_t)rn;
			dg[w] = (uint16_t)gn;
			db[w] = (uint16_t)bn;
		}
	}
}

/* ---------------- plugin entry (AviSynth+ v3) ---------------- */
const AVS_Linkage* AVS_linkage = nullptr;

extern "C" __declspec(dllexport) const char* __stdcall
AvisynthPluginInit3(IScriptEnvironment* env, const AVS_Linkage* const vectors)
{
	AVS_linkage = vectors;
	env->AddFunction("ColorBalance",
		"c[rs]f[gs]f[bs]f[rm]f[gm]f[bm]f[rh]f[gh]f[bh]f[keep_luma]b[curve_mode]s[coring]b[matrix]s[range]s[dither]i[outSixteenBit]b",
		ColorBalance::Create, 0);
	return "'ColorBalance' 16bit YUV/RGB plugin (BT.601/709/2020nc, auto frame props, any input bit depth)";
}
