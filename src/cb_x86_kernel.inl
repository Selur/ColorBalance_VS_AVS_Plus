// ColorBalance - x86-64 row kernels, shared source of the AVX and AVX2 builds
//
// Included by cb_x86_avx.cpp (CB_X86_WIDE 0: 128-bit integer math, scalar
// table lookups, 256-bit float math) and cb_x86_avx2.cpp (CB_X86_WIDE 1:
// 256-bit integer math and gathered table lookups). Everything in here has
// internal linkage, so each build keeps its own copy.
//
// The integer math mirrors YUV16_to_RGB16 / RGB16_to_YUV16 in cb_core.cpp:
// 32-bit lanes are multiplied to 64-bit products in two passes (even and odd
// lanes), summed in 64 bits and shifted down by 16. All results fit in 32
// bits, so the low half of the logically shifted 64-bit lane equals the
// arithmetic shift of the scalar code.

namespace {

#if CB_X86_WIDE

typedef __m256i VI;
enum { kLanes = 8 };

inline VI Set32(int x) { return _mm256_set1_epi32(x); }
inline VI Set64(int x) { return _mm256_set1_epi64x(x); }
inline VI Zero() { return _mm256_setzero_si256(); }
inline VI Mul(VI a, VI b) { return _mm256_mul_epi32(a, b); }
inline VI Add64(VI a, VI b) { return _mm256_add_epi64(a, b); }
inline VI Add32(VI a, VI b) { return _mm256_add_epi32(a, b); }
inline VI Sub32(VI a, VI b) { return _mm256_sub_epi32(a, b); }
inline VI Odd(VI a) { return _mm256_srli_epi64(a, 32); }
inline VI Shr16(VI a) { return _mm256_srli_epi64(a, 16); }
inline VI Neg64(VI a) { return _mm256_cmpgt_epi64(_mm256_setzero_si256(), a); }
inline VI Min32(VI a, VI b) { return _mm256_min_epi32(a, b); }
inline VI Max32(VI a, VI b) { return _mm256_max_epi32(a, b); }
inline VI Shr32(VI a, int n) { return _mm256_srl_epi32(a, _mm_cvtsi32_si128(n)); }

// Even lanes from a, odd lanes from the even lanes of b.
inline VI Interleave(VI a, VI b)
{
	return _mm256_blend_epi32(a, _mm256_slli_epi64(b, 32), 0xAA);
}

inline VI Load(const uint16_t* p)
{
	return _mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)p));
}

// kLanes / 2 samples, each one repeated for two neighbouring lanes.
inline VI LoadDup(const uint16_t* p)
{
	const VI v = _mm256_cvtepu16_epi32(_mm_loadl_epi64((const __m128i*)p));
	return _mm256_permutevar8x32_epi32(v, _mm256_setr_epi32(0, 0, 1, 1, 2, 2, 3, 3));
}

// The gather reads 4 bytes per index; the tables carry two spare entries.
inline VI Lookup(const uint16_t* lut, VI idx)
{
	return _mm256_and_si256(_mm256_i32gather_epi32((const int*)lut, idx, 2),
							_mm256_set1_epi32(0xFFFF));
}

inline void Store(uint16_t* p, VI v)
{
	const VI t = _mm256_packus_epi32(v, v);
	_mm_storeu_si128((__m128i*)p, _mm256_castsi256_si128(_mm256_permute4x64_epi64(t, 0x08)));
}

// Stores the even lanes (kLanes / 2 samples).
inline void StoreEven(uint16_t* p, VI v)
{
	const VI t = _mm256_permutevar8x32_epi32(v, _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6));
	const __m128i s = _mm256_castsi256_si128(t);
	_mm_storel_epi64((__m128i*)p, _mm_packus_epi32(s, s));
}

#else // 128-bit integer math

typedef __m128i VI;
enum { kLanes = 4 };

inline VI Set32(int x) { return _mm_set1_epi32(x); }
inline VI Set64(int x) { return _mm_set1_epi64x(x); }
inline VI Zero() { return _mm_setzero_si128(); }
inline VI Mul(VI a, VI b) { return _mm_mul_epi32(a, b); }
inline VI Add64(VI a, VI b) { return _mm_add_epi64(a, b); }
inline VI Add32(VI a, VI b) { return _mm_add_epi32(a, b); }
inline VI Sub32(VI a, VI b) { return _mm_sub_epi32(a, b); }
inline VI Odd(VI a) { return _mm_srli_epi64(a, 32); }
inline VI Shr16(VI a) { return _mm_srli_epi64(a, 16); }
inline VI Neg64(VI a) { return _mm_cmpgt_epi64(_mm_setzero_si128(), a); }
inline VI Min32(VI a, VI b) { return _mm_min_epi32(a, b); }
inline VI Max32(VI a, VI b) { return _mm_max_epi32(a, b); }
inline VI Shr32(VI a, int n) { return _mm_srl_epi32(a, _mm_cvtsi32_si128(n)); }

inline VI Interleave(VI a, VI b)
{
	return _mm_blend_epi16(a, _mm_slli_epi64(b, 32), 0xCC);
}

inline VI Load(const uint16_t* p)
{
	return _mm_cvtepu16_epi32(_mm_loadl_epi64((const __m128i*)p));
}

inline VI LoadDup(const uint16_t* p)
{
	int x;
	memcpy(&x, p, 4);
	return _mm_shuffle_epi32(_mm_cvtepu16_epi32(_mm_cvtsi32_si128(x)), _MM_SHUFFLE(1, 1, 0, 0));
}

inline VI Lookup(const uint16_t* lut, VI idx)
{
	return _mm_setr_epi32(lut[_mm_extract_epi32(idx, 0)], lut[_mm_extract_epi32(idx, 1)],
						  lut[_mm_extract_epi32(idx, 2)], lut[_mm_extract_epi32(idx, 3)]);
}

inline void Store(uint16_t* p, VI v)
{
	_mm_storel_epi64((__m128i*)p, _mm_packus_epi32(v, v));
}

inline void StoreEven(uint16_t* p, VI v)
{
	const VI t = _mm_shuffle_epi32(v, _MM_SHUFFLE(2, 0, 2, 0));
	const int x = _mm_cvtsi128_si32(_mm_packus_epi32(t, t));
	memcpy(p, &x, 4);
}

#endif

inline VI Clamp(VI v, VI lo, VI hi) { return Min32(Max32(v, lo), hi); }

// (a + 32768) >> 16 for sums whose negative results are clamped to 0 anyway.
inline VI RoundPos(VI even, VI odd, VI round)
{
	return Interleave(Shr16(Add64(even, round)), Shr16(Add64(odd, round)));
}

// RoundShift16 of cb_core.h: round to nearest, ties away from zero.
inline VI RoundSigned(VI even, VI odd, VI round)
{
	return Interleave(Shr16(Add64(Add64(even, round), Neg64(even))),
					  Shr16(Add64(Add64(odd, round), Neg64(odd))));
}

struct Coefs {
	VI yc, rc, gd, ge, bd;
	VI yr, yg, yb, ur, ug, ub, vr, vg, vb;
	VI yoff, ymin, ymax, cmin, cmax;
	VI round, mid, zero, max16;
};

inline void LoadCoefs(Coefs& c, const CbConvInt& k)
{
	c.yc = Set64(k.yc); c.rc = Set64(k.rc); c.gd = Set64(k.gd);
	c.ge = Set64(k.ge); c.bd = Set64(k.bd);
	c.yr = Set64(k.yr); c.yg = Set64(k.yg); c.yb = Set64(k.yb);
	c.ur = Set64(k.ur); c.ug = Set64(k.ug); c.ub = Set64(k.ub);
	c.vr = Set64(k.vr); c.vg = Set64(k.vg); c.vb = Set64(k.vb);
	c.yoff = Set32(k.yoff);
	c.ymin = Set32(k.ymin); c.ymax = Set32(k.ymax);
	c.cmin = Set32(k.cmin); c.cmax = Set32(k.cmax);
	c.round = Set64(32768);
	c.mid = Set32(32768);
	c.zero = Zero();
	c.max16 = Set32(65535);
}

// kLanes pixels: y is the raw luma, d and e are the clamped chroma minus
// 32768. Returns the clamped output codes of every pixel.
inline void Pixels(const CbYuvRow* row, const Coefs& c, VI y, VI d, VI e,
				   VI& yo, VI& uo, VI& vo)
{
	const VI cl = Sub32(Clamp(y, c.ymin, c.ymax), c.yoff);
	const VI cl_o = Odd(cl), d_o = Odd(d), e_o = Odd(e);

	const VI ye = Mul(cl, c.yc), yo64 = Mul(cl_o, c.yc);
	VI r = RoundPos(Add64(ye, Mul(e, c.rc)), Add64(yo64, Mul(e_o, c.rc)), c.round);
	VI g = RoundPos(Add64(Add64(ye, Mul(d, c.gd)), Mul(e, c.ge)),
					Add64(Add64(yo64, Mul(d_o, c.gd)), Mul(e_o, c.ge)), c.round);
	VI b = RoundPos(Add64(ye, Mul(d, c.bd)), Add64(yo64, Mul(d_o, c.bd)), c.round);

	r = Lookup(row->lut_r, Clamp(r, c.zero, c.max16));
	g = Lookup(row->lut_g, Clamp(g, c.zero, c.max16));
	b = Lookup(row->lut_b, Clamp(b, c.zero, c.max16));
	const VI r_o = Odd(r), g_o = Odd(g), b_o = Odd(b);

	yo = RoundPos(Add64(Add64(Mul(r, c.yr), Mul(g, c.yg)), Mul(b, c.yb)),
				  Add64(Add64(Mul(r_o, c.yr), Mul(g_o, c.yg)), Mul(b_o, c.yb)), c.round);
	uo = RoundSigned(Add64(Add64(Mul(r, c.ur), Mul(g, c.ug)), Mul(b, c.ub)),
					 Add64(Add64(Mul(r_o, c.ur), Mul(g_o, c.ug)), Mul(b_o, c.ub)), c.round);
	vo = RoundSigned(Add64(Add64(Mul(r, c.vr), Mul(g, c.vg)), Mul(b, c.vb)),
					 Add64(Add64(Mul(r_o, c.vr), Mul(g_o, c.vg)), Mul(b_o, c.vb)), c.round);

	yo = Clamp(Add32(yo, c.yoff), c.ymin, c.ymax);
	uo = Clamp(Add32(uo, c.mid), c.cmin, c.cmax);
	vo = Clamp(Add32(vo, c.mid), c.cmin, c.cmax);
}

inline int YuvRow(const CbYuvRow* row)
{
	const int sub_w = row->sub_w;
	const int rows = row->rows;
	if (!sub_w && rows != 1) return 0;

	Coefs c;
	LoadCoefs(c, *row->cv);

	const int cstep = kLanes >> sub_w;
	const int shift = sub_w + rows - 1;
	const VI half = Set32(shift ? 1 << (shift - 1) : 0);

	int cx = 0;
	for (; cx + cstep <= row->chroma_count; cx += cstep) {
		const int lx = cx << sub_w;
		const VI u = sub_w ? LoadDup(row->u + cx) : Load(row->u + cx);
		const VI v = sub_w ? LoadDup(row->v + cx) : Load(row->v + cx);
		const VI d = Sub32(Clamp(u, c.cmin, c.cmax), c.mid);
		const VI e = Sub32(Clamp(v, c.cmin, c.cmax), c.mid);

		VI usum = c.zero, vsum = c.zero;
		for (int j = 0; j < rows; ++j) {
			VI yo, uo, vo;
			Pixels(row, c, Load(row->y[j] + lx), d, e, yo, uo, vo);
			if (row->write_luma)
				Store(row->dy[j] + lx, yo);
			usum = Add32(usum, uo);
			vsum = Add32(vsum, vo);
		}

		if (!sub_w) {
			Store(row->du + cx, usum);
			Store(row->dv + cx, vsum);
		} else {
			// Sum of each horizontal pair lands in the even lane.
			usum = Add32(usum, Odd(usum));
			vsum = Add32(vsum, Odd(vsum));
			StoreEven(row->du + cx, Shr32(Add32(usum, half), shift));
			StoreEven(row->dv + cx, Shr32(Add32(vsum, half), shift));
		}
	}
	return cx;
}

// ---------------------------------------------------------------------------
// Planar RGB: table lookups and the float HSL lightness preservation
// (PreserveLightness16 in cb_core.cpp, same operations in the same order)
// ---------------------------------------------------------------------------

inline __m256i Load8(const uint16_t* p)
{
#if CB_X86_WIDE
	return _mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)p));
#else
	const __m128i lo = _mm_cvtepu16_epi32(_mm_loadl_epi64((const __m128i*)p));
	const __m128i hi = _mm_cvtepu16_epi32(_mm_loadl_epi64((const __m128i*)(p + 4)));
	return _mm256_insertf128_si256(_mm256_castsi128_si256(lo), hi, 1);
#endif
}

inline __m256i Lookup8(const uint16_t* lut, __m256i idx)
{
#if CB_X86_WIDE
	return Lookup(lut, idx);
#else
	int32_t a[8];
	_mm256_storeu_si256((__m256i*)a, idx);
	for (int i = 0; i < 8; ++i)
		a[i] = lut[a[i]];
	return _mm256_loadu_si256((const __m256i*)a);
#endif
}

// Saturates to 0..65535 like the ClampInt of the scalar code.
inline void Store8(uint16_t* p, __m256i v)
{
	_mm_storeu_si128((__m128i*)p, _mm_packus_epi32(_mm256_castsi256_si128(v),
												   _mm256_extractf128_si256(v, 1)));
}

inline __m256 Select(__m256 mask, __m256 a, __m256 b) // mask ? a : b
{
	return _mm256_blendv_ps(b, a, mask);
}

inline __m256 Max3(__m256 a, __m256 b, __m256 c) { return _mm256_max_ps(_mm256_max_ps(a, b), c); }
inline __m256 Min3(__m256 a, __m256 b, __m256 c) { return _mm256_min_ps(_mm256_min_ps(a, b), c); }

inline __m256 HueToRgb(__m256 p, __m256 q, __m256 t)
{
	const __m256 one = _mm256_set1_ps(1.0f);
	const __m256 six = _mm256_set1_ps(6.0f);
	const __m256 twothirds = _mm256_set1_ps(2.0f / 3.0f);
	t = Select(_mm256_cmp_ps(t, _mm256_setzero_ps(), _CMP_LT_OQ), _mm256_add_ps(t, one), t);
	t = Select(_mm256_cmp_ps(t, one, _CMP_GT_OQ), _mm256_sub_ps(t, one), t);
	const __m256 qp = _mm256_sub_ps(q, p);
	const __m256 rise = _mm256_add_ps(p, _mm256_mul_ps(_mm256_mul_ps(qp, six), t));
	const __m256 fall = _mm256_add_ps(p, _mm256_mul_ps(_mm256_mul_ps(qp, _mm256_sub_ps(twothirds, t)), six));
	__m256 res = Select(_mm256_cmp_ps(t, twothirds, _CMP_LT_OQ), fall, p);
	res = Select(_mm256_cmp_ps(t, _mm256_set1_ps(0.5f), _CMP_LT_OQ), q, res);
	return Select(_mm256_cmp_ps(t, _mm256_set1_ps(1.0f / 6.0f), _CMP_LT_OQ), rise, res);
}

inline __m256 ToCode(__m256 x) // Clamp01(x) * 65535
{
	x = _mm256_min_ps(_mm256_max_ps(x, _mm256_setzero_ps()), _mm256_set1_ps(1.0f));
	return _mm256_mul_ps(x, _mm256_set1_ps(65535.0f));
}

inline int RgbRow(const CbRgbRow* row)
{
	// Without lightness preservation the row is three table lookups per
	// pixel, which the scalar loop does just as well.
	if (!row->keep_luma) return 0;

	const __m256 inv = _mm256_set1_ps(1.0f / 65535.0f);
	const __m256 zero = _mm256_setzero_ps();
	const __m256 half = _mm256_set1_ps(0.5f);
	const __m256 one = _mm256_set1_ps(1.0f);
	const __m256 two = _mm256_set1_ps(2.0f);
	const __m256 four = _mm256_set1_ps(4.0f);
	const __m256 six = _mm256_set1_ps(6.0f);
	const __m256 sixth = _mm256_set1_ps(1.0f / 6.0f);
	const __m256 third = _mm256_set1_ps(1.0f / 3.0f);
	const __m256 scale = _mm256_set1_ps(65535.0f);

	int x = 0;
	for (; x + 8 <= row->width; x += 8) {
		const __m256i sr = Load8(row->src[0] + x);
		const __m256i sg = Load8(row->src[1] + x);
		const __m256i sb = Load8(row->src[2] + x);
		const __m256i nr = Lookup8(row->lut_r, sr);
		const __m256i ng = Lookup8(row->lut_g, sg);
		const __m256i nb = Lookup8(row->lut_b, sb);

		// Original lightness.
		const __m256 ro = _mm256_mul_ps(_mm256_cvtepi32_ps(sr), inv);
		const __m256 go = _mm256_mul_ps(_mm256_cvtepi32_ps(sg), inv);
		const __m256 bo = _mm256_mul_ps(_mm256_cvtepi32_ps(sb), inv);
		const __m256 l = _mm256_mul_ps(half, _mm256_add_ps(Max3(ro, go, bo), Min3(ro, go, bo)));

		// Hue and saturation of the adjusted pixel.
		const __m256 rn = _mm256_mul_ps(_mm256_cvtepi32_ps(nr), inv);
		const __m256 gn = _mm256_mul_ps(_mm256_cvtepi32_ps(ng), inv);
		const __m256 bn = _mm256_mul_ps(_mm256_cvtepi32_ps(nb), inv);
		const __m256 max_n = Max3(rn, gn, bn);
		const __m256 min_n = Min3(rn, gn, bn);
		const __m256 d = _mm256_sub_ps(max_n, min_n);
		const __m256 gray = _mm256_cmp_ps(d, zero, _CMP_LE_OQ);

		const __m256 sum = _mm256_add_ps(max_n, min_n);
		const __m256 l_new = _mm256_mul_ps(half, sum);
		const __m256 s = Select(_mm256_cmp_ps(l_new, half, _CMP_LE_OQ),
								_mm256_div_ps(d, sum),
								_mm256_div_ps(d, _mm256_sub_ps(_mm256_sub_ps(two, max_n), min_n)));

		const __m256 hr = _mm256_add_ps(_mm256_div_ps(_mm256_sub_ps(gn, bn), d),
										_mm256_and_ps(_mm256_cmp_ps(gn, bn, _CMP_LT_OQ), six));
		const __m256 hg = _mm256_add_ps(_mm256_div_ps(_mm256_sub_ps(bn, rn), d), two);
		const __m256 hb = _mm256_add_ps(_mm256_div_ps(_mm256_sub_ps(rn, gn), d), four);
		__m256 h = Select(_mm256_cmp_ps(max_n, gn, _CMP_EQ_OQ), hg, hb);
		h = Select(_mm256_cmp_ps(max_n, rn, _CMP_EQ_OQ), hr, h);
		h = _mm256_mul_ps(h, sixth);

		// Rebuild RGB with the original lightness.
		const __m256 q = Select(_mm256_cmp_ps(l, half, _CMP_LT_OQ),
								_mm256_mul_ps(l, _mm256_add_ps(one, s)),
								_mm256_sub_ps(_mm256_add_ps(l, s), _mm256_mul_ps(l, s)));
		const __m256 p = _mm256_sub_ps(_mm256_mul_ps(two, l), q);

		const __m256 lcode = _mm256_mul_ps(l, scale);
		const __m256 fr = Select(gray, lcode, ToCode(HueToRgb(p, q, _mm256_add_ps(h, third))));
		const __m256 fg = Select(gray, lcode, ToCode(HueToRgb(p, q, h)));
		const __m256 fb = Select(gray, lcode, ToCode(HueToRgb(p, q, _mm256_sub_ps(h, third))));

		Store8(row->dst[0] + x, _mm256_cvtps_epi32(fr));
		Store8(row->dst[1] + x, _mm256_cvtps_epi32(fg));
		Store8(row->dst[2] + x, _mm256_cvtps_epi32(fb));
	}
	return x;
}

} // namespace
