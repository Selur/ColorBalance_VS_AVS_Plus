// ColorBalance - NEON row kernels (AArch64)
//
// Same integer and float operations as the scalar loops in cb_core.cpp, four
// pixels at a time: 32-bit lanes are multiplied to 64-bit sums (vmull/vmlal)
// and narrowed with a shift by 16; the table lookups stay scalar.

#if defined(__aarch64__) || defined(_M_ARM64)

#include "cb_simd.h"

#include <string.h>
#include <arm_neon.h>

namespace {

struct Coefs {
	int32x2_t yc, rc, gd, ge, bd;
	int32x2_t yr, yg, yb, ur, ug, ub, vr, vg, vb;
	int32x4_t yoff, ymin, ymax, cmin, cmax, mid, zero, max16;
	int64x2_t round;
};

inline void LoadCoefs(Coefs& c, const CbConvInt& k)
{
	c.yc = vdup_n_s32(k.yc); c.rc = vdup_n_s32(k.rc); c.gd = vdup_n_s32(k.gd);
	c.ge = vdup_n_s32(k.ge); c.bd = vdup_n_s32(k.bd);
	c.yr = vdup_n_s32(k.yr); c.yg = vdup_n_s32(k.yg); c.yb = vdup_n_s32(k.yb);
	c.ur = vdup_n_s32(k.ur); c.ug = vdup_n_s32(k.ug); c.ub = vdup_n_s32(k.ub);
	c.vr = vdup_n_s32(k.vr); c.vg = vdup_n_s32(k.vg); c.vb = vdup_n_s32(k.vb);
	c.yoff = vdupq_n_s32(k.yoff);
	c.ymin = vdupq_n_s32(k.ymin); c.ymax = vdupq_n_s32(k.ymax);
	c.cmin = vdupq_n_s32(k.cmin); c.cmax = vdupq_n_s32(k.cmax);
	c.mid = vdupq_n_s32(32768);
	c.zero = vdupq_n_s32(0);
	c.max16 = vdupq_n_s32(65535);
	c.round = vdupq_n_s64(32768);
}

inline int32x4_t Clamp(int32x4_t v, int32x4_t lo, int32x4_t hi)
{
	return vminq_s32(vmaxq_s32(v, lo), hi);
}

inline int32x4_t Load(const uint16_t* p)
{
	return vreinterpretq_s32_u32(vmovl_u16(vld1_u16(p)));
}

// Two samples, each one repeated for two neighbouring lanes.
inline int32x4_t LoadDup(const uint16_t* p)
{
	return vcombine_s32(vdup_n_s32(p[0]), vdup_n_s32(p[1]));
}

inline int32x4_t Lookup(const uint16_t* lut, int32x4_t idx)
{
	int32_t a[4];
	vst1q_s32(a, idx);
	a[0] = lut[a[0]]; a[1] = lut[a[1]]; a[2] = lut[a[2]]; a[3] = lut[a[3]];
	return vld1q_s32(a);
}

inline void Store(uint16_t* p, int32x4_t v)
{
	vst1_u16(p, vqmovun_s32(v));
}

// a*ka + b*kb + c*kc as 64-bit sums of the low and the high lane pair.
inline void Dot3(int32x4_t a, int32x2_t ka, int32x4_t b, int32x2_t kb,
				 int32x4_t c, int32x2_t kc, int64x2_t& lo, int64x2_t& hi)
{
	lo = vmull_s32(vget_low_s32(a), ka);
	hi = vmull_s32(vget_high_s32(a), ka);
	lo = vmlal_s32(lo, vget_low_s32(b), kb);
	hi = vmlal_s32(hi, vget_high_s32(b), kb);
	lo = vmlal_s32(lo, vget_low_s32(c), kc);
	hi = vmlal_s32(hi, vget_high_s32(c), kc);
}

// (a + 32768) >> 16; negative results are clamped to 0 by the caller.
inline int32x4_t RoundPos(int64x2_t lo, int64x2_t hi, int64x2_t round)
{
	return vcombine_s32(vshrn_n_s64(vaddq_s64(lo, round), 16),
						vshrn_n_s64(vaddq_s64(hi, round), 16));
}

// RoundShift16 of cb_core.h: round to nearest, ties away from zero.
inline int32x4_t RoundSigned(int64x2_t lo, int64x2_t hi, int64x2_t round)
{
	lo = vaddq_s64(vaddq_s64(lo, round), vshrq_n_s64(lo, 63));
	hi = vaddq_s64(vaddq_s64(hi, round), vshrq_n_s64(hi, 63));
	return vcombine_s32(vshrn_n_s64(lo, 16), vshrn_n_s64(hi, 16));
}

// Four pixels: y is the raw luma, d and e are the clamped chroma minus 32768.
inline void Pixels(const CbYuvRow* row, const Coefs& c, int32x4_t y, int32x4_t d,
				   int32x4_t e, int32x4_t& yo, int32x4_t& uo, int32x4_t& vo)
{
	const int32x4_t cl = vsubq_s32(Clamp(y, c.ymin, c.ymax), c.yoff);
	const int64x2_t y_lo = vmull_s32(vget_low_s32(cl), c.yc);
	const int64x2_t y_hi = vmull_s32(vget_high_s32(cl), c.yc);
	const int32x2_t d_lo = vget_low_s32(d), d_hi = vget_high_s32(d);
	const int32x2_t e_lo = vget_low_s32(e), e_hi = vget_high_s32(e);

	int32x4_t r = RoundPos(vmlal_s32(y_lo, e_lo, c.rc), vmlal_s32(y_hi, e_hi, c.rc), c.round);
	int32x4_t g = RoundPos(vmlal_s32(vmlal_s32(y_lo, d_lo, c.gd), e_lo, c.ge),
						   vmlal_s32(vmlal_s32(y_hi, d_hi, c.gd), e_hi, c.ge), c.round);
	int32x4_t b = RoundPos(vmlal_s32(y_lo, d_lo, c.bd), vmlal_s32(y_hi, d_hi, c.bd), c.round);

	r = Lookup(row->lut_r, Clamp(r, c.zero, c.max16));
	g = Lookup(row->lut_g, Clamp(g, c.zero, c.max16));
	b = Lookup(row->lut_b, Clamp(b, c.zero, c.max16));

	int64x2_t lo, hi;
	Dot3(r, c.yr, g, c.yg, b, c.yb, lo, hi);
	yo = Clamp(vaddq_s32(RoundPos(lo, hi, c.round), c.yoff), c.ymin, c.ymax);
	Dot3(r, c.ur, g, c.ug, b, c.ub, lo, hi);
	uo = Clamp(vaddq_s32(RoundSigned(lo, hi, c.round), c.mid), c.cmin, c.cmax);
	Dot3(r, c.vr, g, c.vg, b, c.vb, lo, hi);
	vo = Clamp(vaddq_s32(RoundSigned(lo, hi, c.round), c.mid), c.cmin, c.cmax);
}

// Sum of each horizontal pair, rounded and shifted, as two 16-bit samples.
inline void StorePairs(uint16_t* p, int32x4_t sum, int32x4_t half, int32x4_t shift)
{
	const int32x4_t pairs = vpaddq_s32(sum, sum);
	const uint16x4_t out = vqmovun_s32(vshlq_s32(vaddq_s32(pairs, half), shift));
	const uint32_t x = vget_lane_u32(vreinterpret_u32_u16(out), 0);
	memcpy(p, &x, 4);
}

inline float32x4_t Select(uint32x4_t mask, float32x4_t a, float32x4_t b) // mask ? a : b
{
	return vbslq_f32(mask, a, b);
}

inline float32x4_t Max3(float32x4_t a, float32x4_t b, float32x4_t c)
{
	return vmaxq_f32(vmaxq_f32(a, b), c);
}

inline float32x4_t Min3(float32x4_t a, float32x4_t b, float32x4_t c)
{
	return vminq_f32(vminq_f32(a, b), c);
}

inline float32x4_t HueToRgb(float32x4_t p, float32x4_t q, float32x4_t t)
{
	const float32x4_t one = vdupq_n_f32(1.0f);
	const float32x4_t six = vdupq_n_f32(6.0f);
	const float32x4_t twothirds = vdupq_n_f32(2.0f / 3.0f);
	t = Select(vcltq_f32(t, vdupq_n_f32(0.0f)), vaddq_f32(t, one), t);
	t = Select(vcgtq_f32(t, one), vsubq_f32(t, one), t);
	const float32x4_t qp = vsubq_f32(q, p);
	const float32x4_t rise = vaddq_f32(p, vmulq_f32(vmulq_f32(qp, six), t));
	const float32x4_t fall = vaddq_f32(p, vmulq_f32(vmulq_f32(qp, vsubq_f32(twothirds, t)), six));
	float32x4_t res = Select(vcltq_f32(t, twothirds), fall, p);
	res = Select(vcltq_f32(t, vdupq_n_f32(0.5f)), q, res);
	return Select(vcltq_f32(t, vdupq_n_f32(1.0f / 6.0f)), rise, res);
}

inline float32x4_t ToCode(float32x4_t x) // Clamp01(x) * 65535
{
	x = vminq_f32(vmaxq_f32(x, vdupq_n_f32(0.0f)), vdupq_n_f32(1.0f));
	return vmulq_f32(x, vdupq_n_f32(65535.0f));
}

} // namespace

int CbYuvRowNeon(const CbYuvRow* row)
{
	const int sub_w = row->sub_w;
	const int rows = row->rows;
	if (!sub_w && rows != 1) return 0;

	Coefs c;
	LoadCoefs(c, *row->cv);

	const int cstep = 4 >> sub_w;
	const int shift_n = sub_w + rows - 1;
	const int32x4_t half = vdupq_n_s32(shift_n ? 1 << (shift_n - 1) : 0);
	const int32x4_t shift = vdupq_n_s32(-shift_n);

	int cx = 0;
	for (; cx + cstep <= row->chroma_count; cx += cstep) {
		const int lx = cx << sub_w;
		const int32x4_t u = sub_w ? LoadDup(row->u + cx) : Load(row->u + cx);
		const int32x4_t v = sub_w ? LoadDup(row->v + cx) : Load(row->v + cx);
		const int32x4_t d = vsubq_s32(Clamp(u, c.cmin, c.cmax), c.mid);
		const int32x4_t e = vsubq_s32(Clamp(v, c.cmin, c.cmax), c.mid);

		int32x4_t usum = c.zero, vsum = c.zero;
		for (int j = 0; j < rows; ++j) {
			int32x4_t yo, uo, vo;
			Pixels(row, c, Load(row->y[j] + lx), d, e, yo, uo, vo);
			if (row->write_luma)
				Store(row->dy[j] + lx, yo);
			usum = vaddq_s32(usum, uo);
			vsum = vaddq_s32(vsum, vo);
		}

		if (!sub_w) {
			Store(row->du + cx, usum);
			Store(row->dv + cx, vsum);
		} else {
			StorePairs(row->du + cx, usum, half, shift);
			StorePairs(row->dv + cx, vsum, half, shift);
		}
	}
	return cx;
}

// Planar RGB with the float HSL lightness preservation (PreserveLightness16
// in cb_core.cpp, same operations in the same order). Without it the row is
// three table lookups per pixel and stays with the scalar loop.
int CbRgbRowNeon(const CbRgbRow* row)
{
	if (!row->keep_luma) return 0;

	const float32x4_t inv = vdupq_n_f32(1.0f / 65535.0f);
	const float32x4_t zero = vdupq_n_f32(0.0f);
	const float32x4_t half = vdupq_n_f32(0.5f);
	const float32x4_t one = vdupq_n_f32(1.0f);
	const float32x4_t two = vdupq_n_f32(2.0f);
	const float32x4_t four = vdupq_n_f32(4.0f);
	const float32x4_t six = vdupq_n_f32(6.0f);
	const float32x4_t sixth = vdupq_n_f32(1.0f / 6.0f);
	const float32x4_t third = vdupq_n_f32(1.0f / 3.0f);
	const float32x4_t scale = vdupq_n_f32(65535.0f);

	int x = 0;
	for (; x + 4 <= row->width; x += 4) {
		const int32x4_t sr = Load(row->src[0] + x);
		const int32x4_t sg = Load(row->src[1] + x);
		const int32x4_t sb = Load(row->src[2] + x);
		const int32x4_t nr = Lookup(row->lut_r, sr);
		const int32x4_t ng = Lookup(row->lut_g, sg);
		const int32x4_t nb = Lookup(row->lut_b, sb);

		// Original lightness.
		const float32x4_t ro = vmulq_f32(vcvtq_f32_s32(sr), inv);
		const float32x4_t go = vmulq_f32(vcvtq_f32_s32(sg), inv);
		const float32x4_t bo = vmulq_f32(vcvtq_f32_s32(sb), inv);
		const float32x4_t l = vmulq_f32(half, vaddq_f32(Max3(ro, go, bo), Min3(ro, go, bo)));

		// Hue and saturation of the adjusted pixel.
		const float32x4_t rn = vmulq_f32(vcvtq_f32_s32(nr), inv);
		const float32x4_t gn = vmulq_f32(vcvtq_f32_s32(ng), inv);
		const float32x4_t bn = vmulq_f32(vcvtq_f32_s32(nb), inv);
		const float32x4_t max_n = Max3(rn, gn, bn);
		const float32x4_t min_n = Min3(rn, gn, bn);
		const float32x4_t d = vsubq_f32(max_n, min_n);
		const uint32x4_t gray = vcleq_f32(d, zero);

		const float32x4_t sum = vaddq_f32(max_n, min_n);
		const float32x4_t l_new = vmulq_f32(half, sum);
		const float32x4_t s = Select(vcleq_f32(l_new, half),
									 vdivq_f32(d, sum),
									 vdivq_f32(d, vsubq_f32(vsubq_f32(two, max_n), min_n)));

		const float32x4_t hr = vaddq_f32(vdivq_f32(vsubq_f32(gn, bn), d),
										 Select(vcltq_f32(gn, bn), six, zero));
		const float32x4_t hg = vaddq_f32(vdivq_f32(vsubq_f32(bn, rn), d), two);
		const float32x4_t hb = vaddq_f32(vdivq_f32(vsubq_f32(rn, gn), d), four);
		float32x4_t h = Select(vceqq_f32(max_n, gn), hg, hb);
		h = Select(vceqq_f32(max_n, rn), hr, h);
		h = vmulq_f32(h, sixth);

		// Rebuild RGB with the original lightness.
		const float32x4_t q = Select(vcltq_f32(l, half),
									 vmulq_f32(l, vaddq_f32(one, s)),
									 vsubq_f32(vaddq_f32(l, s), vmulq_f32(l, s)));
		const float32x4_t p = vsubq_f32(vmulq_f32(two, l), q);

		const float32x4_t lcode = vmulq_f32(l, scale);
		const float32x4_t fr = Select(gray, lcode, ToCode(HueToRgb(p, q, vaddq_f32(h, third))));
		const float32x4_t fg = Select(gray, lcode, ToCode(HueToRgb(p, q, h)));
		const float32x4_t fb = Select(gray, lcode, ToCode(HueToRgb(p, q, vsubq_f32(h, third))));

		// Round to nearest even like lrintf, saturate like ClampInt.
		Store(row->dst[0] + x, vcvtnq_s32_f32(fr));
		Store(row->dst[1] + x, vcvtnq_s32_f32(fg));
		Store(row->dst[2] + x, vcvtnq_s32_f32(fb));
	}
	return x;
}

#endif
