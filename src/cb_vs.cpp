// ColorBalance - VapourSynth R4 front end
//
// Thin wrapper around cb_core. Accepts 8-16 bit integer planar YUV420/422/444
// and RGB clips, uses the built-in resize plugin (Point) to normalize to
// 16-bit and optionally back to the original bit depth, and exports
// VapourSynthPluginInit2. The 16-bit pixel loops are shared bit-for-bit with
// the AviSynth+ front end.

#if !defined(CB_ENABLE_VS) || CB_ENABLE_VS

#include <VapourSynth4.h>
#include <VSHelper4.h>

#include "cb_core.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace {

// ---------------------------------------------------------------------------
// Per-frame property resolution
// ---------------------------------------------------------------------------

bool GetIntProp(const VSMap* props, const char* key, int64_t& value,
                const VSAPI* vsapi)
{
    int err = 0;
    const int64_t v = vsapi->mapGetInt(props, key, 0, &err);
    if (err) return false;
    value = v;
    return true;
}

int ResolveMatrixId(const ColorBalanceCore& core, const VSMap* props,
                    const VSAPI* vsapi, std::string& err)
{
    if (core.requested_matrix() != MATRIX_AUTO) return core.requested_matrix();

    int64_t m = 0;
    if (GetIntProp(props, "_Matrix", m, vsapi)) {
        switch (m) {
        case 1: return MATRIX_709;
        case 5:
        case 6: return MATRIX_601;
        case 9: return MATRIX_2020;
        case 2: // Unspecified (common with ffms2/LSMASH): BT.709 fallback.
            return MATRIX_709;
        default:
            err = "ColorBalance: unsupported frame property _Matrix=" +
                  std::to_string((long long)m) +
                  " for matrix=\"auto\" (supported: 1=BT.709, 2=unspecified, "
                  "5/6=BT.601, 9=BT.2020nc)";
            return MATRIX_601;
        }
    }
    // Property absent: BT.709 fallback.
    return MATRIX_709;
}

bool ResolveLimited(const ColorBalanceCore& core, const VSMap* props,
                    const VSAPI* vsapi, std::string& err)
{
    if (core.requested_range() == RANGE_LIMITED) return true;
    if (core.requested_range() == RANGE_FULL) return false;

    int64_t r = 0;
    if (GetIntProp(props, "_ColorRange", r, vsapi)) {
        if (r == 0) return false; // full range
        if (r == 1) return true;  // limited/TV range
        err = "ColorBalance: unsupported frame property _ColorRange=" +
              std::to_string((long long)r) +
              " for range=\"auto\" (supported: 0=full, 1=limited)";
        return true;
    }
    // Property absent: fall back to the legacy coring default/parameter.
    return core.fallback_coring();
}

// ---------------------------------------------------------------------------
// Filter instance
// ---------------------------------------------------------------------------

struct ColorBalanceData {
    VSNode* node;
    VSVideoInfo outVi;   // always 16-bit integer, same dimensions/fps/frames
    ColorBalanceCore core;
};

const char* DitherName(int dither)
{
    switch (dither) {
    case 0: return "none";
    case 1: return "ordered";
    default: return "error_diffusion";
    }
}

struct FrameGuard {
    const VSAPI* vsapi;
    const VSFrame* frame;
    FrameGuard(const VSAPI* api, const VSFrame* f) : vsapi(api), frame(f) {}
    ~FrameGuard() { if (frame) vsapi->freeFrame(frame); }
    FrameGuard(const FrameGuard&) = delete;
    FrameGuard& operator=(const FrameGuard&) = delete;
    const VSFrame* get() const { return frame; }
    VSFrame* getWritable() const { return const_cast<VSFrame*>(frame); }
    const VSFrame* release() { const VSFrame* f = frame; frame = nullptr; return f; }
};

const VSFrame* VS_CC ColorBalanceGetFrame(
    int n, int activationReason, void* instanceData, void** frameData,
    VSFrameContext* frameCtx, VSCore* core, const VSAPI* vsapi)
{
    (void)frameData;
    ColorBalanceData* d = static_cast<ColorBalanceData*>(instanceData);

    if (activationReason == arInitial) {
        vsapi->requestFrameFilter(n, d->node, frameCtx);
        return nullptr;
    }
    if (activationReason != arAllFramesReady) {
        return nullptr;
    }

    FrameGuard src(vsapi, vsapi->getFrameFilter(n, d->node, frameCtx));
    if (!src.get()) return nullptr;

    try {
        const VSVideoFormat& fmt = d->outVi.format;
        const bool isYuv = fmt.colorFamily == cfYUV;
        int matrixId = MATRIX_709;
        bool limited = true;

        if (isYuv) {
            std::string err;
            const VSMap* props = vsapi->getFramePropertiesRO(src.get());
            matrixId = ResolveMatrixId(d->core, props, vsapi, err);
            if (!err.empty()) {
                vsapi->setFilterError(err.c_str(), frameCtx);
                return nullptr;
            }
            limited = ResolveLimited(d->core, props, vsapi, err);
            if (!err.empty()) {
                vsapi->setFilterError(err.c_str(), frameCtx);
                return nullptr;
            }
        }

        const int width = vsapi->getFrameWidth(src.get(), 0);
        const int height = vsapi->getFrameHeight(src.get(), 0);
        FrameGuard dst(vsapi, vsapi->newVideoFrame(&fmt, width, height,
                                                   src.get(), core));
        if (!dst.get()) {
            vsapi->setFilterError("ColorBalance: failed to allocate output frame",
                                  frameCtx);
            return nullptr;
        }

        if (isYuv) {
            PlaneRO in[3];
            PlaneRW out[3];
            for (int p = 0; p < 3; ++p) {
                in[p].ptr = reinterpret_cast<const uint16_t*>(
                    vsapi->getReadPtr(src.get(), p));
                in[p].stride = vsapi->getStride(src.get(), p) / 2;
                out[p].ptr = reinterpret_cast<uint16_t*>(
                    vsapi->getWritePtr(dst.getWritable(), p));
                out[p].stride = vsapi->getStride(dst.get(), p) / 2;
            }
            const int yW = vsapi->getFrameWidth(src.get(), 0);
            const int yH = vsapi->getFrameHeight(src.get(), 0);
            const int cW = vsapi->getFrameWidth(src.get(), 1);
            const int cH = vsapi->getFrameHeight(src.get(), 1);
            const Conversion& cv = d->core.GetConversion(matrixId, limited);
            d->core.ProcessYUV(in, out, yW, yH, cW, cH,
                               fmt.subSamplingW, fmt.subSamplingH, cv);
        } else {
            // VapourSynth stores RGB planes as R, G, B (plane 0 = R, 1 = G,
            // 2 = B), matching the core's R, G, B plane array order.
            PlaneRO in[3];
            PlaneRW out[3];
            for (int p = 0; p < 3; ++p) {
                in[p].ptr = reinterpret_cast<const uint16_t*>(
                    vsapi->getReadPtr(src.get(), p));
                in[p].stride = vsapi->getStride(src.get(), p) / 2;
                out[p].ptr = reinterpret_cast<uint16_t*>(
                    vsapi->getWritePtr(dst.getWritable(), p));
                out[p].stride = vsapi->getStride(dst.get(), p) / 2;
            }
            d->core.ProcessPlanarRGB(in, out, width, height);
        }

        return dst.release();
    } catch (const std::exception& e) {
        vsapi->setFilterError((std::string("ColorBalance: frame processing failed: ") +
                               e.what()).c_str(), frameCtx);
        return nullptr;
    } catch (...) {
        vsapi->setFilterError("ColorBalance: frame processing failed", frameCtx);
        return nullptr;
    }
}

void VS_CC ColorBalanceFree(void* instanceData, VSCore* core, const VSAPI* vsapi)
{
    (void)core;
    ColorBalanceData* d = static_cast<ColorBalanceData*>(instanceData);
    if (!d) return;
    if (d->node) vsapi->freeNode(d->node);
    delete d;
}

// ---------------------------------------------------------------------------
// resize.Point helper (bit-depth normalization)
// ---------------------------------------------------------------------------

// Consumes the clip reference. Returns an owned node reference on success,
// nullptr with err set on failure.
VSNode* InvokeResizePoint(VSNode* clip, uint32_t targetFormatId, bool isYuv,
                          bool rangeDefined, bool fullRange,
                          const char* ditherType, std::string& err,
                          VSCore* core, const VSAPI* vsapi)
{
    VSPlugin* resize = vsapi->getPluginByID(VSH_RESIZE_PLUGIN_ID, core);
    if (!resize) {
        vsapi->freeNode(clip);
        err = "the built-in resize plugin (com.vapoursynth.resize) is not available";
        return nullptr;
    }

    VSMap* args = vsapi->createMap();
    vsapi->mapConsumeNode(args, "clip", clip, maAppend);
    vsapi->mapSetInt(args, "format", (int64_t)targetFormatId, maAppend);
    vsapi->mapSetData(args, "dither_type", ditherType, -1, dtUtf8, maAppend);
    if (isYuv && rangeDefined) {
        const char* r = fullRange ? "full" : "limited";
        vsapi->mapSetData(args, "range_in_s", r, -1, dtUtf8, maAppend);
        vsapi->mapSetData(args, "range_s", r, -1, dtUtf8, maAppend);
    }

    VSMap* ret = vsapi->invoke(resize, "Point", args);
    vsapi->freeMap(args);
    if (!ret) {
        err = "resize.Point returned no result";
        return nullptr;
    }
    if (const char* invokeErr = vsapi->mapGetError(ret)) {
        err = invokeErr;
        vsapi->freeMap(ret);
        return nullptr;
    }
    int mapErr = 0;
    VSNode* out = vsapi->mapGetNode(ret, "clip", 0, &mapErr);
    vsapi->freeMap(ret);
    if (mapErr || !out) {
        if (out) vsapi->freeNode(out);
        err = "resize.Point did not return a clip";
        return nullptr;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Parameter parsing
// ---------------------------------------------------------------------------

bool ReadBoolOpt(const VSMap* in, const char* key, bool defaultValue,
                 bool& defined, bool& value, const VSAPI* vsapi,
                 std::string& err)
{
    defined = false;
    value = defaultValue;
    int e = 0;
    const int64_t raw = vsapi->mapGetInt(in, key, 0, &e);
    if (e) return true; // absent (types are enforced by the argument string)
    if (raw != 0 && raw != 1) {
        err = "ColorBalance: " + std::string(key) + " must be 0 or 1";
        return false;
    }
    defined = true;
    value = raw != 0;
    return true;
}

void GetStringOpt(const VSMap* in, const char* key, const char* defaultValue,
                  bool& defined, std::string& value, const VSAPI* vsapi)
{
    int e = 0;
    const char* raw = vsapi->mapGetData(in, key, 0, &e);
    if (e || !raw) {
        defined = false;
        value = defaultValue;
        return;
    }
    defined = true;
    int size = vsapi->mapGetDataSize(in, key, 0, &e);
    if (e || size <= 0) {
        value = raw; // assume NUL-terminated fallback
        return;
    }
    while (size > 0 && raw[size - 1] == '\0') --size;
    value.assign(raw, (size_t)size);
}

struct ParsedParams {
    double adj[9];
    bool keep_luma;
    bool like_gimp;
    bool fallback_coring;
    bool range_explicit;
    bool full_range;
    int requested_matrix;
    int requested_range;
    int dither;
    bool out_sixteen_bit;
};

bool ParseParams(const VSMap* in, ParsedParams& p, const VSAPI* vsapi,
                 std::string& err)
{
    static const char* kAdjNames[9] = {
        "rs", "gs", "bs", "rm", "gm", "bm", "rh", "gh", "bh"
    };

    for (int i = 0; i < 9; ++i) {
        int e = 0;
        double v = vsapi->mapGetFloat(in, kAdjNames[i], 0, &e);
        if (e) v = 0.0;
        if (!std::isfinite(v)) {
            err = "ColorBalance: " + std::string(kAdjNames[i]) + " must be finite";
            return false;
        }
        p.adj[i] = v;
    }

    bool defined = false;
    if (!ReadBoolOpt(in, "keep_luma", true, defined, p.keep_luma, vsapi, err))
        return false;

    std::string curveRaw;
    GetStringOpt(in, "curve_mode", "gimp", defined, curveRaw, vsapi);
    if (!ParseCurveMode(curveRaw.c_str(), p.like_gimp, err))
        return false;

    bool coringDefined = false;
    bool coringValue = true;
    if (!ReadBoolOpt(in, "coring", true, coringDefined, coringValue, vsapi, err))
        return false;
    p.fallback_coring = coringDefined ? coringValue : true;

    std::string matrixRaw;
    GetStringOpt(in, "matrix", "auto", defined, matrixRaw, vsapi);
    if (!ParseMatrixMode(matrixRaw.c_str(), p.requested_matrix, err))
        return false;

    std::string rangeRaw;
    bool rangeDefined = false;
    GetStringOpt(in, "range", "", rangeDefined, rangeRaw, vsapi);
    p.range_explicit = rangeDefined;
    if (rangeDefined) {
        if (!ParseRangeMode(rangeRaw.c_str(), p.requested_range, err))
            return false;
    } else if (coringDefined) {
        p.requested_range = coringValue ? RANGE_LIMITED : RANGE_FULL;
    } else {
        p.requested_range = RANGE_AUTO;
    }
    p.full_range = p.requested_range == RANGE_FULL;

    int e = 0;
    const int64_t ditherRaw = vsapi->mapGetInt(in, "dither", 0, &e);
    if (e) {
        p.dither = 1;
    } else {
        if (ditherRaw < 0 || ditherRaw > 2) {
            err = "ColorBalance: dither must be 0 (none), 1 (ordered) or 2 (Floyd-Steinberg)";
            return false;
        }
        p.dither = (int)ditherRaw;
    }

    bool outCamelDefined = false, outCamel = false;
    bool outSnakeDefined = false, outSnake = false;
    if (!ReadBoolOpt(in, "outSixteenBit", false, outCamelDefined, outCamel, vsapi, err))
        return false;
    if (!ReadBoolOpt(in, "out_sixteen_bit", false, outSnakeDefined, outSnake, vsapi, err))
        return false;
    if (outCamelDefined && outSnakeDefined && outCamel != outSnake) {
        err = "ColorBalance: outSixteenBit and out_sixteen_bit disagree";
        return false;
    }
    p.out_sixteen_bit = outCamelDefined ? outCamel
                                        : (outSnakeDefined ? outSnake : false);
    return true;
}

bool IsSupportedFormat(const VSVideoFormat* f, std::string& why)
{
    if (f->sampleType != stInteger) {
        why = "ColorBalance: floating-point clips are not supported (8-16 bit integer only)";
        return false;
    }
    if (f->colorFamily == cfGray) {
        why = "ColorBalance: grayscale clips are not supported";
        return false;
    }
    if (f->colorFamily == cfRGB) {
        if (f->numPlanes != 3 || f->subSamplingW != 0 || f->subSamplingH != 0) {
            why = "ColorBalance: unsupported RGB layout (only 3-plane 4:4:4 RGB is supported)";
            return false;
        }
    } else if (f->colorFamily == cfYUV) {
        if (f->numPlanes != 3) {
            why = "ColorBalance: YUVA clips are not supported";
            return false;
        }
        const bool ok420 = f->subSamplingW == 1 && f->subSamplingH == 1;
        const bool ok422 = f->subSamplingW == 1 && f->subSamplingH == 0;
        const bool ok444 = f->subSamplingW == 0 && f->subSamplingH == 0;
        if (!ok420 && !ok422 && !ok444) {
            why = "ColorBalance: only YUV420/422/444 and RGB integer clips are supported";
            return false;
        }
    } else {
        why = "ColorBalance: only YUV420/422/444 and RGB integer clips are supported";
        return false;
    }

    if (f->bitsPerSample < 8 || f->bitsPerSample > 16) {
        why = "ColorBalance: only 8-16 bit integer clips are supported";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Create
// ---------------------------------------------------------------------------

void VS_CC ColorBalanceCreate(
    const VSMap* in, VSMap* out, void* userData, VSCore* core, const VSAPI* vsapi)
{
    (void)userData;
    VSNode* node = nullptr;            // owned working node
    ColorBalanceData* d = nullptr;     // owned filter data until create succeeds

    auto fail = [&](const std::string& msg) {
        if (d) {
            if (d->node) {
                vsapi->freeNode(d->node);
                d->node = nullptr;
            }
            delete d;
            d = nullptr;
        }
        if (node) {
            vsapi->freeNode(node);
            node = nullptr;
        }
        vsapi->mapSetError(out, msg.c_str());
    };

    try {
        int err = 0;
        node = vsapi->mapGetNode(in, "clip", 0, &err);
        if (err || !node) {
            fail("ColorBalance: clip is required");
            return;
        }

        const VSVideoInfo* inVi = vsapi->getVideoInfo(node);
        if (!vsh::isConstantVideoFormat(inVi)) {
            fail("ColorBalance: variable-format clips are not supported; convert to a constant format first");
            return;
        }
        if (!inVi->format.numPlanes || inVi->format.bytesPerSample <= 0) {
            fail("ColorBalance: invalid input video format");
            return;
        }

        const VSVideoFormat origFmt = inVi->format;
        std::string why;
        if (!IsSupportedFormat(&origFmt, why)) {
            fail(why);
            return;
        }

        ParsedParams p;
        std::string parseErr;
        if (!ParseParams(in, p, vsapi, parseErr)) {
            fail(parseErr);
            return;
        }

        const uint32_t origFmtId = vsapi->queryVideoFormatID(
            origFmt.colorFamily, origFmt.sampleType, origFmt.bitsPerSample,
            origFmt.subSamplingW, origFmt.subSamplingH, core);
        const uint32_t workFmtId = vsapi->queryVideoFormatID(
            origFmt.colorFamily, stInteger, 16,
            origFmt.subSamplingW, origFmt.subSamplingH, core);
        VSVideoFormat workFmt{};
        if (!origFmtId || !workFmtId ||
            !vsapi->queryVideoFormat(&workFmt, origFmt.colorFamily, stInteger, 16,
                                     origFmt.subSamplingW, origFmt.subSamplingH,
                                     core)) {
            fail("ColorBalance: failed to query the 16-bit working format");
            return;
        }

        const bool isYuv = origFmt.colorFamily == cfYUV;
        // Only pass explicit range_in_s/range_s when the caller pinned the
        // range (range="full"/"limited" or explicit legacy coring). For
        // range="auto" leave resize on auto so it reads each frame's
        // _ColorRange property, matching the core's per-frame resolution.
        const bool knownRange = p.requested_range != RANGE_AUTO;

        // Normalize sub-16bit input to 16-bit via the built-in resize plugin.
        if (origFmt.bitsPerSample < 16) {
            std::string resizeErr;
            VSNode* up = InvokeResizePoint(node, workFmtId, isYuv,
                                           knownRange, p.full_range,
                                           "none", resizeErr, core, vsapi);
            if (!up) {
                node = nullptr; // consumed by InvokeResizePoint
                fail("ColorBalance: resize.Point conversion to 16-bit failed: " + resizeErr);
                return;
            }
            node = up;
        }

        const VSVideoInfo* workVi = vsapi->getVideoInfo(node);
        if (!vsh::isConstantVideoFormat(workVi)) {
            fail("ColorBalance: converted clip does not have a constant format");
            return;
        }

        d = new (std::nothrow) ColorBalanceData();
        if (!d) {
            fail("ColorBalance: out of memory");
            return;
        }
        d->node = nullptr;
        d->outVi = *workVi;
        d->outVi.format = workFmt;

        CoreParams cp;
        cp.cyan_red[0] = p.adj[0];
        cp.magenta_green[0] = p.adj[1];
        cp.yellow_blue[0] = p.adj[2];
        cp.cyan_red[1] = p.adj[3];
        cp.magenta_green[1] = p.adj[4];
        cp.yellow_blue[1] = p.adj[5];
        cp.cyan_red[2] = p.adj[6];
        cp.magenta_green[2] = p.adj[7];
        cp.yellow_blue[2] = p.adj[8];
        cp.keep_luma = p.keep_luma;
        cp.like_gimp = p.like_gimp;
        cp.requested_matrix = p.requested_matrix;
        cp.requested_range = p.requested_range;
        cp.fallback_coring = p.fallback_coring;
        d->core.Init(cp);

        d->node = node;
        node = nullptr; // ownership moved into d

        VSFilterDependency deps[] = {{d->node, rpStrictSpatial}};
        VSNode* processed = vsapi->createVideoFilter2(
            "ColorBalance", &d->outVi, ColorBalanceGetFrame, ColorBalanceFree,
            fmParallel, deps, 1, d, core);
        if (!processed) {
            fail("ColorBalance: failed to create the filter");
            return;
        }
        // The filter now owns d (and d->node); the free callback releases them.
        d = nullptr;

        // Scale back down to the original bit depth unless out_sixteen_bit.
        VSNode* finalNode = processed;
        if (origFmt.bitsPerSample < 16 && !p.out_sixteen_bit) {
            std::string resizeErr;
            VSNode* down = InvokeResizePoint(processed, origFmtId, isYuv,
                                             knownRange, p.full_range,
                                             DitherName(p.dither), resizeErr,
                                             core, vsapi);
            if (!down) {
                fail("ColorBalance: resize.Point conversion to the output bit depth failed: " + resizeErr);
                return;
            }
            finalNode = down;
        }

        if (vsapi->mapConsumeNode(out, "clip", finalNode, maAppend) != 0) {
            vsapi->freeNode(finalNode);
            fail("ColorBalance: failed to attach the output clip");
        }
    } catch (const std::exception& e) {
        fail(std::string("ColorBalance: initialization failed: ") + e.what());
    } catch (...) {
        fail("ColorBalance: initialization failed");
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Plugin entry point
// ---------------------------------------------------------------------------

VS_EXTERNAL_API(void) VapourSynthPluginInit2(VSPlugin* plugin, const VSPLUGINAPI* vspapi)
{
    vspapi->configPlugin(
        "com.github.colorbalancefilter.colorbalance",
        "colorbalance",
        "ColorBalance - GIMP/FFmpeg-style colour balance filter",
        VS_MAKE_VERSION(1, 0),
        VAPOURSYNTH_API_VERSION,
        0,
        plugin);

    vspapi->registerFunction(
        "ColorBalance",
        "clip:vnode;"
        "rs:float:opt;gs:float:opt;bs:float:opt;"
        "rm:float:opt;gm:float:opt;bm:float:opt;"
        "rh:float:opt;gh:float:opt;bh:float:opt;"
        "keep_luma:int:opt;curve_mode:data:opt;coring:int:opt;"
        "matrix:data:opt;range:data:opt;dither:int:opt;"
        "out_sixteen_bit:int:opt;outSixteenBit:int:opt;",
        "clip:vnode;",
        ColorBalanceCreate,
        nullptr,
        plugin);
}

#endif // CB_ENABLE_VS
