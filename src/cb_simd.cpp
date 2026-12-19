// ColorBalance - CPU detection and kernel selection (see cb_simd.h)

#include "cb_simd.h"

#if defined(__x86_64__) || defined(_M_X64)

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#include <immintrin.h>

// Level the CPU and the operating system support: 0 = none, 1 = AVX, 2 = AVX2.
static int DetectX86Level()
{
	int info[4];
	__cpuid(info, 0);
	const int max_leaf = info[0];
	if (max_leaf < 1) return 0;
	__cpuid(info, 1);
	const bool osxsave = (info[2] & (1 << 27)) != 0;
	const bool avx = (info[2] & (1 << 28)) != 0;
	if (!osxsave || !avx) return 0;
	if ((_xgetbv(0) & 0x6) != 0x6) return 0; // XMM and YMM state enabled
	if (max_leaf < 7) return 1;
	__cpuidex(info, 7, 0);
	return (info[1] & (1 << 5)) ? 2 : 1;
}
#else
static int DetectX86Level()
{
	__builtin_cpu_init();
	if (__builtin_cpu_supports("avx2")) return 2;
	if (__builtin_cpu_supports("avx")) return 1;
	return 0;
}
#endif

static const CbKernels kScalar = { "C", 0, 0 };
static const CbKernels kAvx = { "AVX", CbYuvRowAvx, CbRgbRowAvx };
static const CbKernels kAvx2 = { "AVX2", CbYuvRowAvx2, CbRgbRowAvx2 };

const CbKernels* CbSelectKernels(int opt)
{
	static const int level = DetectX86Level();
	int want = 2;
	if (opt == CB_OPT_C) want = 0;
	else if (opt == CB_OPT_AVX) want = 1;
	if (want > level) want = level;
	return want == 2 ? &kAvx2 : (want == 1 ? &kAvx : &kScalar);
}

#elif defined(__aarch64__) || defined(_M_ARM64)

static const CbKernels kScalar = { "C", 0, 0 };
static const CbKernels kNeon = { "NEON", CbYuvRowNeon, CbRgbRowNeon };

const CbKernels* CbSelectKernels(int opt)
{
	return opt == CB_OPT_C ? &kScalar : &kNeon;
}

#else

static const CbKernels kScalar = { "C", 0, 0 };

const CbKernels* CbSelectKernels(int)
{
	return &kScalar;
}

#endif
