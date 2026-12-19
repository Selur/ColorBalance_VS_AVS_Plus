// TestHarness2.cpp - end-to-end test for the ColorBalance plugin (v0.7)
// against a real Avisynth+ core (CreateScriptEnvironment2 + plugin Init3 + Invoke).
// Build (MSVC x64):  cl /nologo /EHsc /O2 /W3 /utf-8 TestHarness2.cpp /Fe:TestHarness2.exe /link avisynth.lib
// Run:  TestHarness2.exe ColorBalance_x64.dll
#include <windows.h>
#include "avisynth.h"
#include "src/cb_core.h"   // for the T22b ProcessYUV odd-dimension unit test
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <vector>

// the harness owns AVS_linkage; it is filled from the core's exported
// (C++-mangled) data symbol right after LoadLibrary, below.
const AVS_Linkage* AVS_linkage = nullptr;

static int g_failures = 0;
static int g_checks = 0;
#define CHECK(cond, msg) do { ++g_checks; if (!(cond)) { ++g_failures; printf("FAIL: %s\n", msg); } } while (0)

/* ---------------- reference math (mirrors the plugin v0.5) ---------------- */
struct RefMatrix { double kr, kg, kb; };
static const RefMatrix kRefMatrices[3] = {
	{ 0.2990, 0.5870, 0.1140 },
	{ 0.2126, 0.7152, 0.0722 },
	{ 0.2627, 0.6780, 0.0593 }
};

struct RefConv {
	bool coring;
	long long yc, rc, gd, ge, bd;
	long long yr, yg, yb, ur, ug, ub, vr, vg, vb;
};

static inline int ref_clamp(int i, int lo, int hi) { return i < lo ? lo : (i > hi ? hi : i); }
static inline int ref_round_shift16(long long v) {
	return (int)(v >= 0 ? (v + 32768) >> 16 : -(((-v) + 32768) >> 16));
}

static RefConv ref_make_conv(int matrix, bool coring) {
	const RefMatrix& m = kRefMatrices[matrix];
	const double S = 65536.0, maxv = 65535.0;
	const double yRange = coring ? 56064.0 : 65535.0;
	const double cRange = coring ? 57344.0 : 65535.0;
	RefConv cv;
	cv.coring = coring;
	cv.yc = llround(S * (maxv / yRange));
	const double cd = S * (maxv / cRange);
	cv.rc = llround(cd * 2.0 * (1.0 - m.kr));
	cv.bd = llround(cd * 2.0 * (1.0 - m.kb));
	cv.gd = llround(-cd * (2.0 * m.kb * (1.0 - m.kb) / m.kg));
	cv.ge = llround(-cd * (2.0 * m.kr * (1.0 - m.kr) / m.kg));

	const long long yTotal = llround(S * (yRange / maxv));
	const long long yr = llround((double)yTotal * m.kr);
	const long long yb = llround((double)yTotal * m.kb);
	cv.yr = yr; cv.yb = yb; cv.yg = yTotal - yr - yb;

	const double cs = S * (cRange / maxv);
	const long long ur = llround(-cs * m.kr / (2.0 * (1.0 - m.kb)));
	const long long ug = llround(-cs * m.kg / (2.0 * (1.0 - m.kb)));
	cv.ur = ur; cv.ug = ug; cv.ub = -(ur + ug);

	const long long vb = llround(-cs * m.kb / (2.0 * (1.0 - m.kr)));
	const long long vg = llround(-cs * m.kg / (2.0 * (1.0 - m.kr)));
	cv.vr = -(vb + vg); cv.vg = vg; cv.vb = vb;
	return cv;
}

static void ref_yuv_to_rgb(int y, int u, int v, const RefConv& cv, int& r, int& g, int& b) {
	const int ymin = cv.coring ? 4096 : 0, ymax = cv.coring ? 60160 : 65535;
	const int cmin = cv.coring ? 4096 : 0, cmax = cv.coring ? 61440 : 65535;
	y = ref_clamp(y, ymin, ymax);
	u = ref_clamp(u, cmin, cmax);
	v = ref_clamp(v, cmin, cmax);
	const long long c = (long long)y - (cv.coring ? 4096 : 0);
	const long long d = (long long)u - 32768, e = (long long)v - 32768;
	r = ref_clamp(ref_round_shift16(cv.yc * c + cv.rc * e), 0, 65535);
	g = ref_clamp(ref_round_shift16(cv.yc * c + cv.gd * d + cv.ge * e), 0, 65535);
	b = ref_clamp(ref_round_shift16(cv.yc * c + cv.bd * d), 0, 65535);
}

static void ref_rgb_to_yuv(int r, int g, int b, const RefConv& cv, int& y, int& u, int& v) {
	const int ymin = cv.coring ? 4096 : 0, ymax = cv.coring ? 60160 : 65535;
	const int cmin = cv.coring ? 4096 : 0, cmax = cv.coring ? 61440 : 65535;
	y = (cv.coring ? 4096 : 0) + ref_round_shift16(cv.yr * r + cv.yg * g + cv.yb * b);
	u = 32768 + ref_round_shift16(cv.ur * r + cv.ug * g + cv.ub * b);
	v = 32768 + ref_round_shift16(cv.vr * r + cv.vg * g + cv.vb * b);
	y = ref_clamp(y, ymin, ymax);
	u = ref_clamp(u, cmin, cmax);
	v = ref_clamp(v, cmin, cmax);
}

/* reference mirror of the plugin's lightness preservation (modern GIMP /
   FFmpeg float logic; mirrors ColorBalance.cpp operation-for-operation so
   comparisons can be exact) */
static inline float ref_clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
static inline float ref_hue_to_rgb(float p, float q, float t) {
	if (t < 0.0f) t += 1.0f;
	if (t > 1.0f) t -= 1.0f;
	if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
	if (t < 0.5f) return q;
	if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
	return p;
}
static void ref_preserve_lightness16(int orig_r, int orig_g, int orig_b, int& r, int& g, int& b) {
	const float inv = 1.0f / 65535.0f;
	const float ro = orig_r * inv, go = orig_g * inv, bo = orig_b * inv;
	const float max_o = (ro > go) ? (ro > bo ? ro : bo) : (go > bo ? go : bo);
	const float min_o = (ro < go) ? (ro < bo ? ro : bo) : (go < bo ? go : bo);
	const float l_orig = 0.5f * (max_o + min_o);
	const float rn = r * inv, gn = g * inv, bn = b * inv;
	const float max_n = (rn > gn) ? (rn > bn ? rn : bn) : (gn > bn ? gn : bn);
	const float min_n = (rn < gn) ? (rn < bn ? rn : bn) : (gn < bn ? gn : bn);
	const float d = max_n - min_n;
	if (d <= 0.0f) {
		const int v = ref_clamp((int)lrintf(l_orig * 65535.0f), 0, 65535);
		r = g = b = v;
		return;
	}
	const float l_new = 0.5f * (max_n + min_n);
	const float s = (l_new <= 0.5f) ? (d / (max_n + min_n)) : (d / (2.0f - max_n - min_n));
	float h;
	if (max_n == rn)      h = (gn - bn) / d + (gn < bn ? 6.0f : 0.0f);
	else if (max_n == gn) h = (bn - rn) / d + 2.0f;
	else                  h = (rn - gn) / d + 4.0f;
	h *= (1.0f / 6.0f);
	const float q = (l_orig < 0.5f) ? (l_orig * (1.0f + s)) : (l_orig + s - l_orig * s);
	const float p = 2.0f * l_orig - q;
	r = ref_clamp((int)lrintf(ref_clamp01(ref_hue_to_rgb(p, q, h + 1.0f / 3.0f)) * 65535.0f), 0, 65535);
	g = ref_clamp((int)lrintf(ref_clamp01(ref_hue_to_rgb(p, q, h)) * 65535.0f), 0, 65535);
	b = ref_clamp((int)lrintf(ref_clamp01(ref_hue_to_rgb(p, q, h - 1.0f / 3.0f)) * 65535.0f), 0, 65535);
}

// adj[pass*3 + channel]: 0=R, 1=G, 2=B
static void ref_build_lut(double adj[9], bool like_gimp, uint16_t* rl, uint16_t* gl, uint16_t* bl) {
	static double sh_add[65536], sh_sub[65536], mi_add[65536], mi_sub[65536], hi_add[65536], hi_sub[65536];
	for (int i = 0; i < 65536; ++i) {
		double x = i / 65535.0;
		double low = 1.075 - 1.0 / (16.0 * x + 1.0);
		double mid = (2.0 / 3.0) * (1.0 - (2.0 * x - 1.0) * (2.0 * x - 1.0));
		sh_sub[65535 - i] = low;
		sh_add[i] = like_gimp ? low : mid;
		mi_sub[i] = mid;
		mi_add[i] = mid;
		hi_sub[i] = like_gimp ? low : mid;
		hi_add[like_gimp ? (65535 - i) : i] = low;
	}
	const double SCALE = 65535.0 / 255.0;
	double* tr[3][3] = {
		{ sh_add, mi_add, hi_add },
		{ sh_sub, mi_sub, hi_sub }
	};
	for (int i = 0; i < 65536; ++i) {
		int ch[3] = { i, i, i };
		for (int pass = 0; pass < 3; ++pass) {
			for (int c = 0; c < 3; ++c) {
				double a = adj[pass * 3 + c];
				ch[c] = ref_clamp(ch[c] + (int)(a * tr[a > 0 ? 0 : 1][pass][ch[c]] * SCALE), 0, 65535);
			}
		}
		rl[i] = (uint16_t)ch[0]; gl[i] = (uint16_t)ch[1]; bl[i] = (uint16_t)ch[2];
	}
}

/* ---------------- fake source clip backed by a real core frame ---------------- */
class FakeClip : public IClip {
public:
	VideoInfo vi;
	PVideoFrame frame;   // frame 0
	PVideoFrame frame2;  // frame 1 (for per-frame property tests)
	FakeClip(const VideoInfo& _vi) : vi(_vi) {}
	virtual PVideoFrame __stdcall GetFrame(int n, IScriptEnvironment* env) { return n == 0 ? frame : frame2; }
	virtual bool __stdcall GetParity(int n) { return false; }
	virtual void __stdcall GetAudio(void* b, int64_t s, int64_t c, IScriptEnvironment* e) {}
	virtual int __stdcall SetCacheHints(int a, int b) { return 0; }
	virtual const VideoInfo& __stdcall GetVideoInfo() { return vi; }
};

static VideoInfo make_vi(int pixel_type, int w, int h) {
	VideoInfo vi;
	memset(&vi, 0, sizeof(vi));
	vi.width = w; vi.height = h;
	vi.num_frames = 2;
	vi.pixel_type = pixel_type;
	return vi;
}

static FakeClip* make_clip(IScriptEnvironment2* env, int pixel_type, int w, int h) {
	FakeClip* c = new FakeClip(make_vi(pixel_type, w, h));  // leaked on purpose
	c->frame = env->NewVideoFrame(c->vi);
	c->frame2 = env->NewVideoFrame(c->vi);
	return c;
}

/* run ColorBalance on a child clip; returns the filtered clip (leaked on purpose) */
static const int DITHER_UNSET = INT_MIN;
static PClip run_filter(IScriptEnvironment2* env, IClip* child, double adj[9],
						bool keep_luma, bool clone_gimp, const char* matrix,
						const char* range = nullptr, int dither = DITHER_UNSET, bool out16 = false) {
	AVSValue argv[16];
	argv[0] = AVSValue(child);
	for (int i = 0; i < 9; i++) argv[1 + i] = AVSValue(adj[i]);
	argv[10] = AVSValue(keep_luma);
	argv[11] = AVSValue(clone_gimp ? "gimp" : "cinepaint"); // curve_mode string
	argv[12] = AVSValue(matrix);
	int argc = 13;
	if (range) { argv[13] = AVSValue(range); argc = 14; }
	if (dither != DITHER_UNSET) { argv[14] = AVSValue(dither); argc = 15; }
	if (out16) { argv[15] = AVSValue(true); argc = 16; }
	AVSValue out = env->Invoke("ColorBalance", AVSValue(argv, argc));
	CHECK(out.IsClip(), "ColorBalance returned a clip");
	return out.IsClip() ? out.AsClip() : PClip();
}

/* minimal call: only clip + 9 adjustments -> defaults (matrix="auto", range="auto") */
static PClip run_filter_defaults(IScriptEnvironment2* env, IClip* child, double adj[9]) {
	AVSValue argv[10];
	argv[0] = AVSValue(child);
	for (int i = 0; i < 9; i++) argv[1 + i] = AVSValue(adj[i]);
	AVSValue out = env->Invoke("ColorBalance", AVSValue(argv, 10));
	CHECK(out.IsClip(), "ColorBalance(defaults) returned a clip");
	return out.IsClip() ? out.AsClip() : PClip();
}

/* ---------------- plane/property helpers ---------------- */
static void set_yuv420(const PVideoFrame& f, const uint16_t* y, const uint16_t* u, const uint16_t* v, int w, int h) {
	uint16_t* py = (uint16_t*)f->GetWritePtr(PLANAR_Y); int pyh = f->GetPitch(PLANAR_Y) >> 1;
	uint16_t* pu = (uint16_t*)f->GetWritePtr(PLANAR_U);
	uint16_t* pv = (uint16_t*)f->GetWritePtr(PLANAR_V); int puh = f->GetPitch(PLANAR_U) >> 1;
	for (int r = 0; r < h; r++) memcpy(py + r * pyh, y + r * w, w * 2);
	for (int r = 0; r < h / 2; r++) { memcpy(pu + r * puh, u + r * (w / 2), (w / 2) * 2); memcpy(pv + r * puh, v + r * (w / 2), (w / 2) * 2); }
}
static void set_yuv422(const PVideoFrame& f, const uint16_t* y, const uint16_t* u, const uint16_t* v, int w, int h) {
	uint16_t* py = (uint16_t*)f->GetWritePtr(PLANAR_Y); int pyh = f->GetPitch(PLANAR_Y) >> 1;
	uint16_t* pu = (uint16_t*)f->GetWritePtr(PLANAR_U);
	uint16_t* pv = (uint16_t*)f->GetWritePtr(PLANAR_V); int puh = f->GetPitch(PLANAR_U) >> 1;
	for (int r = 0; r < h; r++) {
		memcpy(py + r * pyh, y + r * w, w * 2);
		memcpy(pu + r * puh, u + r * (w / 2), (w / 2) * 2);
		memcpy(pv + r * puh, v + r * (w / 2), (w / 2) * 2);
	}
}
static void set_yuv444(const PVideoFrame& f, const uint16_t* y, const uint16_t* u, const uint16_t* v, int w, int h) {
	uint16_t* py = (uint16_t*)f->GetWritePtr(PLANAR_Y); int pyh = f->GetPitch(PLANAR_Y) >> 1;
	uint16_t* pu = (uint16_t*)f->GetWritePtr(PLANAR_U);
	uint16_t* pv = (uint16_t*)f->GetWritePtr(PLANAR_V); int puh = f->GetPitch(PLANAR_U) >> 1;
	for (int r = 0; r < h; r++) {
		memcpy(py + r * pyh, y + r * w, w * 2);
		memcpy(pu + r * puh, u + r * w, w * 2);
		memcpy(pv + r * puh, v + r * w, w * 2);
	}
}
static void set_rgb48(const PVideoFrame& f, const uint16_t* r, const uint16_t* g, const uint16_t* b, const uint16_t* a, int w, int h) {
	uint16_t* pr = (uint16_t*)f->GetWritePtr(PLANAR_R);
	int ph = f->GetPitch(PLANAR_R) >> 1;
	uint16_t* pg = (uint16_t*)f->GetWritePtr(PLANAR_G);
	uint16_t* pb = (uint16_t*)f->GetWritePtr(PLANAR_B);
	for (int row = 0; row < h; row++) {
		memcpy(pr + row * ph, r + row * w, w * 2);
		memcpy(pg + row * ph, g + row * w, w * 2);
		memcpy(pb + row * ph, b + row * w, w * 2);
		if (a) { uint16_t* pa = (uint16_t*)f->GetWritePtr(PLANAR_A); memcpy(pa + row * ph, a + row * w, w * 2); }
	}
}

/* ---------------- 8-bit / packed helpers (step 4 wrapper tests) ---------------- */
static void write_plane8(PVideoFrame& f, int plane, const uint8_t* src, int w, int h) {
	uint8_t* p = (uint8_t*)f->GetWritePtr(plane);
	int ph = f->GetPitch(plane);
	for (int r = 0; r < h; ++r) memcpy(p + (size_t)r * ph, src + (size_t)r * w, w);
}
static void read_plane8(const PVideoFrame& f, int plane, uint8_t* dst, int w, int h) {
	const uint8_t* p = (const uint8_t*)f->GetReadPtr(plane);
	int ph = f->GetPitch(plane);
	for (int r = 0; r < h; ++r) memcpy(dst + (size_t)r * w, p + (size_t)r * ph, w);
}
static void write_packed8(PVideoFrame& f, const uint8_t* rows, int row_bytes, int h) {
	uint8_t* p = (uint8_t*)f->GetWritePtr(0);
	int ph = f->GetPitch(0);
	for (int r = 0; r < h; ++r) memcpy(p + (size_t)r * ph, rows + (size_t)r * row_bytes, row_bytes);
}
static void read_packed8(const PVideoFrame& f, uint8_t* dst, int row_bytes, int h) {
	const uint8_t* p = (const uint8_t*)f->GetReadPtr(0);
	int ph = f->GetPitch(0);
	for (int r = 0; r < h; ++r) memcpy(dst + (size_t)r * row_bytes, p + (size_t)r * ph, row_bytes);
}
static void write_packed16(PVideoFrame& f, const uint16_t* rows, int row_samples, int h) {
	uint16_t* p = (uint16_t*)f->GetWritePtr(0);
	int ph = f->GetPitch(0) >> 1;
	for (int r = 0; r < h; ++r) memcpy(p + (size_t)r * ph, rows + (size_t)r * row_samples, (size_t)row_samples * 2);
}
static void read_packed16(const PVideoFrame& f, uint16_t* dst, int row_samples, int h) {
	const uint16_t* p = (const uint16_t*)f->GetReadPtr(0);
	int ph = f->GetPitch(0) >> 1;
	for (int r = 0; r < h; ++r) memcpy(dst + (size_t)r * row_samples, p + (size_t)r * ph, (size_t)row_samples * 2);
}
static int max_diff_bytes(const uint8_t* a, const uint8_t* b, size_t n) {
	int mx = 0;
	for (size_t i = 0; i < n; ++i) { int d = (int)a[i] - (int)b[i]; if (d < 0) d = -d; if (d > mx) mx = d; }
	return mx;
}
static int max_diff_words(const uint16_t* a, const uint16_t* b, size_t n) {
	int mx = 0;
	for (size_t i = 0; i < n; ++i) { int d = (int)a[i] - (int)b[i]; if (d < 0) d = -d; if (d > mx) mx = d; }
	return mx;
}

static void set_prop_int(IScriptEnvironment2* env, PVideoFrame& f, const char* key, int64_t val) {
	AVSMap* map = env->getFramePropsRW(f);
	env->propSetInt(map, key, val, 0);
}
static bool get_prop_int(IScriptEnvironment2* env, const PVideoFrame& f, const char* key, int64_t& val) {
	const AVSMap* map = env->getFramePropsRO(f);
	if (!map) return false;
	int err = 0;
	int64_t v = env->propGetInt(map, key, 0, &err);
	if (err) return false;
	val = v;
	return true;
}

/* deterministic in-gamut test pattern: 3 luma bands, chroma within +/-2048 */
static void pattern(int w, int h, int* y, int* u, int* v) {
	for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) {
		y[r * w + c] = 16384 + ((c + r) % 3) * 16384;
		u[r * w + c] = 32768 - 2048 + ((c * 331 + r * 149) % 4096);
		v[r * w + c] = 32768 - 2048 + ((c * 719 + r * 271) % 4096);
	}
}

/* reference mirror of the plugin's ProcessYUV420 (exact integer match) */
static void ref_proc420(const uint16_t* sy, const uint16_t* su, const uint16_t* sv,
	uint16_t* dy, uint16_t* du, uint16_t* dv,
	int yp, int upp, int w, int h,
	double adj[9], bool like, bool keep, bool coring, int matrix) {
	static uint16_t rl[65536], gl[65536], bl[65536];
	ref_build_lut(adj, like, rl, gl, bl);
	const RefConv cv = ref_make_conv(matrix, coring);
	for (int r = 0; r < h / 2; r++) {
		for (int c = 0; c < w / 2; c++) {
			uint32_t us = 0, vs = 0;
			for (int k = 0; k < 4; k++) {
				int yy = sy[(r * 2 + (k >> 1)) * w + c * 2 + (k & 1)];
				int rr, gg, bb;
				ref_yuv_to_rgb(yy, su[r * (w / 2) + c], sv[r * (w / 2) + c], cv, rr, gg, bb);
				int rn = rl[rr], gn = gl[gg], bn = bl[bb];
				int yo, uo, vo;
				ref_rgb_to_yuv(rn, gn, bn, cv, yo, uo, vo);
				if (!keep) dy[(r * 2 + (k >> 1)) * yp + c * 2 + (k & 1)] = (uint16_t)yo;
				us += uo; vs += vo;
			}
			du[r * upp + c] = (uint16_t)((us + 2) >> 2);
			dv[r * upp + c] = (uint16_t)((vs + 2) >> 2);
		}
	}
}

/* ---------------- comparison helpers ---------------- */
static bool cmp_plane(PVideoFrame f, int plane, const uint16_t* ref, int w, int h, int tol, const char* name) {
	uint16_t* p = (uint16_t*)f->GetReadPtr(plane); int ph = f->GetPitch(plane) >> 1;
	for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) {
		int d = (int)p[r * ph + c] - ref[r * w + c]; if (d < 0) d = -d;
		if (d > tol) { printf("FAIL: %s at (%d,%d): got %d want %d (tol %d)\n", name, c, r, (int)p[r * ph + c], ref[r * w + c], tol); return false; }
	}
	return true;
}
static bool eq_plane(PVideoFrame a, PVideoFrame b, int plane, int w, int h) {
	const uint16_t* pa = (const uint16_t*)a->GetReadPtr(plane); int pah = a->GetPitch(plane) >> 1;
	const uint16_t* pb = (const uint16_t*)b->GetReadPtr(plane); int pbh = b->GetPitch(plane) >> 1;
	for (int r = 0; r < h; r++) for (int c = 0; c < w; c++)
		if (pa[r * pah + c] != pb[r * pbh + c]) return false;
	return true;
}
/* compare all three planes of a 4:4:4 frame */
static bool eq_yuv444(PVideoFrame a, PVideoFrame b, int w, int h) {
	return eq_plane(a, b, PLANAR_Y, w, h) && eq_plane(a, b, PLANAR_U, w, h) && eq_plane(a, b, PLANAR_V, w, h);
}
static int max_abs_diff(PVideoFrame f, int plane, const uint16_t* ref, int w, int h) {
	const uint16_t* p = (const uint16_t*)f->GetReadPtr(plane); int ph = f->GetPitch(plane) >> 1;
	int mx = 0;
	for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) {
		int d = (int)p[r * ph + c] - ref[r * w + c]; if (d < 0) d = -d;
		if (d > mx) mx = d;
	}
	return mx;
}

typedef const char* (*Init3Fn)(IScriptEnvironment*, const AVS_Linkage* const);

static int real_main(int argc, char** argv) {
	setvbuf(stdout, NULL, _IONBF, 0);
	const char* dll = argc > 1 ? argv[1] : "ColorBalance_x64.dll";
	// probe interface versions downward: header may be newer than the installed core
	IScriptEnvironment2* env = NULL;
	for (int v = AVISYNTH_INTERFACE_VERSION; v >= 8 && !env; v--) env = CreateScriptEnvironment2(v);
	if (!env) { printf("FAIL: CreateScriptEnvironment2(v>=8) returned NULL\n"); return 1; }
	HMODULE h = LoadLibraryA(dll);
	if (!h) { printf("FAIL: LoadLibrary(%s)\n", dll); return 1; }
	// core exports its linkage vector as a C++-mangled data symbol (in avisynth.dll)
	HMODULE havs = GetModuleHandleA("avisynth.dll");
	if (!havs) havs = LoadLibraryA("avisynth.dll");
	const AVS_Linkage* const* pvec = (const AVS_Linkage* const*)
		GetProcAddress(havs, "?AVS_linkage@@3QEBUAVS_Linkage@@EB");
	CHECK(pvec != NULL, "core AVS_linkage export found");
	if (pvec) AVS_linkage = *pvec;
	CHECK(AVS_linkage != NULL, "core AVS_linkage non-null");
	Init3Fn init3 = (Init3Fn)(void*)GetProcAddress(h, "AvisynthPluginInit3");
	if (!init3) { printf("FAIL: AvisynthPluginInit3 not exported\n"); return 1; }
	const char* msg = init3(env, AVS_linkage);
	CHECK(msg != NULL, "Init3 returned a message");

	const int W = 16, H = 16;
	static int py[H * W], pu[H * W], pv[H * W];
	pattern(W, H, py, pu, pv);
	static uint16_t uy[H * W], uu[H * W], uv[H * W];
	for (int i = 0; i < H * W; i++) { uy[i] = (uint16_t)py[i]; uu[i] = (uint16_t)pu[i]; uv[i] = (uint16_t)pv[i]; }

	double zero[9] = { 0 };
	double red[9] = { 100, 0, 0, 0, 0, 0, 0, 0, 0 };   // shadows: +red
	double mid[9] = { 0, 0, 0, 0, 50, 0, 0, 0, 0 };   // midtones: +green

	/* T1/T2: step 4 wrapper - 8-bit YV12 is accepted, scaled up, processed, scaled back */
	{
		FakeClip* c8 = make_clip(env, VideoInfo::CS_YV12, W, H);
		static uint8_t y8[H * W], u8[(H / 2) * (W / 2)], v8[(H / 2) * (W / 2)];
		// In-gamut data: mid luma + near-neutral chroma, so the identity round
		// trip is not dominated by out-of-gamut clamping.
		for (int i = 0; i < H * W; ++i) y8[i] = (uint8_t)(40 + (i * 37) % 176);
		for (int i = 0; i < (H / 2) * (W / 2); ++i) {
			u8[i] = (uint8_t)(126 + (i * 13) % 5);
			v8[i] = (uint8_t)(126 + (i * 29) % 5);
		}
		write_plane8(c8->frame, PLANAR_Y, y8, W, H);
		write_plane8(c8->frame, PLANAR_U, u8, W / 2, H / 2);
		write_plane8(c8->frame, PLANAR_V, v8, W / 2, H / 2);

		PClip f = run_filter(env, c8, zero, false, true, "601");
		const VideoInfo ovi = f->GetVideoInfo();
		CHECK(ovi.BitsPerComponent() == 8, "8-bit YV12 output stays 8-bit");
		CHECK(ovi.pixel_type == VideoInfo::CS_YV12, "8-bit YV12 output stays YV12");

		static uint8_t oy[H * W], ou[(H / 2) * (W / 2)], ov[(H / 2) * (W / 2)];
		PVideoFrame o = f->GetFrame(0, env);
		read_plane8(o, PLANAR_Y, oy, W, H);
		read_plane8(o, PLANAR_U, ou, W / 2, H / 2);
		read_plane8(o, PLANAR_V, ov, W / 2, H / 2);
		int ey = max_diff_bytes(oy, y8, H * W), eu = max_diff_bytes(ou, u8, (size_t)(H / 2) * (W / 2)),
			ev = max_diff_bytes(ov, v8, (size_t)(H / 2) * (W / 2));
		if (ey > 2 || eu > 2 || ev > 2) printf("  YV12 identity round-trip max diff Y=%d U=%d V=%d\n", ey, eu, ev);
		CHECK(ey <= 2 && eu <= 2 && ev <= 2, "8-bit YV12 identity round-trip within 2 LSB");

		// A real adjustment must change the 8-bit output.
		PClip f2 = run_filter(env, c8, red, false, true, "601");
		PVideoFrame o2 = f2->GetFrame(0, env);
		static uint8_t oy2[H * W];
		read_plane8(o2, PLANAR_Y, oy2, W, H);
		CHECK(max_diff_bytes(oy2, y8, H * W) > 0, "8-bit YV12 red push changes output");
	}
	/* T2b: still rejected - grayscale, YUVA, 32-bit float */
	{
		const int bad_types[] = {
			VideoInfo::CS_Y16, VideoInfo::CS_Y8, VideoInfo::CS_YUVA420P16,
			VideoInfo::CS_YUVA422P16, VideoInfo::CS_YUVA444P16,
			VideoInfo::CS_RGBPS, VideoInfo::CS_YUV444PS
		};
		for (size_t i = 0; i < sizeof(bad_types) / sizeof(bad_types[0]); ++i) {
			FakeClip* cb = make_clip(env, bad_types[i], W, H);
			bool threw = false;
			try { run_filter(env, cb, zero, true, true, "601"); } catch (...) { threw = true; }
			if (!threw) printf("  type 0x%x was not rejected\n", bad_types[i]);
			CHECK(threw, "unsupported pixel type rejected (grayscale/YUVA/float)");
		}
	}

	/* T3: RGB48 identity = exact copy; RGBA alpha copied; frame props copied */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_RGBP16, W, H);
		static uint16_t rr[H * W], gg[H * W], bb[H * W], aa[H * W];
		for (int i = 0; i < H * W; i++) { rr[i] = (uint16_t)((i * 7919) & 0xFFFF); gg[i] = (uint16_t)((i * 104729) & 0xFFFF); bb[i] = (uint16_t)((i * 15485863) & 0xFFFF); aa[i] = 0xBEEF; }
		set_rgb48(c->frame, rr, gg, bb, NULL, W, H);
		set_prop_int(env, c->frame, "_TestTag", 4711);
		PClip f = run_filter(env, c, zero, true, true, "601");
		PVideoFrame o = f->GetFrame(0, env);
		CHECK(cmp_plane(o, PLANAR_R, rr, W, H, 0, "RGB48 identity R"), "RGB48 identity R exact");
		CHECK(cmp_plane(o, PLANAR_G, gg, W, H, 0, "RGB48 identity G"), "RGB48 identity G exact");
		CHECK(cmp_plane(o, PLANAR_B, bb, W, H, 0, "RGB48 identity B"), "RGB48 identity B exact");
		int64_t tv = 0;
		CHECK(get_prop_int(env, o, "_TestTag", tv) && tv == 4711, "RGB output preserves frame properties");

		FakeClip* ca = make_clip(env, VideoInfo::CS_RGBAP16, W, H);
		set_rgb48(ca->frame, rr, gg, bb, aa, W, H);
		PClip fa = run_filter(env, ca, zero, true, true, "601");
		PVideoFrame oa = fa->GetFrame(0, env);
		CHECK(cmp_plane(oa, PLANAR_A, aa, W, H, 0, "RGBA alpha copy"), "planar RGBA alpha plane copied exactly");
	}

	/* T4: RGB48 red push matches reference LUT exactly (keep_luma=false; the
	   keep_luma=true lightness preservation is tested in T19) */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_RGBP16, W, H);
		static uint16_t rr[H * W], gg[H * W], bb[H * W];
		for (int i = 0; i < H * W; i++) { rr[i] = (uint16_t)((i * 7919) & 0xFFFF); gg[i] = (uint16_t)((i * 104729) & 0xFFFF); bb[i] = (uint16_t)((i * 15485863) & 0xFFFF); }
		set_rgb48(c->frame, rr, gg, bb, NULL, W, H);
		PClip f = run_filter(env, c, red, false, true, "601");
		PVideoFrame o = f->GetFrame(0, env);
		static uint16_t rl[65536], gl[65536], bl[65536];
		ref_build_lut(red, true, rl, gl, bl);
		static uint16_t er[H * W], eg[H * W], eb[H * W];
		for (int i = 0; i < H * W; i++) { er[i] = rl[rr[i]]; eg[i] = gl[gg[i]]; eb[i] = bl[bb[i]]; }
		CHECK(cmp_plane(o, PLANAR_R, er, W, H, 0, "RGB48 red push R"), "RGB48 red push R exact vs ref LUT");
		CHECK(cmp_plane(o, PLANAR_G, eg, W, H, 0, "RGB48 red push G"), "RGB48 red push G exact vs ref LUT");
		CHECK(cmp_plane(o, PLANAR_B, eb, W, H, 0, "RGB48 red push B"), "RGB48 red push B exact vs ref LUT");
	}

	/* T5/T6: YUV420P16 identity + keep_luma (tight 16-bit round-trip tolerance) */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV420P16, W, H);
		set_yuv420(c->frame, uy, uu, uv, W, H);
		PClip f1 = run_filter(env, c, zero, true, true, "601");   // keep_luma
		PVideoFrame o1 = f1->GetFrame(0, env);
		CHECK(cmp_plane(o1, PLANAR_Y, uy, W, H, 0, "YUV420 keep_luma Y"), "keep_luma: Y plane untouched (exact)");
		CHECK(cmp_plane(o1, PLANAR_U, uu, W / 2, H / 2, 2, "YUV420 keep_luma U"), "keep_luma: U within tol 2");
		CHECK(cmp_plane(o1, PLANAR_V, uv, W / 2, H / 2, 2, "YUV420 keep_luma V"), "keep_luma: V within tol 2");

		PClip f2 = run_filter(env, c, zero, false, true, "601");  // full re-encode
		PVideoFrame o2 = f2->GetFrame(0, env);
		CHECK(cmp_plane(o2, PLANAR_Y, uy, W, H, 2, "YUV420 identity Y"), "identity: Y within tol 2");
		CHECK(cmp_plane(o2, PLANAR_U, uu, W / 2, H / 2, 2, "YUV420 identity U"), "identity: U within tol 2");
		CHECK(cmp_plane(o2, PLANAR_V, uv, W / 2, H / 2, 2, "YUV420 identity V"), "identity: V within tol 2");
	}

	/* T7: YUV420P16 red push = exact reference match */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV420P16, W, H);
		set_yuv420(c->frame, uy, uu, uv, W, H);
		PClip f = run_filter(env, c, red, false, true, "601");
		PVideoFrame o = f->GetFrame(0, env);
		static uint16_t dy[H * W], du2[(H / 2) * (W / 2)], dv2[(H / 2) * (W / 2)];
		ref_proc420(uy, uu, uv, dy, du2, dv2, W, W / 2, W, H, red, true, false, true, 0);
		CHECK(cmp_plane(o, PLANAR_Y, dy, W, H, 0, "YUV420 red push Y"), "red push: Y exact vs ref");
		CHECK(cmp_plane(o, PLANAR_U, du2, W / 2, H / 2, 0, "YUV420 red push U"), "red push: U exact vs ref");
		CHECK(cmp_plane(o, PLANAR_V, dv2, W / 2, H / 2, 0, "YUV420 red push V"), "red push: V exact vs ref");
	}

	/* T8: curve_mode per-instance isolation */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV420P16, W, H);
		set_yuv420(c->frame, uy, uu, uv, W, H);
		double adj[9] = { 100, 0, 0, 0, 0, 0, 0, 0, 0 };
		PClip fa = run_filter(env, c, adj, false, true, "601");
		PClip fb = run_filter(env, c, adj, false, false, "601");
		PClip fa2 = run_filter(env, c, adj, false, true, "601");
		PVideoFrame oa = fa->GetFrame(0, env), ob = fb->GetFrame(0, env), oa2 = fa2->GetFrame(0, env);
		CHECK(!eq_plane(oa, ob, PLANAR_Y, W, H), "curve_mode gimp vs cinepaint produce different output");
		CHECK(eq_plane(oa, oa2, PLANAR_Y, W, H), "curve_mode=\"gimp\" output stable across instances");
	}

	/* T9/T10: range and matrix change the result */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV420P16, W, H);
		set_yuv420(c->frame, uy, uu, uv, W, H);
		PClip f1 = run_filter(env, c, red, false, true, "601", "limited");
		PClip f2 = run_filter(env, c, red, false, true, "601", "full");
		PClip f3 = run_filter(env, c, red, false, true, "709");
		PVideoFrame o1 = f1->GetFrame(0, env), o2 = f2->GetFrame(0, env), o3 = f3->GetFrame(0, env);
		CHECK(!eq_plane(o1, o2, PLANAR_Y, W, H), "range=limited vs full produce different output");
		CHECK(!eq_plane(o1, o3, PLANAR_Y, W, H), "matrix 601 vs 709 produce different output");
	}

	/* T11/T12: YUV422P16 and YUV444P16 identity + keep_luma (tol 2) */
	{
		FakeClip* c422 = make_clip(env, VideoInfo::CS_YUV422P16, W, H);
		set_yuv422(c422->frame, uy, uu, uv, W, H);
		PClip f = run_filter(env, c422, zero, false, true, "601");
		PVideoFrame o = f->GetFrame(0, env);
		CHECK(cmp_plane(o, PLANAR_Y, uy, W, H, 2, "YUV422 identity Y"), "YUV422 identity: Y within tol 2");
		CHECK(cmp_plane(o, PLANAR_U, uu, W / 2, H, 2, "YUV422 identity U"), "YUV422 identity: U within tol 2");
		CHECK(cmp_plane(o, PLANAR_V, uv, W / 2, H, 2, "YUV422 identity V"), "YUV422 identity: V within tol 2");
		PClip fk = run_filter(env, c422, zero, true, true, "601");
		PVideoFrame ok = fk->GetFrame(0, env);
		CHECK(cmp_plane(ok, PLANAR_Y, uy, W, H, 0, "YUV422 keep_luma Y"), "YUV422 keep_luma: Y exact");

		FakeClip* c444 = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
		set_yuv444(c444->frame, uy, uu, uv, W, H);
		PClip f2 = run_filter(env, c444, zero, false, true, "601");
		PVideoFrame o2 = f2->GetFrame(0, env);
		CHECK(cmp_plane(o2, PLANAR_Y, uy, W, H, 2, "YUV444 identity Y"), "YUV444 identity: Y within tol 2");
		CHECK(cmp_plane(o2, PLANAR_U, uu, W, H, 2, "YUV444 identity U"), "YUV444 identity: U within tol 2");
		CHECK(cmp_plane(o2, PLANAR_V, uv, W, H, 2, "YUV444 identity V"), "YUV444 identity: V within tol 2");
		PClip f3 = run_filter(env, c444, zero, true, true, "601");
		PVideoFrame o3 = f3->GetFrame(0, env);
		CHECK(cmp_plane(o3, PLANAR_Y, uy, W, H, 0, "YUV444 keep_luma Y"), "YUV444 keep_luma: Y exact");
	}

	/* T13: full 16-bit luma precision (all 65536 values, full-range neutral gray) */
	{
		const int PW = 256, PH = 256;
		std::vector<uint16_t> yy(PW * PH), uuc(PW * PH, 32768), vvc(PW * PH, 32768);
		for (int i = 0; i < PW * PH; ++i) yy[i] = (uint16_t)i;
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV444P16, PW, PH);
		set_yuv444(c->frame, yy.data(), uuc.data(), vvc.data(), PW, PH);
		PClip f = run_filter(env, c, zero, false, true, "709", "full"); // full range
		PVideoFrame o = f->GetFrame(0, env);
		int ey = max_abs_diff(o, PLANAR_Y, yy.data(), PW, PH);
		int eu = max_abs_diff(o, PLANAR_U, uuc.data(), PW, PH);
		int ev = max_abs_diff(o, PLANAR_V, vvc.data(), PW, PH);
		if (ey > 1 || eu > 1 || ev > 1) printf("  precision sweep max errors Y=%d U=%d V=%d\n", ey, eu, ev);
		CHECK(ey <= 1 && eu <= 1 && ev <= 1, "all 65536 luma codes round-trip (<=1 LSB, no 8-bit truncation)");
	}

	/* T13b: all matrix/range combinations round-trip the 444 pattern within 2 LSB */
	{
		for (int matrix = 0; matrix < 3; ++matrix) {
			for (int ci = 0; ci < 2; ++ci) {
				const char* rng = ci ? "limited" : "full";
				const char* name[3] = { "601", "709", "2020" };
				FakeClip* c = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
				set_yuv444(c->frame, uy, uu, uv, W, H);
				PClip f = run_filter(env, c, zero, false, true, name[matrix], rng);
				PVideoFrame o = f->GetFrame(0, env);
				CHECK(cmp_plane(o, PLANAR_Y, uy, W, H, 2, "identity Y all matrices"), "identity Y within tol 2");
				CHECK(cmp_plane(o, PLANAR_U, uu, W, H, 2, "identity U all matrices"), "identity U within tol 2");
				CHECK(cmp_plane(o, PLANAR_V, uv, W, H, 2, "identity V all matrices"), "identity V within tol 2");
			}
		}
	}

	/* T14: parameterized BT.2020 + case-insensitive aliases + invalid rejection */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
		set_yuv444(c->frame, uy, uu, uv, W, H);
		PClip f601 = run_filter(env, c, mid, false, true, "601");
		PClip f709 = run_filter(env, c, mid, false, true, "709");
		PClip f2020 = run_filter(env, c, mid, false, true, "2020");
		PVideoFrame o601 = f601->GetFrame(0, env), o709 = f709->GetFrame(0, env), o2020 = f2020->GetFrame(0, env);
		CHECK(!eq_plane(o709, o2020, PLANAR_Y, W, H), "matrix 709 vs 2020nc produce different output");
		CHECK(!eq_plane(o601, o2020, PLANAR_Y, W, H), "matrix 601 vs 2020nc produce different output");

		PClip fRec709 = run_filter(env, c, mid, false, true, "Rec709");
		PVideoFrame oRec709 = fRec709->GetFrame(0, env);
		CHECK(eq_yuv444(oRec709, o709, W, H), "matrix alias Rec709 == 709");
		PClip fBT709 = run_filter(env, c, mid, false, true, "bt.709");
		CHECK(eq_yuv444(fBT709->GetFrame(0, env), o709, W, H), "matrix alias bt.709 == 709");
		PClip fBT2020nc = run_filter(env, c, mid, false, true, "BT.2020nc");
		CHECK(eq_yuv444(fBT2020nc->GetFrame(0, env), o2020, W, H), "matrix alias BT.2020nc == 2020");
		PClip f2020nc = run_filter(env, c, mid, false, true, "2020nc");
		CHECK(eq_yuv444(f2020nc->GetFrame(0, env), o2020, W, H), "matrix alias 2020nc == 2020");
		PClip fBT601 = run_filter(env, c, mid, false, true, "BT.601");
		CHECK(eq_yuv444(fBT601->GetFrame(0, env), o601, W, H), "matrix alias BT.601 == 601");

		// 2020 identity round-trip within 2 LSB
		PClip f2020id = run_filter(env, c, zero, false, true, "2020");
		PVideoFrame oid = f2020id->GetFrame(0, env);
		CHECK(cmp_plane(oid, PLANAR_Y, uy, W, H, 2, "BT.2020 identity Y"), "BT.2020 identity Y within tol 2");
		CHECK(cmp_plane(oid, PLANAR_U, uu, W, H, 2, "BT.2020 identity U"), "BT.2020 identity U within tol 2");
		CHECK(cmp_plane(oid, PLANAR_V, uv, W, H, 2, "BT.2020 identity V"), "BT.2020 identity V within tol 2");

		const char* bad_matrix[] = { "bogus", "7", "7whatever", "", "2020cl", "240m" };
		for (size_t i = 0; i < sizeof(bad_matrix) / sizeof(bad_matrix[0]); ++i) {
			bool threw = false;
			try { run_filter(env, c, zero, false, true, bad_matrix[i]); } catch (...) { threw = true; }
			if (!threw) printf("  matrix string \"%s\" was not rejected\n", bad_matrix[i]);
			CHECK(threw, "invalid matrix string rejected");
		}
		bool threwRange = false;
		try { run_filter(env, c, zero, false, true, "601", "nonsense"); } catch (...) { threwRange = true; }
		CHECK(threwRange, "invalid range string rejected");

		// curve_mode: invalid values rejected, case-insensitive "GIMP" accepted
		{
			AVSValue argv[12];
			argv[0] = AVSValue(c);
			for (int i = 0; i < 9; i++) argv[1 + i] = AVSValue(0.0);
			argv[10] = AVSValue(true);
			argv[11] = AVSValue("photoshop");
			bool threwCurve = false;
			try { AVSValue o = env->Invoke("ColorBalance", AVSValue(argv, 12)); (void)o; } catch (...) { threwCurve = true; }
			CHECK(threwCurve, "invalid curve_mode string rejected");

			argv[11] = AVSValue("GIMP");
			bool okUp = true;
			try {
				AVSValue o = env->Invoke("ColorBalance", AVSValue(argv, 12));
				CHECK(o.IsClip(), "curve_mode=\"GIMP\" returned a clip");
				if (o.IsClip()) o.AsClip()->GetFrame(0, env);
			} catch (...) { okUp = false; }
			CHECK(okUp, "curve_mode is case-insensitive");
		}
	}

	/* T15: auto matrix/range from frame properties + copyFrameProps */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
		set_yuv444(c->frame, uy, uu, uv, W, H);
		set_prop_int(env, c->frame, "_Matrix", 9);
		set_prop_int(env, c->frame, "_ColorRange", 0);
		set_prop_int(env, c->frame, "_TestTag", 4242);

		PClip fauto = run_filter(env, c, mid, false, true, "auto", "auto");
		PVideoFrame oauto = fauto->GetFrame(0, env);
		PClip fexp = run_filter(env, c, mid, false, true, "2020", "full");
		PVideoFrame oexp = fexp->GetFrame(0, env);
		CHECK(eq_yuv444(oauto, oexp, W, H), "auto(_Matrix=9,_ColorRange=0) == explicit 2020/full");

		int64_t pv = 0;
		CHECK(get_prop_int(env, oauto, "_Matrix", pv) && pv == 9, "output frame preserves _Matrix");
		CHECK(get_prop_int(env, oauto, "_ColorRange", pv) && pv == 0, "output frame preserves _ColorRange");
		CHECK(get_prop_int(env, oauto, "_TestTag", pv) && pv == 4242, "output frame preserves custom property");

		// Per-frame metadata: frame 0 -> 2020/full, frame 1 -> 709/limited.
		{
			FakeClip* cd = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
			static uint16_t dy2[H * W], du2[H * W], dv2[H * W];
			for (int i = 0; i < H * W; ++i) {
				dy2[i] = (uint16_t)(uy[i] ^ 0x0F0F);
				du2[i] = (uint16_t)(uu[i] ^ 0x00FF);
				dv2[i] = (uint16_t)(uv[i] ^ 0x00FF);
			}
			set_yuv444(cd->frame, uy, uu, uv, W, H);
			set_yuv444(cd->frame2, dy2, du2, dv2, W, H);
			set_prop_int(env, cd->frame, "_Matrix", 9);
			set_prop_int(env, cd->frame, "_ColorRange", 0);
			set_prop_int(env, cd->frame2, "_Matrix", 1);
			set_prop_int(env, cd->frame2, "_ColorRange", 1);
			PClip fd = run_filter(env, cd, mid, false, true, "auto", "auto");
			PClip fe0 = run_filter(env, cd, mid, false, true, "2020", "full");
			PClip fe1 = run_filter(env, cd, mid, false, true, "709");
			PVideoFrame od1 = fd->GetFrame(1, env), od0 = fd->GetFrame(0, env);
			PVideoFrame oe1 = fe1->GetFrame(1, env), oe0 = fe0->GetFrame(0, env);
			CHECK(eq_yuv444(od1, oe1, W, H), "auto frame 1 reads frame-1 properties");
			CHECK(eq_yuv444(od0, oe0, W, H), "auto frame 0 reads frame-0 properties");
		}

		// Independent fresh filter/source instances per case: the AviSynth core
		// may cache frames, and frame properties are normally immutable per frame.
		const int auto_matrix[] = { 9, 1, 5, 6 };
		const int auto_range[] = { 0, 1, 1, 0 };
		const char* auto_expected[] = { "2020", "709", "601", "601" };
		const char* auto_range_name[] = { "full", "limited", "limited", "full" };
		for (int k = 0; k < 4; ++k) {
			FakeClip* ca = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
			set_yuv444(ca->frame, uy, uu, uv, W, H);
			set_prop_int(env, ca->frame, "_Matrix", auto_matrix[k]);
			set_prop_int(env, ca->frame, "_ColorRange", auto_range[k]);
			PClip fa = run_filter(env, ca, mid, false, true, "auto", "auto");
			PClip fe = run_filter(env, ca, mid, false, true, auto_expected[k], auto_range_name[k]);
			CHECK(eq_yuv444(fa->GetFrame(0, env), fe->GetFrame(0, env), W, H), "auto _Matrix/_ColorRange == explicit matrix/range");
		}

		// _Matrix=2 (unspecified, common with ffms2/LSMASH) falls back to the
		// fixed BT.709 default instead of throwing; other unsupported values
		// are still rejected.
		{
			FakeClip* cb = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
			set_yuv444(cb->frame, uy, uu, uv, W, H);
			set_prop_int(env, cb->frame, "_Matrix", 2);
			PClip fa2 = run_filter(env, cb, mid, false, true, "auto", "auto");
			PClip fe2 = run_filter(env, cb, mid, false, true, "709");
			CHECK(eq_yuv444(fa2->GetFrame(0, env), fe2->GetFrame(0, env), W, H),
				  "auto _Matrix=2 falls back to 709");
		}
		{
			const int hh = 720, ww = 4;
			std::vector<uint16_t> yy(ww * hh), uuc(ww * hh), vvc(ww * hh);
			for (int i = 0; i < ww * hh; ++i) {
				yy[i] = (uint16_t)(10000 + (i * 37) % 30000);
				uuc[i] = (uint16_t)(31000 + (i * 13) % 2000);
				vvc[i] = (uint16_t)(32000 + (i * 17) % 2000);
			}
			FakeClip* cb = make_clip(env, VideoInfo::CS_YUV444P16, ww, hh);
			set_yuv444(cb->frame, yy.data(), uuc.data(), vvc.data(), ww, hh);
			set_prop_int(env, cb->frame, "_Matrix", 2);
			PClip fa2 = run_filter(env, cb, mid, false, true, "auto", "auto");
			PClip fe2 = run_filter(env, cb, mid, false, true, "709");
			CHECK(eq_yuv444(fa2->GetFrame(0, env), fe2->GetFrame(0, env), ww, hh),
				  "auto _Matrix=2 falls back to 709 (any height)");
		}
		{
			FakeClip* cb = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
			set_yuv444(cb->frame, uy, uu, uv, W, H);
			set_prop_int(env, cb->frame, "_Matrix", 3);
			PClip fb = run_filter(env, cb, mid, false, true, "auto", "auto");
			bool threwM = false;
			try { PVideoFrame o = fb->GetFrame(0, env); (void)o; } catch (...) { threwM = true; }
			CHECK(threwM, "auto matrix rejects unsupported _Matrix value");
		}
		{
			FakeClip* cb = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
			set_yuv444(cb->frame, uy, uu, uv, W, H);
			set_prop_int(env, cb->frame, "_Matrix", 9);
			set_prop_int(env, cb->frame, "_ColorRange", 2);
			PClip fb = run_filter(env, cb, mid, false, true, "auto", "auto");
			bool threwR = false;
			try { PVideoFrame o = fb->GetFrame(0, env); (void)o; } catch (...) { threwR = true; }
			CHECK(threwR, "auto range rejects unsupported _ColorRange value");
		}
	}

	/* T16: auto fallbacks (fixed BT.709 default, limited range default, defaults omitting args) */
	{
		// no _Matrix property -> BT.709 regardless of height
		const int heights[2] = { 720, 719 };
		for (int k = 0; k < 2; ++k) {
			const int hh = heights[k], ww = 2;
			std::vector<uint16_t> yy(ww * hh), uuc(ww * hh), vvc(ww * hh);
			for (int i = 0; i < ww * hh; ++i) {
				yy[i] = (uint16_t)(10000 + (i * 37) % 30000);
				uuc[i] = (uint16_t)(31000 + (i * 13) % 2000);
				vvc[i] = (uint16_t)(32000 + (i * 17) % 2000);
			}
			FakeClip* c = make_clip(env, VideoInfo::CS_YUV444P16, ww, hh);
			set_yuv444(c->frame, yy.data(), uuc.data(), vvc.data(), ww, hh);
			PClip fauto = run_filter(env, c, mid, false, true, "auto");
			PVideoFrame oa = fauto->GetFrame(0, env);
			PClip fx = run_filter(env, c, mid, false, true, "709");
			PVideoFrame ox = fx->GetFrame(0, env);
			CHECK(eq_yuv444(oa, ox, ww, hh), "auto fallback without _Matrix -> 709");
		}

		// No props + range="auto" falls back to limited (the legacy default).
		FakeClip* c = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
		set_yuv444(c->frame, uy, uu, uv, W, H);
		PClip fa = run_filter(env, c, mid, false, true, "601", "auto");
		PClip fe = run_filter(env, c, mid, false, true, "601", "limited");
		CHECK(eq_yuv444(fa->GetFrame(0, env), fe->GetFrame(0, env), W, H), "range=auto fallback without _ColorRange -> limited");

		// Omitted optional args default to matrix="auto", range="auto".
		set_prop_int(env, c->frame, "_Matrix", 9);
		set_prop_int(env, c->frame, "_ColorRange", 0);
		PClip fd = run_filter_defaults(env, c, mid);
		PVideoFrame od = fd->GetFrame(0, env);
		PClip fx = run_filter(env, c, mid, true, true, "2020", "full");
		PVideoFrame ox = fx->GetFrame(0, env);
		CHECK(eq_yuv444(od, ox, W, H), "omitted matrix/range defaults read props (auto)");
	}

	/* T17: explicit parameters override metadata; aliases; all-omitted defaults */
	{
		FakeClip* cProp = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
		set_yuv444(cProp->frame, uy, uu, uv, W, H);
		set_prop_int(env, cProp->frame, "_Matrix", 9);
		set_prop_int(env, cProp->frame, "_ColorRange", 1);

		FakeClip* cPlain = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
		set_yuv444(cPlain->frame, uy, uu, uv, W, H);

		// Explicit matrix wins over _Matrix=9.
		PClip fA = run_filter(env, cProp, mid, false, true, "601");
		PClip fB = run_filter(env, cPlain, mid, false, true, "601");
		CHECK(eq_yuv444(fA->GetFrame(0, env), fB->GetFrame(0, env), W, H),
			  "explicit matrix ignores _Matrix property");

		// Explicit range wins over _ColorRange.
		PClip fFullProp = run_filter(env, cProp, mid, false, true, "601", "full");
		PClip fFullPlain = run_filter(env, cPlain, mid, false, true, "601", "full");
		CHECK(eq_yuv444(fFullProp->GetFrame(0, env), fFullPlain->GetFrame(0, env), W, H),
			  "explicit range=full overrides _ColorRange=1");

		PClip fLimProp = run_filter(env, cProp, mid, false, true, "601", "limited");
		PClip fLimPlain = run_filter(env, cPlain, mid, false, true, "601", "limited");
		CHECK(eq_yuv444(fLimProp->GetFrame(0, env), fLimPlain->GetFrame(0, env), W, H),
			  "explicit range=limited overrides _ColorRange=1");

		// Range and matrix aliases / punctuation tolerance.
		PClip fTv = run_filter(env, cPlain, mid, false, true, "601", "TV");
		CHECK(eq_yuv444(fTv->GetFrame(0, env), fLimPlain->GetFrame(0, env), W, H),
			  "range alias TV == limited");
		PClip fPc = run_filter(env, cPlain, mid, false, true, "601", "PC");
		CHECK(eq_yuv444(fPc->GetFrame(0, env), fFullPlain->GetFrame(0, env), W, H),
			  "range alias PC == full");
		PClip f2020a = run_filter(env, cPlain, mid, false, true, "BT-2020nc");
		PClip f2020b = run_filter(env, cPlain, mid, false, true, "2020");
		CHECK(eq_yuv444(f2020a->GetFrame(0, env), f2020b->GetFrame(0, env), W, H),
			  "matrix alias BT-2020nc == 2020");

		// All optional args omitted, no properties: BT.709 fallback, range auto -> limited.
		FakeClip* cDef = make_clip(env, VideoInfo::CS_YUV444P16, W, H);
		set_yuv444(cDef->frame, uy, uu, uv, W, H);
		PClip fd = run_filter_defaults(env, cDef, mid);
		PClip fe = run_filter(env, cDef, mid, true, true, "709");
		CHECK(eq_yuv444(fd->GetFrame(0, env), fe->GetFrame(0, env), W, H),
			  "all-omitted defaults without props == 709/limited");
	}

	/* T18: step 4 wrapper - bit depth, packing and props survive the round trip */
	{
		// 8-bit packed YUY2
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YUY2, W, H);
			static uint8_t rows[H * W * 2];
			memset(rows, 0, sizeof(rows));
			for (int r = 0; r < H; ++r) for (int x = 0; x < W; x += 2) {
				uint8_t* p = rows + r * W * 2 + x * 2;  // [Y0][U][Y1][V]
				p[0] = (uint8_t)(16 + (r * W + x) % 220);
				p[1] = 128;
				p[2] = (uint8_t)(16 + (r * W + x + 1) % 220);
				p[3] = 128;
			}
			write_packed8(c->frame, rows, W * 2, H);
			PClip f = run_filter(env, c, zero, false, true, "601");
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 8, "YUY2 output stays 8-bit");
			CHECK(ovi.pixel_type == VideoInfo::CS_YUY2, "YUY2 output stays packed YUY2");
			static uint8_t out[H * W * 2];
			read_packed8(f->GetFrame(0, env), out, W * 2, H);
			int d = max_diff_bytes(out, rows, sizeof(rows));
			if (d > 2) printf("  YUY2 round-trip max diff %d\n", d);
			CHECK(d <= 2, "8-bit YUY2 identity round-trip within 2 LSB");
		}

		// 8-bit packed RGB24 / RGB32 (alpha preserved)
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_BGR24, W, H);
			static uint8_t rows[H * W * 3];
			for (int i = 0, n = 0; i < H * W; ++i) {
				rows[n++] = (uint8_t)(i * 31); rows[n++] = (uint8_t)(i * 57); rows[n++] = (uint8_t)(i * 91);
			}
			write_packed8(c->frame, rows, W * 3, H);
			PClip f = run_filter(env, c, zero, false, true, "601");
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 8 && ovi.pixel_type == VideoInfo::CS_BGR24, "RGB24 output stays packed 8-bit RGB24");
			static uint8_t out[H * W * 3];
			read_packed8(f->GetFrame(0, env), out, W * 3, H);
			int d = max_diff_bytes(out, rows, sizeof(rows));
			if (d > 1) printf("  RGB24 round-trip max diff %d\n", d);
			CHECK(d <= 1, "8-bit RGB24 identity round-trip exact");

			FakeClip* ca = make_clip(env, VideoInfo::CS_BGR32, W, H);
			static uint8_t arows[H * W * 4];
			for (int i = 0, n = 0; i < H * W; ++i) {
				arows[n++] = (uint8_t)(i * 17); arows[n++] = (uint8_t)(i * 43);
				arows[n++] = (uint8_t)(i * 71); arows[n++] = (uint8_t)0xA5;
			}
			write_packed8(ca->frame, arows, W * 4, H);
			PClip fa = run_filter(env, ca, zero, false, true, "601");
			const VideoInfo ao = fa->GetVideoInfo();
			CHECK(ao.BitsPerComponent() == 8 && ao.pixel_type == VideoInfo::CS_BGR32, "RGB32 output stays packed 8-bit RGB32");
			static uint8_t aout[H * W * 4];
			read_packed8(fa->GetFrame(0, env), aout, W * 4, H);
			int ad = 0;
			for (int i = 0; i < H * W; ++i) if (aout[i * 4 + 3] != arows[i * 4 + 3]) ++ad;
			CHECK(ad == 0, "RGB32 alpha plane preserved through the wrapper");
			int rgb_diff = 0;
			for (int i = 0; i < H * W; ++i) for (int k = 0; k < 3; ++k) {
				int d2 = (int)aout[i * 4 + k] - (int)arows[i * 4 + k]; if (d2 < 0) d2 = -d2; if (d2 > rgb_diff) rgb_diff = d2;
			}
			CHECK(rgb_diff <= 1, "8-bit RGB32 identity round-trip exact");
		}

		// 16-bit packed RGB48 / RGB64 (no bit-depth conversion needed)
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_BGR48, W, H);
			static uint16_t rows[H * W * 3];
			for (int i = 0, n = 0; i < H * W; ++i) {
				rows[n++] = (uint16_t)((i * 7919) & 0xFFFF);
				rows[n++] = (uint16_t)((i * 104729) & 0xFFFF);
				rows[n++] = (uint16_t)((i * 15485863) & 0xFFFF);
			}
			write_packed16(c->frame, rows, W * 3, H);
			PClip f = run_filter(env, c, zero, false, true, "601");
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 16 && ovi.pixel_type == VideoInfo::CS_BGR48, "RGB48 output stays packed 16-bit RGB48");
			static uint16_t out[H * W * 3];
			read_packed16(f->GetFrame(0, env), out, W * 3, H);
			CHECK(max_diff_words(out, rows, sizeof(rows) / sizeof(rows[0])) == 0, "16-bit RGB48 identity round-trip exact");

			FakeClip* ca = make_clip(env, VideoInfo::CS_BGR64, W, H);
			static uint16_t arows[H * W * 4];
			for (int i = 0, n = 0; i < H * W; ++i) {
				arows[n++] = (uint16_t)((i * 6151) & 0xFFFF);
				arows[n++] = (uint16_t)((i * 3571) & 0xFFFF);
				arows[n++] = (uint16_t)((i * 9923) & 0xFFFF);
				arows[n++] = (uint16_t)0xBEEF;
			}
			write_packed16(ca->frame, arows, W * 4, H);
			PClip fa = run_filter(env, ca, zero, false, true, "601");
			const VideoInfo ao = fa->GetVideoInfo();
			CHECK(ao.BitsPerComponent() == 16 && ao.pixel_type == VideoInfo::CS_BGR64, "RGB64 output stays packed 16-bit RGB64");
			static uint16_t aout[H * W * 4];
			read_packed16(fa->GetFrame(0, env), aout, W * 4, H);
			int ad = 0;
			for (int i = 0; i < H * W; ++i) if (aout[i * 4 + 3] != arows[i * 4 + 3]) ++ad;
			CHECK(ad == 0, "RGB64 alpha plane preserved through the wrapper");
			CHECK(max_diff_words(aout, arows, sizeof(arows) / sizeof(arows[0])) <= 1, "16-bit RGB64 identity round-trip exact");
		}

		// 10-bit planar input stays 10-bit (and actually renders a frame)
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YUV420P10, W, H);
			PClip f = run_filter(env, c, zero, false, true, "601");
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 10, "10-bit YUV420P10 output stays 10-bit");
			CHECK(ovi.pixel_type == VideoInfo::CS_YUV420P10, "10-bit YUV420P10 output stays YUV420P10");
			bool ok = true;
			try { (void)f->GetFrame(0, env); } catch (...) { ok = false; }
			CHECK(ok, "10-bit YUV420P10 frame renders");
		}

		// Other depths / planar RGB keep their exact format (and render)
		{
			const int types[] = { VideoInfo::CS_RGBP, VideoInfo::CS_YUV420P12,
								  VideoInfo::CS_YUV444P10, VideoInfo::CS_RGBAP12,
								  VideoInfo::CS_YUV422P14 };
			const int bpc[] = { 8, 12, 10, 12, 14 };
			for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
				FakeClip* c = make_clip(env, types[i], W, H);
				PClip f = run_filter(env, c, zero, false, true, "601");
				const VideoInfo ovi = f->GetVideoInfo();
				CHECK(ovi.pixel_type == types[i], "planar/sub-16-bit output keeps input pixel type");
				CHECK(ovi.BitsPerComponent() == bpc[i], "planar/sub-16-bit output keeps input bit depth");
				bool ok = true;
				try { (void)f->GetFrame(0, env); } catch (...) { ok = false; }
				CHECK(ok, "planar/sub-16-bit frame renders");
			}
		}

		// Frame properties survive the wrapper (8-bit input, auto matrix/range)
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YV12, W, H);
			static uint8_t y8[H * W], u8[(H / 2) * (W / 2)], v8[(H / 2) * (W / 2)];
			memset(y8, 64, sizeof(y8)); memset(u8, 128, sizeof(u8)); memset(v8, 128, sizeof(v8));
			write_plane8(c->frame, PLANAR_Y, y8, W, H);
			write_plane8(c->frame, PLANAR_U, u8, W / 2, H / 2);
			write_plane8(c->frame, PLANAR_V, v8, W / 2, H / 2);
			set_prop_int(env, c->frame, "_TestTag", 90210);
			set_prop_int(env, c->frame, "_Matrix", 9);
			set_prop_int(env, c->frame, "_ColorRange", 0);
			PClip f = run_filter(env, c, zero, false, true, "auto", "auto");
			PVideoFrame o = f->GetFrame(0, env);
			int64_t tv = 0;
			CHECK(get_prop_int(env, o, "_TestTag", tv) && tv == 90210, "8-bit wrapper preserves custom frame property");
			CHECK(get_prop_int(env, o, "_Matrix", tv) && tv == 9, "8-bit wrapper preserves _Matrix");
			CHECK(get_prop_int(env, o, "_ColorRange", tv) && tv == 0, "8-bit wrapper preserves _ColorRange");
		}

		// dither argument: 0 / 1 / 2 accepted, anything else rejected
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YV12, W, H);
			static uint8_t y8[H * W], u8[(H / 2) * (W / 2)], v8[(H / 2) * (W / 2)];
			memset(y8, 100, sizeof(y8)); memset(u8, 128, sizeof(u8)); memset(v8, 128, sizeof(v8));
			write_plane8(c->frame, PLANAR_Y, y8, W, H);
			write_plane8(c->frame, PLANAR_U, u8, W / 2, H / 2);
			write_plane8(c->frame, PLANAR_V, v8, W / 2, H / 2);
			const int modes[3] = { 0, 1, 2 };
			for (int i = 0; i < 3; ++i) {
				bool ok = true;
				// Fresh source per case: the fake clip hands out one frame object,
				// and the core caches frames between filter instances.
				FakeClip* cm = make_clip(env, VideoInfo::CS_YV12, W, H);
				write_plane8(cm->frame, PLANAR_Y, y8, W, H);
				write_plane8(cm->frame, PLANAR_U, u8, W / 2, H / 2);
				write_plane8(cm->frame, PLANAR_V, v8, W / 2, H / 2);
				try {
					PClip f = run_filter(env, cm, zero, false, true, "601", "auto", modes[i]);
					(void)f->GetFrame(0, env);
				} catch (...) { ok = false; }
				CHECK(ok, "dither modes 0/1/2 accepted");
			}
			bool threw = false;
			try { run_filter(env, c, zero, false, true, "601", nullptr, 7); } catch (...) { threw = true; }
			CHECK(threw, "invalid dither value rejected");
			// Fresh source per case (as above): reusing a clip for a second
			// throwing Invoke crashes the core in this harness.
			FakeClip* cneg = make_clip(env, VideoInfo::CS_YV12, W, H);
			write_plane8(cneg->frame, PLANAR_Y, y8, W, H);
			write_plane8(cneg->frame, PLANAR_U, u8, W / 2, H / 2);
			write_plane8(cneg->frame, PLANAR_V, v8, W / 2, H / 2);
			bool threw_neg = false;
			try { run_filter(env, cneg, zero, false, true, "601", nullptr, -1); } catch (...) { threw_neg = true; }
			CHECK(threw_neg, "old dither value -1 rejected");
		}
	}

	/* T19a: RGB keep_luma=true - modern GIMP/FFmpeg lightness preservation.
	   Exact match against the reference mirror; HSL L preserved within 1. */
	{
		FakeClip* c = make_clip(env, VideoInfo::CS_RGBP16, W, H);
		static uint16_t rr[H * W], gg[H * W], bb[H * W];
		for (int i = 0; i < H * W; i++) {
			if (i % 7 == 0) { rr[i] = gg[i] = bb[i] = (uint16_t)(1000 + i * 331); }  // gray pixels
			else {
				rr[i] = (uint16_t)((i * 7919) & 0xFFFF);
				gg[i] = (uint16_t)((i * 104729) & 0xFFFF);
				bb[i] = (uint16_t)((i * 15485863) & 0xFFFF);
			}
		}
		set_rgb48(c->frame, rr, gg, bb, NULL, W, H);

		static uint16_t rl[65536], gl[65536], bl[65536];
		static uint16_t kr[H * W], kg[H * W], kb[H * W];
		ref_build_lut(red, true, rl, gl, bl);
		PClip fk = run_filter(env, c, red, true, true, "601");
		PVideoFrame ok = fk->GetFrame(0, env);
		int max_l_diff = 0;
		for (int i = 0; i < H * W; i++) {
			int rn = rl[rr[i]], gn = gl[gg[i]], bn = bl[bb[i]];
			ref_preserve_lightness16(rr[i], gg[i], bb[i], rn, gn, bn);
			kr[i] = (uint16_t)rn; kg[i] = (uint16_t)gn; kb[i] = (uint16_t)bn;
			int mx_in = rr[i] > gg[i] ? (rr[i] > bb[i] ? rr[i] : bb[i]) : (gg[i] > bb[i] ? gg[i] : bb[i]);
			int mn_in = rr[i] < gg[i] ? (rr[i] < bb[i] ? rr[i] : bb[i]) : (gg[i] < bb[i] ? gg[i] : bb[i]);
			int mx_out = rn > gn ? (rn > bn ? rn : bn) : (gn > bn ? gn : bn);
			int mn_out = rn < gn ? (rn < bn ? rn : bn) : (gn < bn ? gn : bn);
			int d = (int)llround(fabs(0.5 * (mx_in + mn_in) - 0.5 * (mx_out + mn_out)));
			if (d > max_l_diff) max_l_diff = d;
		}
		CHECK(cmp_plane(ok, PLANAR_R, kr, W, H, 0, "T19a R"), "T19a keep_luma R exact vs ref");
		CHECK(cmp_plane(ok, PLANAR_G, kg, W, H, 0, "T19a G"), "T19a keep_luma G exact vs ref");
		CHECK(cmp_plane(ok, PLANAR_B, kb, W, H, 0, "T19a B"), "T19a keep_luma B exact vs ref");
		if (max_l_diff > 1) printf("  T19a max L diff %d\n", max_l_diff);
		CHECK(max_l_diff <= 1, "T19a keep_luma preserves HSL L within 1");

		// keep_luma=false: pure LUT, and different from the preserved output
		static uint16_t nr[H * W], ng[H * W], nb[H * W];
		for (int i = 0; i < H * W; i++) { nr[i] = rl[rr[i]]; ng[i] = gl[gg[i]]; nb[i] = bl[bb[i]]; }
		PClip fn = run_filter(env, c, red, false, true, "601");
		PVideoFrame on = fn->GetFrame(0, env);
		CHECK(cmp_plane(on, PLANAR_R, nr, W, H, 0, "T19b R"), "T19b keep_luma=false R exact LUT");
		CHECK(cmp_plane(on, PLANAR_G, ng, W, H, 0, "T19b G"), "T19b keep_luma=false G exact LUT");
		CHECK(cmp_plane(on, PLANAR_B, nb, W, H, 0, "T19b B"), "T19b keep_luma=false B exact LUT");
		CHECK(!eq_plane(ok, on, PLANAR_R, W, H), "T19b keep_luma true vs false differ");

		// midtones green push, keep_luma=true: exact vs ref (fresh LUT)
		ref_build_lut(mid, true, rl, gl, bl);
		PClip fm = run_filter(env, c, mid, true, true, "601");
		PVideoFrame om = fm->GetFrame(0, env);
		for (int i = 0; i < H * W; i++) {
			int rn = rl[rr[i]], gn = gl[gg[i]], bn = bl[bb[i]];
			ref_preserve_lightness16(rr[i], gg[i], bb[i], rn, gn, bn);
			kr[i] = (uint16_t)rn; kg[i] = (uint16_t)gn; kb[i] = (uint16_t)bn;
		}
		CHECK(cmp_plane(om, PLANAR_R, kr, W, H, 0, "T19c R"), "T19c mid keep_luma R exact vs ref");
		CHECK(cmp_plane(om, PLANAR_G, kg, W, H, 0, "T19c G"), "T19c mid keep_luma G exact vs ref");
		CHECK(cmp_plane(om, PLANAR_B, kb, W, H, 0, "T19c B"), "T19c mid keep_luma B exact vs ref");

		// gray clip + symmetric push: adjusted stays gray -> achromatic branch
		// keeps the original lightness exactly (identity).
		FakeClip* cg = make_clip(env, VideoInfo::CS_RGBP16, W, H);
		static uint16_t gr[H * W];
		for (int i = 0; i < H * W; i++) gr[i] = (uint16_t)(i * 977);
		set_rgb48(cg->frame, gr, gr, gr, NULL, W, H);
		double sym[9] = { 100, 100, 100, 0, 0, 0, 0, 0, 0 };
		PClip fg = run_filter(env, cg, sym, true, true, "601");
		PVideoFrame og = fg->GetFrame(0, env);
		CHECK(cmp_plane(og, PLANAR_R, gr, W, H, 0, "T19d R"), "T19d gray symmetric keep_luma identity R");
		CHECK(cmp_plane(og, PLANAR_G, gr, W, H, 0, "T19d G"), "T19d gray symmetric keep_luma identity G");
		CHECK(cmp_plane(og, PLANAR_B, gr, W, H, 0, "T19d B"), "T19d gray symmetric keep_luma identity B");
	}

	/* T20a: out_sixteen_bit=true returns the core 16-bit planar clip directly
	   (YV12 -> YUV420P16, YUY2 -> YUV422P16 without 8-bit re-pack, 10-bit -> 16) */
	{
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YV12, W, H);
			static uint8_t y8[H * W], u8[(H / 2) * (W / 2)], v8[(H / 2) * (W / 2)];
			memset(y8, 100, sizeof(y8)); memset(u8, 128, sizeof(u8)); memset(v8, 128, sizeof(v8));
			write_plane8(c->frame, PLANAR_Y, y8, W, H);
			write_plane8(c->frame, PLANAR_U, u8, W / 2, H / 2);
			write_plane8(c->frame, PLANAR_V, v8, W / 2, H / 2);
			PClip f = run_filter(env, c, zero, false, true, "601", nullptr, DITHER_UNSET, true);
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 16, "T20a YV12 out is 16-bit");
			CHECK(ovi.pixel_type == VideoInfo::CS_YUV420P16, "T20a YV12 -> YUV420P16");
			bool ok = true;
			try { (void)f->GetFrame(0, env); } catch (...) { ok = false; }
			CHECK(ok, "T20a YUV420P16 frame renders");
		}
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YUY2, W, H);
			static uint8_t rows[H * W * 2];
			memset(rows, 0, sizeof(rows));
			for (int r = 0; r < H; ++r) for (int x = 0; x < W; x += 2) {
				uint8_t* p = rows + r * W * 2 + x * 2;
				p[0] = (uint8_t)(16 + (r * W + x) % 220);
				p[1] = 128;
				p[2] = (uint8_t)(16 + (r * W + x + 1) % 220);
				p[3] = 128;
			}
			write_packed8(c->frame, rows, W * 2, H);
			PClip f = run_filter(env, c, zero, false, true, "601", nullptr, DITHER_UNSET, true);
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 16, "T20a YUY2 out is 16-bit");
			CHECK(ovi.pixel_type == VideoInfo::CS_YUV422P16, "T20a YUY2 -> YUV422P16 (no re-pack)");
			bool ok = true;
			try { (void)f->GetFrame(0, env); } catch (...) { ok = false; }
			CHECK(ok, "T20a YUV422P16 frame renders");
		}
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YUV420P10, W, H);
			PClip f = run_filter(env, c, zero, false, true, "601", nullptr, DITHER_UNSET, true);
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 16 && ovi.pixel_type == VideoInfo::CS_YUV420P16,
				  "T20a YUV420P10 -> YUV420P16");
			bool ok = true;
			try { (void)f->GetFrame(0, env); } catch (...) { ok = false; }
			CHECK(ok, "T20a 10-bit source frame renders");
		}
	}

	/* T20b: out_sixteen_bit for packed RGB (RGBP16/RGBAP16, alpha preserved,
	   RGB48 not re-packed) and default behavior unchanged */
	{
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_BGR24, W, H);
			static uint8_t rows[H * W * 3];
			for (int i = 0, n = 0; i < H * W; ++i) {
				rows[n++] = (uint8_t)(i * 31); rows[n++] = (uint8_t)(i * 57); rows[n++] = (uint8_t)(i * 91);
			}
			write_packed8(c->frame, rows, W * 3, H);
			PClip f = run_filter(env, c, zero, false, true, "601", nullptr, DITHER_UNSET, true);
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 16 && ovi.pixel_type == VideoInfo::CS_RGBP16,
				  "T20b BGR24 -> RGBP16");
			bool ok = true;
			try { (void)f->GetFrame(0, env); } catch (...) { ok = false; }
			CHECK(ok, "T20b RGBP16 frame renders");
		}
		{
			FakeClip* ca = make_clip(env, VideoInfo::CS_BGR32, W, H);
			static uint8_t arows[H * W * 4];
			for (int i = 0, n = 0; i < H * W; ++i) {
				arows[n++] = (uint8_t)(i * 17); arows[n++] = (uint8_t)(i * 43);
				arows[n++] = (uint8_t)(i * 71); arows[n++] = (uint8_t)0xA5;
			}
			write_packed8(ca->frame, arows, W * 4, H);
			PClip fa = run_filter(env, ca, zero, false, true, "601", nullptr, DITHER_UNSET, true);
			const VideoInfo ao = fa->GetVideoInfo();
			CHECK(ao.BitsPerComponent() == 16 && ao.pixel_type == VideoInfo::CS_RGBAP16,
				  "T20b BGR32 -> RGBAP16");
			PVideoFrame oa = fa->GetFrame(0, env);
			const uint16_t* pa = (const uint16_t*)oa->GetReadPtr(PLANAR_A);
			int apitch = oa->GetPitch(PLANAR_A) >> 1;
			int bad = 0;
			for (int r = 0; r < H; ++r) for (int x = 0; x < W; ++x)
				if (pa[r * apitch + x] != (uint16_t)(0xA5 * 257)) ++bad;
			CHECK(bad == 0, "T20b RGBAP16 alpha preserved (0xA5 -> 42885)");
		}
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_BGR48, W, H);
			static uint16_t rows[H * W * 3];
			for (int i = 0, n = 0; i < H * W; ++i) {
				rows[n++] = (uint16_t)((i * 7919) & 0xFFFF);
				rows[n++] = (uint16_t)((i * 104729) & 0xFFFF);
				rows[n++] = (uint16_t)((i * 15485863) & 0xFFFF);
			}
			write_packed16(c->frame, rows, W * 3, H);
			PClip f = run_filter(env, c, zero, false, true, "601", nullptr, DITHER_UNSET, true);
			const VideoInfo ovi = f->GetVideoInfo();
			CHECK(ovi.BitsPerComponent() == 16 && ovi.pixel_type == VideoInfo::CS_RGBP16,
				  "T20b RGB48 -> RGBP16 (no re-pack)");
		}
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YV12, W, H);
			PClip f = run_filter(env, c, zero, false, true, "601");
			CHECK(f->GetVideoInfo().pixel_type == VideoInfo::CS_YV12,
				  "T20b out_sixteen_bit omitted keeps YV12");
		}
	}

	/* T21: explicit range="full" must round-trip full-range 8/10-bit YUV.
	   The down-conversion passes fulls/fulld exactly like the up-conversion,
	   so full-range data is not compressed by the limited-range default. */
	{
		static uint8_t y8[H * W], u8[(H / 2) * (W / 2)], v8[(H / 2) * (W / 2)];
		static uint8_t oy[H * W];
		for (int i = 0; i < H * W; ++i) y8[i] = (uint8_t)i;   // full 0..255 span
		y8[0] = 255; y8[1] = 1;                               // full-range extremes
		for (int i = 0; i < (H / 2) * (W / 2); ++i) { u8[i] = 128; v8[i] = 128; }

		// (a) 8-bit, no _ColorRange property, explicit range="full"
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YV12, W, H);
			write_plane8(c->frame, PLANAR_Y, y8, W, H);
			write_plane8(c->frame, PLANAR_U, u8, W / 2, H / 2);
			write_plane8(c->frame, PLANAR_V, v8, W / 2, H / 2);
			PClip f = run_filter(env, c, zero, false, true, "601", "full");
			PVideoFrame o = f->GetFrame(0, env);
			read_plane8(o, PLANAR_Y, oy, W, H);
			int mx = max_diff_bytes(oy, y8, H * W);
			if (mx > 2) printf("  T21a full-range round-trip max diff %d\n", mx);
			CHECK(mx <= 2, "T21a 8-bit full-range identity round-trip within 2 LSB (range=full)");
			CHECK(oy[0] >= 250, "T21a full white 255 survives the full-range round-trip");
			CHECK(oy[1] <= 5, "T21a full black 1 survives the full-range round-trip");
		}
		// (b) explicit range="full" overrides a limited _ColorRange=1 property
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YV12, W, H);
			write_plane8(c->frame, PLANAR_Y, y8, W, H);
			write_plane8(c->frame, PLANAR_U, u8, W / 2, H / 2);
			write_plane8(c->frame, PLANAR_V, v8, W / 2, H / 2);
			set_prop_int(env, c->frame, "_ColorRange", 1);
			PClip f = run_filter(env, c, zero, false, true, "601", "full");
			PVideoFrame o = f->GetFrame(0, env);
			read_plane8(o, PLANAR_Y, oy, W, H);
			int mx = max_diff_bytes(oy, y8, H * W);
			if (mx > 2) printf("  T21b full-range override max diff %d\n", mx);
			CHECK(mx <= 2, "T21b range=full overrides _ColorRange=1 (round-trip within 2 LSB)");
			CHECK(oy[0] >= 250, "T21b full white survives the range=full override");
		}
		// (c) contrast: range="limited" compresses full white (the parameter matters)
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_YV12, W, H);
			write_plane8(c->frame, PLANAR_Y, y8, W, H);
			write_plane8(c->frame, PLANAR_U, u8, W / 2, H / 2);
			write_plane8(c->frame, PLANAR_V, v8, W / 2, H / 2);
			PClip f = run_filter(env, c, zero, false, true, "601", "limited");
			PVideoFrame o = f->GetFrame(0, env);
			read_plane8(o, PLANAR_Y, oy, W, H);
			CHECK(oy[0] <= 240, "T21c range=limited compresses full white");
			CHECK(oy[0] != y8[0], "T21c limited round-trip differs from full round-trip");
		}
		// (d) 10-bit full-range data with explicit range="full"
		{
			static uint16_t y10[H * W], u10[(H / 2) * (W / 2)], v10[(H / 2) * (W / 2)];
			static uint16_t oy10[H * W];
			for (int i = 0; i < H * W; ++i) y10[i] = (uint16_t)((i * 4) & 0x3FF);
			y10[0] = 1023; y10[1] = 0;
			for (int i = 0; i < (H / 2) * (W / 2); ++i) { u10[i] = 512; v10[i] = 512; }
			FakeClip* c = make_clip(env, VideoInfo::CS_YUV420P10, W, H);
			set_yuv420(c->frame, y10, u10, v10, W, H);
			PClip f = run_filter(env, c, zero, false, true, "601", "full");
			PVideoFrame o = f->GetFrame(0, env);
			const uint16_t* p = (const uint16_t*)o->GetReadPtr(PLANAR_Y);
			int ph = o->GetPitch(PLANAR_Y) >> 1;
			for (int r = 0; r < H; ++r) for (int x = 0; x < W; ++x) oy10[r * W + x] = p[r * ph + x];
			int mx = 0;
			for (int i = 0; i < H * W; ++i) { int dd = (int)oy10[i] - (int)y10[i]; if (dd < 0) dd = -dd; if (dd > mx) mx = dd; }
			if (mx > 2) printf("  T21d 10-bit full-range round-trip max diff %d\n", mx);
			CHECK(mx <= 2, "T21d 10-bit full-range identity round-trip within 2 LSB (range=full)");
			CHECK(oy10[0] >= 1015, "T21d full white 1023 survives the full-range round-trip");
		}
	}

	/* T22: odd width/height boundaries.
	   AviSynth itself rejects odd-width planar YUV frames ("not mod2"), so the
	   generic ProcessYUV edge-clamp branches are unit-tested against the core
	   directly; odd RGB is covered end-to-end (RGB has no subsampling). */
	{
		// (a) odd-size planar RGB identity round-trips exactly (zero adj)
		static uint16_t rr[15 * 15], gg[15 * 15], bb[15 * 15];
		for (int i = 0; i < 15 * 15; ++i) {
			rr[i] = (uint16_t)((i * 7919) & 0xFFFF);
			gg[i] = (uint16_t)((i * 104729) & 0xFFFF);
			bb[i] = (uint16_t)((i * 15485863) & 0xFFFF);
		}
		{
			FakeClip* c = make_clip(env, VideoInfo::CS_RGBP16, 15, 15);
			set_rgb48(c->frame, rr, gg, bb, NULL, 15, 15);
			PClip f = run_filter(env, c, zero, false, true, "601");
			PVideoFrame o = f->GetFrame(0, env);
			CHECK(cmp_plane(o, PLANAR_R, rr, 15, 15, 0, "T22a odd RGB R"), "T22a odd 15x15 RGBP16 identity R exact");
			CHECK(cmp_plane(o, PLANAR_G, gg, 15, 15, 0, "T22a odd RGB G"), "T22a odd 15x15 RGBP16 identity G exact");
			CHECK(cmp_plane(o, PLANAR_B, bb, 15, 15, 0, "T22a odd RGB B"), "T22a odd 15x15 RGBP16 identity B exact");
		}
		{
			const int W2 = 17, H2 = 15;
			static uint16_t r2[W2 * H2], g2[W2 * H2], b2[W2 * H2], er[W2 * H2];
			for (int i = 0; i < W2 * H2; ++i) {
				r2[i] = (uint16_t)((i * 613) & 0xFFFF);
				g2[i] = (uint16_t)((i * 977) & 0xFFFF);
				b2[i] = (uint16_t)((i * 1511) & 0xFFFF);
			}
			FakeClip* c = make_clip(env, VideoInfo::CS_RGBP16, W2, H2);
			set_rgb48(c->frame, r2, g2, b2, NULL, W2, H2);
			PClip f = run_filter(env, c, red, false, true, "601");
			PVideoFrame o = f->GetFrame(0, env);
			static uint16_t rl[65536], gl[65536], bl[65536];
			ref_build_lut(red, true, rl, gl, bl);
			for (int i = 0; i < W2 * H2; ++i) er[i] = rl[r2[i]];
			CHECK(cmp_plane(o, PLANAR_R, er, W2, H2, 0, "T22a odd 17x15 RGB R"), "T22a odd 17x15 RGBP16 red push R exact vs ref LUT");
		}
		// (b) ProcessYUV odd-dimension clamping (unit test against the core)
		{
			CoreParams cp;
			memset(&cp, 0, sizeof(cp));
			cp.keep_luma = false;
			cp.like_gimp = true;
			cp.requested_matrix = MATRIX_601;
			cp.requested_range = RANGE_FULL;
			ColorBalanceCore core;
			core.Init(cp);
			const Conversion& cv = core.GetConversion(MATRIX_601, false);

			static uint16_t iy[15 * 15], iu[8 * 8], iv[8 * 8];
			static uint16_t dy[15 * 15], du[8 * 8], dv[8 * 8];
			for (int i = 0; i < 15 * 15; ++i) iy[i] = (uint16_t)(20000 + (i * 2711) % 25000);
			for (int i = 0; i < 8 * 8; ++i) { iu[i] = (uint16_t)(32768 - 512 + (i * 331) % 1024); iv[i] = (uint16_t)(32768 - 512 + (i * 7717) % 1024); }
			PlaneRO in420[3] = { { iy, 15 }, { iu, 8 }, { iv, 8 } };
			PlaneRW out420[3] = { { dy, 15 }, { du, 8 }, { dv, 8 } };
			core.ProcessYUV(in420, out420, 15, 15, 8, 8, 1, 1, cv);
			int maxd = 0;
			for (int i = 0; i < 15 * 15; ++i) { int d = (int)dy[i] - (int)iy[i]; d = d < 0 ? -d : d; if (d > maxd) maxd = d; }
			for (int i = 0; i < 8 * 8; ++i) {
				int d = (int)du[i] - (int)iu[i]; d = d < 0 ? -d : d; if (d > maxd) maxd = d;
				d = (int)dv[i] - (int)iv[i]; d = d < 0 ? -d : d; if (d > maxd) maxd = d;
			}
			if (maxd > 2) printf("  T22b odd 420 max diff %d\n", maxd);
			CHECK(maxd <= 2, "T22b ProcessYUV odd 15x15 4:2:0 identity round-trip within 2");

			static uint16_t jy[17 * 15], ju[9 * 15], jv[9 * 15];
			static uint16_t dj[17 * 15], du2[9 * 15], dv2[9 * 15];
			for (int i = 0; i < 17 * 15; ++i) jy[i] = (uint16_t)(20000 + (i * 4219) % 25000);
			for (int i = 0; i < 9 * 15; ++i) { ju[i] = (uint16_t)(32768 - 512 + (i * 577) % 1024); jv[i] = (uint16_t)(32768 - 512 + (i * 911) % 1024); }
			PlaneRO in422[3] = { { jy, 17 }, { ju, 9 }, { jv, 9 } };
			PlaneRW out422[3] = { { dj, 17 }, { du2, 9 }, { dv2, 9 } };
			core.ProcessYUV(in422, out422, 17, 15, 9, 15, 1, 0, cv);
			maxd = 0;
			for (int i = 0; i < 17 * 15; ++i) { int d = (int)dj[i] - (int)jy[i]; d = d < 0 ? -d : d; if (d > maxd) maxd = d; }
			for (int i = 0; i < 9 * 15; ++i) {
				int d = (int)du2[i] - (int)ju[i]; d = d < 0 ? -d : d; if (d > maxd) maxd = d;
				d = (int)dv2[i] - (int)jv[i]; d = d < 0 ? -d : d; if (d > maxd) maxd = d;
			}
			if (maxd > 2) printf("  T22b odd 422 max diff %d\n", maxd);
			CHECK(maxd <= 2, "T22b ProcessYUV odd 17x15 4:2:2 identity round-trip within 2");

			// keep_luma=true: Y plane copied untouched even on odd sizes
			cp.keep_luma = true;
			ColorBalanceCore core2;
			core2.Init(cp);
			static uint16_t ky[15 * 15], ku[8 * 8], kv[8 * 8];
			static uint16_t dk[15 * 15], du3[8 * 8], dv3[8 * 8];
			for (int i = 0; i < 15 * 15; ++i) ky[i] = (uint16_t)((i * 653) & 0xFFFF);
			for (int i = 0; i < 8 * 8; ++i) { ku[i] = (uint16_t)((i * 173) & 0xFFFF); kv[i] = (uint16_t)((i * 379) & 0xFFFF); }
			PlaneRO inK[3] = { { ky, 15 }, { ku, 8 }, { kv, 8 } };
			PlaneRW outK[3] = { { dk, 15 }, { du3, 8 }, { dv3, 8 } };
			core2.ProcessYUV(inK, outK, 15, 15, 8, 8, 1, 1, core2.GetConversion(MATRIX_601, false));
			CHECK(memcmp(dk, ky, sizeof(ky)) == 0, "T22b keep_luma copies odd-size Y plane untouched");
		}
	}

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}

int main(int argc, char** argv) {
	try {
		return real_main(argc, argv);
	} catch (const AvisynthError& e) {
		printf("UNCAUGHT AvisynthError: %s\n", e.msg);
		return 2;
	} catch (const std::exception& e) {
		printf("UNCAUGHT std::exception: %s\n", e.what());
		return 2;
	} catch (...) {
		printf("UNCAUGHT unknown exception\n");
		return 2;
	}
}
