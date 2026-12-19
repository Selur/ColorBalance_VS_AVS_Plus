// ColorBalance - core test without a host application
//
// Runs random 16-bit frames of every supported layout through the scalar code
// and through every SIMD level the CPU offers and requires identical output,
// including the bytes outside the picture. The digest of the scalar output is
// compared with a fixed value, so every platform and compiler has to produce
// the same pixels.
//
//   test_core           run the checks (exit code 1 on failure)
//   test_core --bench   additionally time each level on 1920x1080 frames

#include "cb_core.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {

const uint64_t kExpectedDigest = 0xC4BFA4003B67840BULL; // digest of the scalar output of all cases

struct Rng {
	uint64_t s;
	explicit Rng(uint64_t seed) : s(seed) {}
	uint32_t next()
	{
		s ^= s << 13; s ^= s >> 7; s ^= s << 17;
		return (uint32_t)(s >> 16);
	}
};

struct Frame {
	int w[3], h[3], stride[3];
	std::vector<uint16_t> p[3];

	void alloc(int width, int height, int sub_w, int sub_h, bool yuv)
	{
		for (int i = 0; i < 3; ++i) {
			const bool chroma = yuv && i > 0;
			w[i] = chroma ? (width + (1 << sub_w) - 1) >> sub_w : width;
			h[i] = chroma ? (height + (1 << sub_h) - 1) >> sub_h : height;
			stride[i] = w[i] + 5 + i; // odd padding: catches writes past the row
			p[i].assign((size_t)stride[i] * h[i], 0xABCD);
		}
	}
};

// mode 0: uniform noise, 1: near-gray pixels, 2: code range edges
void Fill(Frame& f, Rng& rng, int mode, bool yuv)
{
	static const uint16_t edges[] = { 0, 1, 255, 256, 4095, 4096, 4097, 32767, 32768,
									  32769, 60160, 60161, 61440, 61441, 65534, 65535 };
	for (int i = 0; i < 3; ++i)
		for (int y = 0; y < f.h[i]; ++y)
			for (int x = 0; x < f.w[i]; ++x) {
				uint16_t v;
				if (mode == 2)
					v = edges[rng.next() % (sizeof(edges) / sizeof(edges[0]))];
				else if (mode == 1 && yuv && i > 0)
					v = (uint16_t)(32768 - 300 + (int)(rng.next() % 601));
				else
					v = (uint16_t)rng.next();
				f.p[i][(size_t)y * f.stride[i] + x] = v;
			}
	if (mode == 1 && !yuv) {
		// Gray and almost gray RGB pixels reach the achromatic branch.
		for (int y = 0; y < f.h[0]; ++y)
			for (int x = 0; x < f.w[0]; ++x) {
				const size_t o = (size_t)y * f.stride[0] + x;
				const size_t o1 = (size_t)y * f.stride[1] + x;
				const size_t o2 = (size_t)y * f.stride[2] + x;
				const uint16_t g = f.p[0][o];
				const uint32_t r = rng.next();
				f.p[1][o1] = (r & 3) ? g : (uint16_t)(g ^ 1);
				f.p[2][o2] = (r & 12) ? g : (uint16_t)(g ^ 2);
			}
	}
}

struct Layout { const char* name; bool yuv; int sub_w, sub_h; };
const Layout kLayouts[] = {
	{ "YUV444", true, 0, 0 }, { "YUV422", true, 1, 0 }, { "YUV420", true, 1, 1 },
	{ "RGB", false, 0, 0 }
};

struct ParamSet { double v[9]; bool gimp; };
const ParamSet kParams[] = {
	{ { 0, 0, 0, 0, 0, 0, 0, 0, 0 }, true },
	{ { 0, 0, 0, 50, 0, 0, 0, 0, 0 }, true },
	{ { 30, -20, 10, -40, 60, -15, 25, -35, 45 }, true },
	{ { -100, 100, -100, 100, -100, 100, -100, 100, -100 }, false },
	{ { 12.5, 0, -7.25, 0, 33.3, 0, -66.6, 0, 99.9 }, false }
};

std::unique_ptr<ColorBalanceCore> MakeCore(const ParamSet& ps, bool keep_luma, int opt)
{
	CoreParams cp;
	for (int i = 0; i < 3; ++i) {
		cp.cyan_red[i] = ps.v[i * 3];
		cp.magenta_green[i] = ps.v[i * 3 + 1];
		cp.yellow_blue[i] = ps.v[i * 3 + 2];
	}
	cp.keep_luma = keep_luma;
	cp.like_gimp = ps.gimp;
	cp.requested_matrix = MATRIX_AUTO;
	cp.requested_range = RANGE_AUTO;
	cp.opt = opt;
	std::unique_ptr<ColorBalanceCore> core(new ColorBalanceCore());
	core->Init(cp);
	return core;
}

void Run(const ColorBalanceCore& core, const Layout& l, const Frame& src, Frame& dst,
		 int matrix, bool limited)
{
	PlaneRO in[3];
	PlaneRW out[3];
	for (int i = 0; i < 3; ++i) {
		in[i].ptr = src.p[i].data(); in[i].stride = src.stride[i];
		out[i].ptr = dst.p[i].data(); out[i].stride = dst.stride[i];
	}
	if (l.yuv)
		core.ProcessYUV(in, out, src.w[0], src.h[0], src.w[1], src.h[1],
						l.sub_w, l.sub_h, core.GetConversion(matrix, limited));
	else
		core.ProcessPlanarRGB(in, out, src.w[0], src.h[0]);
}

uint64_t Fnv(uint64_t h, const Frame& f)
{
	for (int i = 0; i < 3; ++i)
		for (uint16_t v : f.p[i]) {
			h = (h ^ (v & 0xFF)) * 0x100000001B3ULL;
			h = (h ^ (v >> 8)) * 0x100000001B3ULL;
		}
	return h;
}

bool Same(const Frame& a, const Frame& b)
{
	for (int i = 0; i < 3; ++i)
		if (a.p[i] != b.p[i]) return false;
	return true;
}

} // namespace

int main(int argc, char** argv)
{
	const bool bench = argc > 1 && strcmp(argv[1], "--bench") == 0;

	// SIMD levels this CPU offers, without duplicates.
	std::vector<int> levels;
	std::vector<const char*> names;
	for (int opt = CB_OPT_AVX; opt <= CB_OPT_AVX2; ++opt) {
		const char* name = CbSelectKernels(opt)->name;
		bool known = strcmp(name, "C") == 0;
		for (const char* n : names) known = known || strcmp(n, name) == 0;
		if (!known) { levels.push_back(opt); names.push_back(name); }
	}
	printf("SIMD levels:");
	for (const char* n : names) printf(" %s", n);
	printf("%s\n", names.empty() ? " none (scalar only)" : "");
	printf("auto selects: %s\n", CbSelectKernels(CB_OPT_AUTO)->name);

	const int sizes[][2] = { { 64, 48 }, { 67, 45 }, { 7, 3 }, { 1, 1 }, { 33, 2 } };
	int failures = 0, cases = 0;
	uint64_t digest = 0xCBF29CE484222325ULL;
	Rng rng(0x9E3779B97F4A7C15ULL);

	for (const ParamSet& ps : kParams)
		for (int keep = 0; keep < 2; ++keep) {
			std::unique_ptr<ColorBalanceCore> ref = MakeCore(ps, keep != 0, CB_OPT_C);
			std::vector<std::unique_ptr<ColorBalanceCore>> simd;
			for (int opt : levels) simd.push_back(MakeCore(ps, keep != 0, opt));

			for (const Layout& l : kLayouts)
				for (const auto& size : sizes)
					for (int mode = 0; mode < 3; ++mode)
						for (int conv = 0; conv < (l.yuv ? 6 : 1); ++conv) {
							Frame src, expect;
							src.alloc(size[0], size[1], l.sub_w, l.sub_h, l.yuv);
							expect.alloc(size[0], size[1], l.sub_w, l.sub_h, l.yuv);
							Fill(src, rng, mode, l.yuv);
							Run(*ref, l, src, expect, conv / 2, (conv & 1) == 0);
							digest = Fnv(digest, expect);
							++cases;
							for (size_t i = 0; i < simd.size(); ++i) {
								Frame got;
								got.alloc(size[0], size[1], l.sub_w, l.sub_h, l.yuv);
								Run(*simd[i], l, src, got, conv / 2, (conv & 1) == 0);
								if (!Same(expect, got)) {
									++failures;
									printf("FAIL %s: %s %dx%d keep_luma=%d mode=%d conv=%d\n",
										   names[i], l.name, size[0], size[1], keep, mode, conv);
								}
							}
						}
		}

	printf("%d cases, scalar digest %016llx\n", cases, (unsigned long long)digest);
	if (kExpectedDigest && digest != kExpectedDigest) {
		++failures;
		printf("FAIL: scalar digest differs from the reference %016llx\n",
			   (unsigned long long)kExpectedDigest);
	}

	if (bench) {
		const int W = 1920, H = 1080, frames = 20;
		std::vector<int> all(1, (int)CB_OPT_C);
		all.insert(all.end(), levels.begin(), levels.end());
		for (const Layout& l : kLayouts)
			for (int keep = 1; keep >= 0; --keep) {
				Frame src, dst;
				src.alloc(W, H, l.sub_w, l.sub_h, l.yuv);
				dst.alloc(W, H, l.sub_w, l.sub_h, l.yuv);
				Fill(src, rng, 0, l.yuv);
				double base = 0;
				for (int opt : all) {
					std::unique_ptr<ColorBalanceCore> core = MakeCore(kParams[2], keep != 0, opt);
					Run(*core, l, src, dst, MATRIX_709, true);
					const auto t0 = std::chrono::steady_clock::now();
					for (int i = 0; i < frames; ++i)
						Run(*core, l, src, dst, MATRIX_709, true);
					const double ms = std::chrono::duration<double, std::milli>(
						std::chrono::steady_clock::now() - t0).count() / frames;
					if (opt == CB_OPT_C) base = ms;
					printf("%-6s keep_luma=%d %-4s %7.2f ms/frame  %6.1f fps  x%.2f\n",
						   l.name, keep, core->simd_name(), ms, 1000.0 / ms, base / ms);
				}
			}
	}

	printf(failures ? "FAILED (%d)\n" : "ok\n", failures);
	return failures ? 1 : 0;
}
