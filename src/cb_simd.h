// ColorBalance - SIMD row kernels (x86-64: AVX, AVX2; AArch64: NEON)
//
// Every kernel reproduces the scalar loops in cb_core.cpp bit for bit. A
// kernel handles as many whole vectors as fit and returns how many samples it
// produced; the caller finishes the row with the scalar code.
//
// This header is included by translation units that are compiled with
// -mavx/-mavx2 (/arch:AVX, /arch:AVX2). It must stay free of inline functions
// and C++ library headers: the linker would otherwise be free to keep the
// AVX-encoded copy of such a function for the whole binary.

#ifndef CB_SIMD_H
#define CB_SIMD_H

#include <stdint.h>
#include <stddef.h>

enum CbOpt {
	CB_OPT_AUTO = 0, // best level the CPU supports
	CB_OPT_C    = 1, // scalar reference
	CB_OPT_AVX  = 2, // x86-64 (AArch64: NEON)
	CB_OPT_AVX2 = 3  // x86-64 (AArch64: NEON)
};

// 16.16 fixed-point coefficients of one matrix/range pair as 32-bit values,
// plus the clamping limits of the 16-bit code range.
struct CbConvInt {
	int32_t yc, rc, gd, ge, bd;   // YUV -> RGB
	int32_t yr, yg, yb;           // RGB -> Y
	int32_t ur, ug, ub;           // RGB -> Cb
	int32_t vr, vg, vb;           // RGB -> Cr
	int32_t yoff;                 // 4096 (limited) or 0 (full)
	int32_t ymin, ymax, cmin, cmax;
};

// One chroma row of a YUV frame together with the luma rows it covers.
struct CbYuvRow {
	const uint16_t* lut_r;
	const uint16_t* lut_g;
	const uint16_t* lut_b;
	const CbConvInt* cv;
	const uint16_t* y[2];   // luma rows; y[1] is only used when rows == 2
	const uint16_t* u;
	const uint16_t* v;
	uint16_t* dy[2];
	uint16_t* du;
	uint16_t* dv;
	int sub_w;              // 0 or 1: horizontal chroma subsampling shift
	int rows;               // 1 or 2: luma rows per chroma row
	int write_luma;         // 0: luma is copied by the caller (keep_luma)
	int chroma_count;       // chroma samples whose luma block is complete
};

// One row of a planar RGB frame.
struct CbRgbRow {
	const uint16_t* lut_r;
	const uint16_t* lut_g;
	const uint16_t* lut_b;
	const uint16_t* src[3];
	uint16_t* dst[3];
	int width;
	int keep_luma;
};

// Return the number of chroma samples (YUV) or pixels (RGB) written.
typedef int (*CbYuvRowFn)(const CbYuvRow* row);
typedef int (*CbRgbRowFn)(const CbRgbRow* row);

struct CbKernels {
	const char* name;
	CbYuvRowFn yuv_row;   // may be null: scalar only
	CbRgbRowFn rgb_row;   // may be null: scalar only
};

// Kernels for the requested CbOpt level, lowered to what the CPU supports.
const CbKernels* CbSelectKernels(int opt);

#if defined(__x86_64__) || defined(_M_X64)
int CbYuvRowAvx(const CbYuvRow* row);
int CbRgbRowAvx(const CbRgbRow* row);
int CbYuvRowAvx2(const CbYuvRow* row);
int CbRgbRowAvx2(const CbRgbRow* row);
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
int CbYuvRowNeon(const CbYuvRow* row);
int CbRgbRowNeon(const CbRgbRow* row);
#endif

#endif // CB_SIMD_H
