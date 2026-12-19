// ColorBalance - AviSynth+ front end
//
// Thin wrapper around cb_core: Create() normalizes packed / sub-16bit clips to
// 16-bit planar, runs the shared core, restores the original bit depth and
// packing, and exports AvisynthPluginInit3.

#if !defined(CB_ENABLE_AVS) || CB_ENABLE_AVS

#include "avisynth.h"
#include "cb_core.h"

#include <stdint.h>
#include <string.h>
#include <string>

// ---------------------------------------------------------------------------
// AviSynth+ filter wrapper
// ---------------------------------------------------------------------------

class ColorBalance : public GenericVideoFilter
{
	ColorBalanceCore core;
	bool has_frame_props;   // interface >= v8 (frame properties available)

	bool GetIntProp(const PVideoFrame& src, IScriptEnvironment* env,
					const char* key, int64_t& value) const;
	int  ResolveMatrixId(const PVideoFrame& src, IScriptEnvironment* env) const;
	bool ResolveLimited(const PVideoFrame& src, IScriptEnvironment* env) const;

public:
	ColorBalance(PClip _child,
				double rs, double gs, double bs, // shadows
				double rm, double gm, double bm, // midtones
				double rh, double gh, double bh, // highlights
				bool keep_luma, const char* curve_mode_str,
				const char* matrix_str, int range_mode, int opt,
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
						"requires the AviSynth+ 3.x conversion functions", fn);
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

	// matrix omitted -> "auto" (frame property driven, BT.709 fallback)
	const char* matrix_str = args[12].Defined() ? args[12].AsString() : "auto";

	// range omitted -> "auto" (_ColorRange driven, limited fallback).
	int range_mode;
	if (args[13].Defined()) {
		std::string perr;
		if (!ParseRangeMode(args[13].AsString(), range_mode, perr))
			env->ThrowError("%s", perr.c_str());
	} else {
		range_mode = RANGE_AUTO;
	}

	// Scale-down dither: 0 = none, 1 = ordered (default), 2 = Floyd-Steinberg.
	// ConvertBitsDepth takes the ConvertBits convention (-1/0/1).
	int dither = 1;
	if (args[14].Defined()) {
		dither = args[14].AsInt(1);
		if (dither < 0 || dither > 2)
			env->ThrowError("ColorBalance: dither must be 0 (none), 1 (ordered) or 2 (Floyd-Steinberg)");
	}

	// out_sixteen_bit=true: return the core's 16bit planar clip directly.
	const bool out_sixteen_bit = args[15].AsBool(false);

	// SIMD level: 0 = best the CPU supports, 1 = C, 2 = AVX, 3 = AVX2.
	const int opt = args[16].AsInt(CB_OPT_AUTO);
	if (opt < CB_OPT_AUTO || opt > CB_OPT_AVX2)
		env->ThrowError("ColorBalance: opt must be 0 (auto), 1 (C), 2 (AVX) or 3 (AVX2)");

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

	// An explicitly pinned YUV range (range="full"/"limited") is passed to
	// ConvertBits as fulls/fulld in BOTH directions, so full-range data is
	// scaled full-to-full up and down instead of being compressed by the
	// limited-range default (RGB is always full-scale; the core ignores range
	// for RGB anyway). range="auto" leaves ConvertBits at its default.
	const bool known_range = orig_vi.IsYUV() && range_mode != RANGE_AUTO;
	const bool full_range = range_mode == RANGE_FULL;

	// Scale anything below 16 bits up (dithering is meaningless when scaling up).
	if (clip->GetVideoInfo().BitsPerComponent() < 16)
		clip = ConvertBitsDepth(env, clip, 16, -1, known_range, full_range);

	PClip out = new ColorBalance(clip,
							args[1].AsFloat(0.0), args[2].AsFloat(0.0), args[3].AsFloat(0.0),
							args[4].AsFloat(0.0), args[5].AsFloat(0.0), args[6].AsFloat(0.0),
							args[7].AsFloat(0.0), args[8].AsFloat(0.0), args[9].AsFloat(0.0),
							keep_luma, curve_mode_str,
							matrix_str, range_mode, opt,
							env);

	// out_sixteen_bit=true: keep the 16bit planar output directly without
	// scaling back down or re-packing (YUY2/RGB24/RGB32 are 8bit only;
	// RGB48/RGB64 also come back as RGBP16/RGBAP16).
	if (out_sixteen_bit)
		return out;

	// Back to the caller's bit depth, then to the original packing. The same
	// known-range flag is reused here so a full-range source scales
	// full-to-full on the way down as well.
	if (orig_bpc < 16)
		out = ConvertBitsDepth(env, out, orig_bpc, dither - 1, known_range, full_range);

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
						bool keep_luma, const char* curve_mode_str,
						const char* matrix_str, int range_mode, int opt,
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

	std::string perr;
	bool like_gimp = true;
	if (!ParseCurveMode(curve_mode_str, like_gimp, perr))
		env->ThrowError("%s", perr.c_str());

	int requested_matrix = MATRIX_AUTO;
	if (!ParseMatrixMode(matrix_str, requested_matrix, perr))
		env->ThrowError("%s", perr.c_str());

	CoreParams params;
	params.cyan_red[0] = rs;
	params.magenta_green[0] = gs;
	params.yellow_blue[0] = bs;
	params.cyan_red[1] = rm;
	params.magenta_green[1] = gm;
	params.yellow_blue[1] = bm;
	params.cyan_red[2] = rh;
	params.magenta_green[2] = gh;
	params.yellow_blue[2] = bh;
	params.keep_luma = keep_luma;
	params.like_gimp = like_gimp;
	params.requested_matrix = requested_matrix;
	params.requested_range = range_mode;
	params.opt = opt;
	core.Init(params);

	// Frame properties exist since AviSynth+ interface v8 (3.6.0).
	has_frame_props = true;
	try {
		env->CheckVersion(8);
	} catch (const AvisynthError&) {
		has_frame_props = false;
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
	if (core.requested_matrix() != MATRIX_AUTO) return core.requested_matrix();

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

bool ColorBalance::ResolveLimited(const PVideoFrame& src, IScriptEnvironment* env) const
{
	if (core.requested_range() == RANGE_LIMITED) return true;
	if (core.requested_range() == RANGE_FULL) return false;

	int64_t r = 0;
	if (GetIntProp(src, env, "_ColorRange", r)) {
		if (r == 0) return false; // full range
		if (r == 1) return true;  // limited/TV range
		env->ThrowError("ColorBalance: unsupported frame property _ColorRange=%d for range=\"auto\" "
						"(supported: 0=full, 1=limited)",
						(int)r);
	}
	// Property absent: limited (the legacy coring default).
	return true;
}

PVideoFrame __stdcall ColorBalance::GetFrame(int n, IScriptEnvironment* env)
{
	PVideoFrame src = child->GetFrame(n, env);
	PVideoFrame dst = env->NewVideoFrame(vi);

	if (vi.IsYUV()) {
		const int matrix_id = ResolveMatrixId(src, env);
		const bool limited = ResolveLimited(src, env);
		const Conversion& cv = core.GetConversion(matrix_id, limited);

		PlaneRO in[3] = {
			{ (const uint16_t*)src->GetReadPtr(PLANAR_Y), src->GetPitch(PLANAR_Y) >> 1 },
			{ (const uint16_t*)src->GetReadPtr(PLANAR_U), src->GetPitch(PLANAR_U) >> 1 },
			{ (const uint16_t*)src->GetReadPtr(PLANAR_V), src->GetPitch(PLANAR_V) >> 1 }
		};
		PlaneRW out[3] = {
			{ (uint16_t*)dst->GetWritePtr(PLANAR_Y), dst->GetPitch(PLANAR_Y) >> 1 },
			{ (uint16_t*)dst->GetWritePtr(PLANAR_U), dst->GetPitch(PLANAR_U) >> 1 },
			{ (uint16_t*)dst->GetWritePtr(PLANAR_V), dst->GetPitch(PLANAR_V) >> 1 }
		};
		const int y_width = dst->GetRowSize(PLANAR_Y) >> 1;
		const int y_height = dst->GetHeight();
		const int c_width = dst->GetRowSize(PLANAR_U) >> 1;
		const int c_height = dst->GetHeight(PLANAR_U);

		if (vi.Is420())
			core.ProcessYUV(in, out, y_width, y_height, c_width, c_height, 1, 1, cv);
		else if (vi.Is422())
			core.ProcessYUV(in, out, y_width, y_height, c_width, c_height, 1, 0, cv);
		else if (vi.Is444())
			core.ProcessYUV(in, out, y_width, y_height, c_width, c_height, 0, 0, cv);
		else
			env->ThrowError("ColorBalance: unsupported YUV layout");
	} else if (vi.IsPlanarRGB() || vi.IsPlanarRGBA()) {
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

		PlaneRO in[3] = {
			{ (const uint16_t*)src->GetReadPtr(PLANAR_R), src->GetPitch(PLANAR_R) >> 1 },
			{ (const uint16_t*)src->GetReadPtr(PLANAR_G), src->GetPitch(PLANAR_G) >> 1 },
			{ (const uint16_t*)src->GetReadPtr(PLANAR_B), src->GetPitch(PLANAR_B) >> 1 }
		};
		PlaneRW out[3] = {
			{ (uint16_t*)dst->GetWritePtr(PLANAR_R), dst->GetPitch(PLANAR_R) >> 1 },
			{ (uint16_t*)dst->GetWritePtr(PLANAR_G), dst->GetPitch(PLANAR_G) >> 1 },
			{ (uint16_t*)dst->GetWritePtr(PLANAR_B), dst->GetPitch(PLANAR_B) >> 1 }
		};
		core.ProcessPlanarRGB(in, out, width, height);
	} else {
		env->ThrowError("ColorBalance: unsupported pixel format");
	}

	if (has_frame_props)
		env->copyFrameProps(src, dst);
	return dst;
}

/* ---------------- plugin entry (AviSynth+ v3) ---------------- */
const AVS_Linkage* AVS_linkage = nullptr;

#ifdef _WIN32
#define CB_AVS_EXPORT extern "C" __declspec(dllexport)
#else
#define CB_AVS_EXPORT extern "C" __attribute__((visibility("default")))
#endif

CB_AVS_EXPORT const char* __stdcall
AvisynthPluginInit3(IScriptEnvironment* env, const AVS_Linkage* const vectors)
{
	AVS_linkage = vectors;
	env->AddFunction("ColorBalance",
		"c[rs]f[gs]f[bs]f[rm]f[gm]f[bm]f[rh]f[gh]f[bh]f[keep_luma]b[curve_mode]s[matrix]s[range]s[dither]i[out_sixteen_bit]b[opt]i",
		ColorBalance::Create, 0);
	return "'ColorBalance' 16bit YUV/RGB plugin (BT.601/709/2020nc, auto frame props, any input bit depth)";
}

#endif // CB_ENABLE_AVS
