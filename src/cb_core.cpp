// ColorBalance - host-independent 16-bit processing core (see cb_core.h)

#include "cb_core.h"

#include <math.h>
#include <string.h>
#include <ctype.h>
#include <vector>

const MatrixParams kMatrixParams[3] = {
	{ 0.2990, 0.5870, 0.1140 }, // BT.601
	{ 0.2126, 0.7152, 0.0722 }, // BT.709
	{ 0.2627, 0.6780, 0.0593 }  // BT.2020nc
};

// Build normalized-range fixed point coefficients.
// Normalized [0,1] model:
//   Y = Kr*R + Kg*G + Kb*B
//   U = (B - Y) / (2*(1-Kb)),  V = (R - Y) / (2*(1-Kr))
//   R = Y + 2*(1-Kr)*V,        B = Y + 2*(1-Kb)*U
//   G = Y - 2*Kb*(1-Kb)/Kg*U - 2*Kr*(1-Kr)/Kg*V
// 16bit code ranges: full [0..65535], limited Y [4096..60160], UV [4096..61440].
Conversion MakeConversion(const MatrixParams& m, bool limited)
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

void YUV16_to_RGB16(int y, int u, int v, const Conversion& cv,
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

void RGB16_to_YUV16(int r, int g, int b, const Conversion& cv,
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

void PreserveLightness16(int orig_r, int orig_g, int orig_b,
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

bool ParseMatrixMode(const char* s, int& out, std::string& err)
{
	char t[64];
	if (NormalizeToken(s, t, sizeof(t))) {
		if (strcmp(t, "auto") == 0) { out = MATRIX_AUTO; return true; }
		if (strcmp(t, "601") == 0 || strcmp(t, "bt601") == 0 ||
			strcmp(t, "rec601") == 0 || strcmp(t, "smpte170m") == 0 ||
			strcmp(t, "bt470bg") == 0) { out = MATRIX_601; return true; }
		if (strcmp(t, "709") == 0 || strcmp(t, "bt709") == 0 ||
			strcmp(t, "rec709") == 0) { out = MATRIX_709; return true; }
		if (strcmp(t, "2020") == 0 || strcmp(t, "bt2020") == 0 ||
			strcmp(t, "rec2020") == 0 || strcmp(t, "2020nc") == 0 ||
			strcmp(t, "bt2020nc") == 0) { out = MATRIX_2020; return true; }
	}
	err = "ColorBalance: unknown matrix '" + std::string(s ? s : "") +
		  "' (expected 601, 709, 2020/2020nc, or auto)";
	return false;
}

bool ParseRangeMode(const char* s, int& out, std::string& err)
{
	char t[64];
	if (NormalizeToken(s, t, sizeof(t))) {
		if (strcmp(t, "auto") == 0) { out = RANGE_AUTO; return true; }
		if (strcmp(t, "full") == 0 || strcmp(t, "pc") == 0 ||
			strcmp(t, "jpeg") == 0) { out = RANGE_FULL; return true; }
		if (strcmp(t, "limited") == 0 || strcmp(t, "tv") == 0 ||
			strcmp(t, "video") == 0 || strcmp(t, "mpeg") == 0) {
			out = RANGE_LIMITED; return true;
		}
	}
	err = "ColorBalance: unknown range '" + std::string(s ? s : "") +
		  "' (expected auto, full, or limited)";
	return false;
}

bool ParseCurveMode(const char* s, bool& out, std::string& err)
{
	char t[64];
	if (NormalizeToken(s, t, sizeof(t))) {
		if (strcmp(t, "gimp") == 0) { out = true; return true; }
		if (strcmp(t, "cinepaint") == 0) { out = false; return true; }
	}
	err = "ColorBalance: unknown curve_mode '" + std::string(s ? s : "") +
		  "' (expected \"gimp\" or \"cinepaint\")";
	return false;
}

// ---------------------------------------------------------------------------
// Core instance
// ---------------------------------------------------------------------------

// Default constructor only sets safe fallback scalars. Init(params) must be
// called before GetConversion/Process* are used; both front ends call it
// immediately after construction, so no redundant memset/matrix work happens.
ColorBalanceCore::ColorBalanceCore()
	: preserve_luminosity_(true),
	  like_gimp_(true),
	  requested_matrix_(MATRIX_AUTO),
	  requested_range_(RANGE_AUTO),
	  kernels_(CbSelectKernels(CB_OPT_C))
{
}

void ColorBalanceCore::Init(const CoreParams& params)
{
	preserve_luminosity_ = params.keep_luma;
	like_gimp_ = params.like_gimp;
	requested_matrix_ = params.requested_matrix;
	requested_range_ = params.requested_range;
	for (int m = 0; m < 3; ++m) {
		conversions_[m][0] = MakeConversion(kMatrixParams[m], true);
		conversions_[m][1] = MakeConversion(kMatrixParams[m], false);
		for (int r = 0; r < 2; ++r) {
			const Conversion& cv = conversions_[m][r];
			CbConvInt& k = conv_int_[m][r];
			k.yc = (int32_t)cv.yc; k.rc = (int32_t)cv.rc; k.gd = (int32_t)cv.gd;
			k.ge = (int32_t)cv.ge; k.bd = (int32_t)cv.bd;
			k.yr = (int32_t)cv.yr; k.yg = (int32_t)cv.yg; k.yb = (int32_t)cv.yb;
			k.ur = (int32_t)cv.ur; k.ug = (int32_t)cv.ug; k.ub = (int32_t)cv.ub;
			k.vr = (int32_t)cv.vr; k.vg = (int32_t)cv.vg; k.vb = (int32_t)cv.vb;
			k.yoff = cv.limited ? 4096 : 0;
			k.ymin = cv.limited ? 4096 : 0;
			k.ymax = cv.limited ? 60160 : 65535;
			k.cmin = cv.limited ? 4096 : 0;
			k.cmax = cv.limited ? 61440 : 65535;
		}
	}
	kernels_ = CbSelectKernels(params.opt);
	lookup_pad_[0] = lookup_pad_[1] = 0;
	Create16BitLookupTables(params);
}

static inline double SQR(double d) { return d * d; }

// The six curve tables are needed only while building the pixel LUTs, so
// keep them in a temporary vector instead of 3 MB of per-instance state.
void ColorBalanceCore::Create16BitLookupTables(const CoreParams& params)
{
	const int N = 65536;
	std::vector<double> curves((size_t)N * 6);
	double* shadows16_add    = &curves[(size_t)N * 0];
	double* shadows16_sub    = &curves[(size_t)N * 1];
	double* midtones16_add   = &curves[(size_t)N * 2];
	double* midtones16_sub   = &curves[(size_t)N * 3];
	double* highlights16_add = &curves[(size_t)N * 4];
	double* highlights16_sub = &curves[(size_t)N * 5];

	const bool like_gimp = params.like_gimp;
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

	cyan_red_transfer[0] = (params.cyan_red[0] > 0) ? shadows16_add : shadows16_sub;
	cyan_red_transfer[1] = (params.cyan_red[1] > 0) ? midtones16_add : midtones16_sub;
	cyan_red_transfer[2] = (params.cyan_red[2] > 0) ? highlights16_add : highlights16_sub;

	magenta_green_transfer[0] = (params.magenta_green[0] > 0) ? shadows16_add : shadows16_sub;
	magenta_green_transfer[1] = (params.magenta_green[1] > 0) ? midtones16_add : midtones16_sub;
	magenta_green_transfer[2] = (params.magenta_green[2] > 0) ? highlights16_add : highlights16_sub;

	yellow_blue_transfer[0] = (params.yellow_blue[0] > 0) ? shadows16_add : shadows16_sub;
	yellow_blue_transfer[1] = (params.yellow_blue[1] > 0) ? midtones16_add : midtones16_sub;
	yellow_blue_transfer[2] = (params.yellow_blue[2] > 0) ? highlights16_add : highlights16_sub;

	for (int i = 0; i < N; ++i) {
		int r_n = i, g_n = i, b_n = i;

		r_n = ClampInt(r_n + (int)(params.cyan_red[0] * cyan_red_transfer[0][r_n] * SCALE), 0, 65535);
		r_n = ClampInt(r_n + (int)(params.cyan_red[1] * cyan_red_transfer[1][r_n] * SCALE), 0, 65535);
		r_n = ClampInt(r_n + (int)(params.cyan_red[2] * cyan_red_transfer[2][r_n] * SCALE), 0, 65535);

		g_n = ClampInt(g_n + (int)(params.magenta_green[0] * magenta_green_transfer[0][g_n] * SCALE), 0, 65535);
		g_n = ClampInt(g_n + (int)(params.magenta_green[1] * magenta_green_transfer[1][g_n] * SCALE), 0, 65535);
		g_n = ClampInt(g_n + (int)(params.magenta_green[2] * magenta_green_transfer[2][g_n] * SCALE), 0, 65535);

		b_n = ClampInt(b_n + (int)(params.yellow_blue[0] * yellow_blue_transfer[0][b_n] * SCALE), 0, 65535);
		b_n = ClampInt(b_n + (int)(params.yellow_blue[1] * yellow_blue_transfer[1][b_n] * SCALE), 0, 65535);
		b_n = ClampInt(b_n + (int)(params.yellow_blue[2] * yellow_blue_transfer[2][b_n] * SCALE), 0, 65535);

		r16_lookup_[i] = (uint16_t)r_n;
		g16_lookup_[i] = (uint16_t)g_n;
		b16_lookup_[i] = (uint16_t)b_n;
	}
}

// ---------------------------------------------------------------------------
// Pixel loops (16-bit planar, stride in uint16_t elements)
// ---------------------------------------------------------------------------

// Scalar reference: chroma samples [cxBegin, cxEnd) of chroma row cy, each
// with its block of blockW x rows luma pixels starting at luma row baseY
// (clipped at the right edge).
void ColorBalanceCore::YuvBlocksScalar(const PlaneRO yuv[3], const PlaneRW out[3],
									   int cy, int baseY, int cxBegin, int cxEnd, int rows,
									   int yWidth, int blockW, const Conversion& cv) const
{
	const uint16_t* up = yuv[1].ptr + (ptrdiff_t)cy * yuv[1].stride;
	const uint16_t* vp = yuv[2].ptr + (ptrdiff_t)cy * yuv[2].stride;
	uint16_t* dup = out[1].ptr + (ptrdiff_t)cy * out[1].stride;
	uint16_t* dvp = out[2].ptr + (ptrdiff_t)cy * out[2].stride;

	for (int cx = cxBegin; cx < cxEnd; ++cx) {
		const int baseX = cx * blockW;
		int cols = blockW;
		if (baseX + cols > yWidth) cols = yWidth - baseX;
		if (cols <= 0) continue;

		const int u_in = up[cx], v_in = vp[cx];
		uint32_t u_sum = 0, v_sum = 0;
		const int count = rows * cols;

		for (int j = 0; j < rows; ++j) {
			const uint16_t* yrow = yuv[0].ptr + (ptrdiff_t)(baseY + j) * yuv[0].stride;
			uint16_t* drow = out[0].ptr + (ptrdiff_t)(baseY + j) * out[0].stride;
			for (int i = 0; i < cols; ++i) {
				int r, g, b;
				YUV16_to_RGB16(yrow[baseX + i], u_in, v_in, cv, r, g, b);
				const int rn = r16_lookup_[r];
				const int gn = g16_lookup_[g];
				const int bn = b16_lookup_[b];
				int yo, uo, vo;
				RGB16_to_YUV16(rn, gn, bn, cv, yo, uo, vo);
				if (!preserve_luminosity_)
					drow[baseX + i] = (uint16_t)yo;
				u_sum += (uint32_t)uo;
				v_sum += (uint32_t)vo;
			}
		}

		// All supported layouts have power-of-two block sizes; integer
		// division by count reproduces the original shifts exactly.
		const uint32_t half = (uint32_t)(count / 2);
		dup[cx] = (uint16_t)((u_sum + half) / (uint32_t)count);
		dvp[cx] = (uint16_t)((v_sum + half) / (uint32_t)count);
	}
}

void ColorBalanceCore::ProcessYUV(const PlaneRO yuv[3], const PlaneRW out[3],
								  int yWidth, int yHeight,
								  int chromaWidth, int chromaHeight,
								  int subSamplingW, int subSamplingH,
								  const Conversion& cv) const
{
	if (preserve_luminosity_) {
		// keep_luma: copy the original luma plane untouched, only update U/V
		const size_t rowBytes = (size_t)yWidth * 2;
		for (int h = 0; h < yHeight; ++h)
			memcpy(out[0].ptr + (ptrdiff_t)h * out[0].stride,
				   yuv[0].ptr + (ptrdiff_t)h * yuv[0].stride, rowBytes);
	}

	const int blockW = 1 << subSamplingW;
	const int blockH = 1 << subSamplingH;

	// The SIMD kernels take whole chroma rows of the common layouts; the
	// scalar code finishes each row and handles everything else.
	const CbYuvRowFn simd = (subSamplingW <= 1 && subSamplingH <= 1) ? kernels_->yuv_row : 0;
	CbYuvRow row;
	if (simd) {
		const ptrdiff_t idx = &cv - &conversions_[0][0];
		row.lut_r = r16_lookup_;
		row.lut_g = g16_lookup_;
		row.lut_b = b16_lookup_;
		row.cv = &conv_int_[0][0] + idx;
		row.sub_w = subSamplingW;
		row.rows = blockH;
		row.write_luma = preserve_luminosity_ ? 0 : 1;
		row.chroma_count = yWidth >> subSamplingW;
		if (row.chroma_count > chromaWidth) row.chroma_count = chromaWidth;
	}

	for (int cy = 0; cy < chromaHeight; ++cy) {
		const int baseY = cy * blockH;
		int rows = blockH;
		if (baseY + rows > yHeight) rows = yHeight - baseY;
		if (rows <= 0) continue;

		int done = 0;
		if (simd && rows == blockH) {
			for (int j = 0; j < rows; ++j) {
				row.y[j] = yuv[0].ptr + (ptrdiff_t)(baseY + j) * yuv[0].stride;
				row.dy[j] = out[0].ptr + (ptrdiff_t)(baseY + j) * out[0].stride;
			}
			row.u = yuv[1].ptr + (ptrdiff_t)cy * yuv[1].stride;
			row.v = yuv[2].ptr + (ptrdiff_t)cy * yuv[2].stride;
			row.du = out[1].ptr + (ptrdiff_t)cy * out[1].stride;
			row.dv = out[2].ptr + (ptrdiff_t)cy * out[2].stride;
			done = simd(&row);
		}
		YuvBlocksScalar(yuv, out, cy, baseY, done, chromaWidth, rows, yWidth, blockW, cv);
	}
}

void ColorBalanceCore::ProcessPlanarRGB(const PlaneRO rgb[3], const PlaneRW out[3],
										int width, int height) const
{
	for (int h = 0; h < height; ++h) {
		const uint16_t* sr = rgb[0].ptr + (ptrdiff_t)h * rgb[0].stride;
		const uint16_t* sg = rgb[1].ptr + (ptrdiff_t)h * rgb[1].stride;
		const uint16_t* sb = rgb[2].ptr + (ptrdiff_t)h * rgb[2].stride;
		uint16_t* dr = out[0].ptr + (ptrdiff_t)h * out[0].stride;
		uint16_t* dg = out[1].ptr + (ptrdiff_t)h * out[1].stride;
		uint16_t* db = out[2].ptr + (ptrdiff_t)h * out[2].stride;

		int w = 0;
		if (kernels_->rgb_row) {
			const CbRgbRow row = {
				r16_lookup_, g16_lookup_, b16_lookup_,
				{ sr, sg, sb }, { dr, dg, db },
				width, preserve_luminosity_ ? 1 : 0
			};
			w = kernels_->rgb_row(&row);
		}
		for (; w < width; ++w) {
			int rn = r16_lookup_[sr[w]];
			int gn = g16_lookup_[sg[w]];
			int bn = b16_lookup_[sb[w]];
			if (preserve_luminosity_) {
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
