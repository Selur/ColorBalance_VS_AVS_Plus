// ColorBalance - AVX row kernels (compiled with -mavx or /arch:AVX)

#if defined(__x86_64__) || defined(_M_X64)

#include "cb_simd.h"

#include <string.h>
#include <immintrin.h>

#define CB_X86_WIDE 0
#include "cb_x86_kernel.inl"

int CbYuvRowAvx(const CbYuvRow* row) { return YuvRow(row); }
int CbRgbRowAvx(const CbRgbRow* row) { return RgbRow(row); }

#endif
