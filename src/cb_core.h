// ColorBalance - host-independent 16-bit processing core
//
// Shared by the AviSynth+ front end (cb_avs.cpp) and the VapourSynth front end
// (cb_vs.cpp). Contains the matrix/fixed-point engine, the 16-bit LUT builder,
// the HSL lightness preservation and the stride-based pixel loops. It depends
// only on the C++ standard library, never on AviSynth+ or VapourSynth APIs.

#ifndef CB_CORE_H
#define CB_CORE_H

#include <stdint.h>
#include <stddef.h>
#include <string>

#include "cb_simd.h"

enum MatrixId { MATRIX_601 = 0, MATRIX_709 = 1, MATRIX_2020 = 2, MATRIX_AUTO = 3 };
enum RangeMode { RANGE_LIMITED = 0, RANGE_FULL = 1, RANGE_AUTO = 2 };

// Simple plane descriptors: strides are counted in uint16_t elements.
struct PlaneRO { const uint16_t* ptr; ptrdiff_t stride; };
struct PlaneRW { uint16_t* ptr;       ptrdiff_t stride; };

// ITU-R constants (non-constant luminance Y'CbCr matrix):
//   BT.601-7: Kr=0.2990, Kg=0.5870, Kb=0.1140
//   BT.709-6: Kr=0.2126, Kg=0.7152, Kb=0.0722
//   BT.2020-2 (NCL): Kr=0.2627, Kg=0.6780, Kb=0.0593
struct MatrixParams { double kr, kg, kb; };

extern const MatrixParams kMatrixParams[3];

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

Conversion MakeConversion(const MatrixParams& m, bool limited);

inline int ClampInt(int v, int lo, int hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

// Round-to-nearest (ties away from zero) arithmetic shift by 16.
inline int RoundShift16(int64_t v)
{
	return (int)(v >= 0 ? (v + 32768) >> 16 : -(((-v) + 32768) >> 16));
}

void YUV16_to_RGB16(int y, int u, int v, const Conversion& cv,
					int& r, int& g, int& b);
void RGB16_to_YUV16(int r, int g, int b, const Conversion& cv,
					int& y, int& u, int& v);

// Preserve the original HSL lightness L. r/g/b are the adjusted values
// (in/out); orig_r/orig_g/orig_b are the source pixel.
void PreserveLightness16(int orig_r, int orig_g, int orig_b,
						 int& r, int& g, int& b);

// Tolerant, explicit parameter parsing. On failure returns false and stores a
// complete "ColorBalance: ..." message in err.
bool ParseMatrixMode(const char* s, int& out, std::string& err);
bool ParseRangeMode(const char* s, int& out, std::string& err);
bool ParseCurveMode(const char* s, bool& out, std::string& err);

struct CoreParams {
	double cyan_red[3];
	double magenta_green[3];
	double yellow_blue[3];
	bool keep_luma;
	bool like_gimp;
	int requested_matrix;   // MatrixId
	int requested_range;    // RangeMode
	int opt = 0;            // CbOpt: 0 = best SIMD level, 1 = scalar
};

class ColorBalanceCore {
public:
	ColorBalanceCore();
	void Init(const CoreParams& params);

	const Conversion& GetConversion(int matrix_id, bool limited) const
	{
		return conversions_[matrix_id][limited ? 0 : 1];
	}

	// Generic YUV loop. Works for 4:4:4 (subW=0, subH=0), 4:2:2 (1,0) and
	// 4:2:0 (1,1). yWidth/yHeight are the luma plane dimensions,
	// chromaWidth/chromaHeight the chroma plane dimensions.
	void ProcessYUV(const PlaneRO yuv[3], const PlaneRW out[3],
					int yWidth, int yHeight,
					int chromaWidth, int chromaHeight,
					int subSamplingW, int subSamplingH,
					const Conversion& cv) const;

	// Planar RGB (3 planes: R, G, B). Alpha is handled by the front ends.
	void ProcessPlanarRGB(const PlaneRO rgb[3], const PlaneRW out[3],
						  int width, int height) const;

	bool keep_luma() const { return preserve_luminosity_; }
	bool like_gimp() const { return like_gimp_; }
	int requested_matrix() const { return requested_matrix_; }
	int requested_range() const { return requested_range_; }
	// Name of the row kernels in use: "C", "AVX", "AVX2" or "NEON".
	const char* simd_name() const { return kernels_->name; }

private:
	void Create16BitLookupTables(const CoreParams& params);
	void YuvBlocksScalar(const PlaneRO yuv[3], const PlaneRW out[3],
						 int cy, int baseY, int cxBegin, int cxEnd, int rows,
						 int yWidth, int blockW, const Conversion& cv) const;

	bool preserve_luminosity_;
	bool like_gimp_;
	int requested_matrix_;
	int requested_range_;

	Conversion conversions_[3][2]; // [matrix][0=limited, 1=full], built once
	CbConvInt conv_int_[3][2];     // the same coefficients for the SIMD kernels
	const CbKernels* kernels_;

	// 16-bit lookup tables (3 x 128 KB; full 16-bit results, no truncation)
	uint16_t r16_lookup_[65536];
	uint16_t g16_lookup_[65536];
	uint16_t b16_lookup_[65536];
	uint16_t lookup_pad_[2];       // gathered loads read 4 bytes per entry
};

#endif // CB_CORE_H
