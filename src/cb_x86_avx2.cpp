// ColorBalance - AVX2 row kernels (compiled with -mavx2 or /arch:AVX2)

#if defined(__x86_64__) || defined(_M_X64)

#include "cb_simd.h"

#include <string.h>
#include <immintrin.h>

#define CB_X86_WIDE 1
#include "cb_x86_kernel.inl"

int CbYuvRowAvx2(const CbYuvRow* row) { return YuvRow(row); }
int CbRgbRowAvx2(const CbRgbRow* row) { return RgbRow(row); }

#endif
