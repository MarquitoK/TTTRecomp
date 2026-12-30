// AMD FSR (upscaler of the FidelityFX SDK 2.4, MIT licence): signed DLLs taken at run time. Without them, or if the card refuses, the port keeps FSR 1.
// Part of backend_vk.cpp: compiled once for Vulkan and once for DirectX 12
#include "third_party/fsr/upscalers/include/ffx_upscale.h"
#include "third_party/fsr/framegeneration/include/ffx_framegeneration.h"

static PfnFfxCreateContext up_create = nullptr; static PfnFfxDestroyContext up_destroy = nullptr; static PfnFfxQuery up_query = nullptr; static PfnFfxDispatch up_run = nullptr; static PfnFfxConfigure up_conf = nullptr;
static ffxContext up_ctx = nullptr; static int up_sz[4] = {0, 0, 0, 0};
static void up_msg(uint32_t t, const wchar_t* m) { static int n = 0; if (n++ < 20) printf("fsr: %s %ls\n", t == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "aviso", m); }

static bool up_load() {
    static int st = -1; if (st >= 0) return st > 0;
    st = 0;
#ifdef TTT_DX12
    const wchar_t* n = L"amd_fidelityfx_loader_dx12.dll";
#else
    const wchar_t* n = L"amd_fidelityfx_loader_vk.dll";
#endif
    wchar_t me[1024]; DWORD k = GetModuleFileNameW(nullptr, me, 1000); while (k && me[k - 1] != L'\\' && me[k - 1] != L'/') k--; std::wstring dir(me, k);
    HMODULE h = nullptr; DWORD er = 0;
    for (const wchar_t* s : {L"fsr\\", L"..\\..\\runtime\\third_party\\fsr\\bin\\"}) {
        std::wstring p = dir + s + n; wchar_t full[1024]; if (!GetFullPathNameW(p.c_str(), 1024, full, nullptr) || GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES) continue;
        h = LoadLibraryExW(full, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS); if (h) break; er = GetLastError();
    }
    if (!h) { if (er) printf("fsr: no pude cargar los archivos de AMD (error %lu)\n", er); else printf("fsr: faltan los archivos de AMD\n"); return false; }
    up_create = (PfnFfxCreateContext)(void*)GetProcAddress(h, "ffxCreateContext"); up_destroy = (PfnFfxDestroyContext)(void*)GetProcAddress(h, "ffxDestroyContext");
    up_query = (PfnFfxQuery)(void*)GetProcAddress(h, "ffxQuery"); up_run = (PfnFfxDispatch)(void*)GetProcAddress(h, "ffxDispatch"); up_conf = (PfnFfxConfigure)(void*)GetProcAddress(h, "ffxConfigure");
    if (!up_create || !up_destroy || !up_query || !up_run) { printf("fsr: archivos de AMD de otra version\n"); return false; }
    st = 1; return true;
}

#ifdef TTT_DX12
struct UpBackend { ffxCreateContextDescHeader header; ID3D12Device* dev; };
static void up_backend(UpBackend& b) { b = {}; b.header.type = FFX_API_MAKE_BACKEND_SUB_ID(FFX_API_BACKEND_ID_DX12, 0x02); b.dev = dx_dev; }
static void* up_device(UpBackend& b) { return b.dev; }
static FfxApiResource up_res(VkCommandBuffer cmd, VkTex& t, bool out) {
    DxImg* i = dx(t.img); dx_trans(*dx(cmd), i, 0, i->lv, out ? (int)D3D12_RESOURCE_STATE_UNORDERED_ACCESS : (int)DX_SRV);
    FfxApiResource r{}; r.resource = i->r; r.state = out ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ;
#else
struct UpBackend { ffxCreateContextDescHeader header; VkDevice dev; VkPhysicalDevice gpu; PFN_vkGetDeviceProcAddr proc; };
static void up_backend(UpBackend& b) { b = {}; b.header.type = FFX_API_MAKE_BACKEND_SUB_ID(FFX_API_BACKEND_ID_VK, 0x03); b.dev = vk_dev; b.gpu = vk_gpu; b.proc = vkGetDeviceProcAddr; }
static void* up_device(UpBackend& b) { return &b.dev; }
static FfxApiResource up_res(VkCommandBuffer, VkTex& t, bool out) {
    FfxApiResource r{}; r.resource = (void*)t.img; r.state = out ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_COMMON;
#endif
    r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D; r.description.width = (uint32_t)t.w; r.description.height = (uint32_t)t.h; r.description.depth = 1; r.description.mipCount = 1;
    r.description.usage = out ? FFX_API_RESOURCE_USAGE_UAV : FFX_API_RESOURCE_USAGE_READ_ONLY;
    r.description.format = t.fmt == VK_FORMAT_R16G16B16A16_SFLOAT ? FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT : t.fmt == VK_FORMAT_R32_SFLOAT ? FFX_API_SURFACE_FORMAT_R32_FLOAT : t.fmt == VK_FORMAT_R8_UNORM ? FFX_API_SURFACE_FORMAT_R8_UNORM : FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    return r;
}

static void up_close() { if (!up_ctx) return; vk_submit(); vk_idle(); up_destroy(&up_ctx, nullptr); up_ctx = nullptr; memset(up_sz, 0, sizeof up_sz); }
static bool up_open(const GfxUpscale& u) {
    int z[4] = {u.rw, u.rh, u.ow, u.oh};
    if (up_ctx && !memcmp(z, up_sz, sizeof z)) return true;
    up_close();
    UpBackend b; up_backend(b);
    ffxCreateContextDescUpscale d{}; d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; d.header.pNext = &b.header;
    d.maxRenderSize = {(uint32_t)u.rw, (uint32_t)u.rh}; d.maxUpscaleSize = {(uint32_t)u.ow, (uint32_t)u.oh};
    d.flags = FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_DEPTH_INFINITE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
    const char* e = getenv("TTT_VK_DEBUG"); if (e && *e == '1') { d.flags |= FFX_UPSCALE_ENABLE_DEBUG_CHECKING; d.fpMessage = up_msg; }
    ffxCreateContextDescUpscaleVersion v{}; v.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION; v.version = FFX_UPSCALER_VERSION; b.header.pNext = &v.header;
    static const char* dl = getenv("TTT_FSR_LOG"); if (dl && *dl == '1') { ffxConfigureDescGlobalDebug g{}; g.header.type = FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG; g.effectId = FFX_API_EFFECT_ID_UPSCALE; g.fpMessage = up_msg; g.debugLevel = FFX_API_CONFIGURE_GLOBALDEBUG_LEVEL_VERBOSE; d.fpMessage = up_msg; }
    uint64_t id[16]; const char* nm[16]; uint64_t cn = 16; ffxQueryDescGetVersions gv{}; gv.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS; gv.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; gv.device = up_device(b); gv.outputCount = &cn; gv.versionIds = id; gv.versionNames = nm;
    ffxReturnCode_t vr = up_query(nullptr, &gv.header); printf("fsr: consulta %u, versiones:", (unsigned)vr); for (uint64_t i = 0; i < cn && i < 16 && !vr; i++) printf(" %s", nm[i]); printf("\n");
    ffxOverrideVersion ov{}; ov.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION; static const char* wv = getenv("TTT_FSR_VER"); if (wv && *wv) for (uint64_t i = 0; i < cn && i < 16 && !vr; i++) if (!strncmp(nm[i], wv, strlen(wv))) { ov.versionId = id[i]; v.header.pNext = &ov.header; break; }
    ffxReturnCode_t r = up_create(&up_ctx, &d.header, nullptr);
    if (r != FFX_API_RETURN_OK) { printf("fsr: la tarjeta no lo acepta (%u)\n", (unsigned)r); up_ctx = nullptr; return false; }
    memcpy(up_sz, z, sizeof z);
    ffxQueryGetProviderVersion p{}; p.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION; bool q = up_query(&up_ctx, &p.header) == FFX_API_RETURN_OK && p.versionName;
    FfxApiEffectMemoryUsage m{}; ffxQueryDescUpscaleGetGPUMemoryUsage g{}; g.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GPU_MEMORY_USAGE; g.gpuMemoryUsageUpscaler = &m; up_query(&up_ctx, &g.header);
    printf("fsr: version %s, %dx%d a %dx%d, %.0f MB\n", q ? p.versionName : "?", u.rw, u.rh, u.ow, u.oh, m.totalUsageInBytes / 1048576.0);
    return true;
}
static int __stdcall v_tttUpscale(const GfxUpscale* u, int kind) {   // kind: 0 AMD FSR, 1 NVIDIA DLSS; null: only asks if it can be used
    if (!u) return kind == 1 ? ng_open() : up_load();
    if (kind == 1 ? !ng_open() : !up_load() || !up_open(*u)) return 0;
    VkTex *c = vt_tex.get(u->color), *z = vt_tex.get(u->depth), *m = vt_tex.get(u->motion), *k = vt_tex.get(u->mask), *o = vt_tex.get(u->out);
    if (!c || !z || !m || !o || !c->img || !z->img || !m->img || !o->img) return 0;
    if (!o->stor) { o->stor = true; if (!vk_tex_make(*o, o->fmt, o->w, o->h, 1, 1)) return 0; vk_view_dirty(*o); }
    if (kind == 1) { up_close(); return ng_run(*u, *c, *z, *m, k && k->img ? k : nullptr, *o); }
    if (ng.feat) ng_drop();   // only one keeps its memory
    VkCommandBuffer cmd = vk_xfer();
    ffxDispatchDescUpscale d{}; d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.color = up_res(cmd, *c, false); d.depth = up_res(cmd, *z, false); d.motionVectors = up_res(cmd, *m, false); if (k && k->img) d.reactive = up_res(cmd, *k, false); d.output = up_res(cmd, *o, true);
    d.jitterOffset = {u->jx, u->jy}; d.motionVectorScale = {1.0f, 1.0f}; d.renderSize = {(uint32_t)u->rw, (uint32_t)u->rh}; d.upscaleSize = {(uint32_t)u->ow, (uint32_t)u->oh};
    d.enableSharpening = u->sharp > 0; d.sharpness = u->sharp; d.frameTimeDelta = u->ms; d.preExposure = 1.0f; d.reset = u->reset;
    d.cameraNear = u->znear; d.cameraFar = 1e6f; d.cameraFovAngleVertical = u->fov; d.viewSpaceToMetersFactor = 1.0f; d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
    static const char* dv = getenv("TTT_FSR_VIEW"); if (dv && *dv == '1') d.flags |= FFX_UPSCALE_FLAG_DRAW_DEBUG_VIEW;
#ifdef TTT_DX12
    DxCmd& q = *dx(cmd); dx_flush(q); d.commandList = q.l;
    ffxReturnCode_t r = up_run(&up_ctx, &d.header); dx_forget(q);
#else
    d.commandList = (void*)cmd;
    ffxReturnCode_t r = up_run(&up_ctx, &d.header);
#endif
    vc->wrote = true;
    if (r != FFX_API_RETURN_OK) { static int n = 0; if (n++ < 3) printf("fsr: el cuadro no se pudo ampliar (%u)\n", (unsigned)r); return 0; }
    return 1;
}
// ---- AMD frame generation: only the picture in between; the port shows it itself
static ffxContext fg_ctx = nullptr; static int fg_sz[4] = {0, 0, 0, 0};
static void fg_close() { if (!fg_ctx) return; vk_submit(); vk_idle(); up_destroy(&fg_ctx, nullptr); fg_ctx = nullptr; }
static bool fg_open(const GfxFrameGen& g) {
    int z[4] = {g.rw, g.rh, g.ow, g.oh};
    if (fg_ctx && !memcmp(z, fg_sz, sizeof z)) return true;
    fg_close(); ng_fg_drop();
    UpBackend b; up_backend(b);
    ffxCreateContextDescFrameGeneration d{}; d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION; d.header.pNext = &b.header;
    d.displaySize = {(uint32_t)g.ow, (uint32_t)g.oh}; d.maxRenderSize = {(uint32_t)g.rw, (uint32_t)g.rh}; d.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    d.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED | FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE;
    ffxCreateContextDescFrameGenerationVersion v{}; v.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION; v.version = FFX_FRAMEGENERATION_VERSION; b.header.pNext = &v.header;
    ffxReturnCode_t r = up_create(&fg_ctx, &d.header, nullptr);
    if (r != FFX_API_RETURN_OK) { printf("generacion de cuadros: la tarjeta no lo acepta (%u)\n", (unsigned)r); fg_ctx = nullptr; return false; }
    memcpy(fg_sz, z, sizeof z);
    ffxQueryGetProviderVersion p{}; p.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION; bool q = up_query(&fg_ctx, &p.header) == FFX_API_RETURN_OK && p.versionName;
    FfxApiEffectMemoryUsage m{}; ffxQueryDescFrameGenerationGetGPUMemoryUsage u{}; u.header.type = FFX_API_QUERY_DESC_TYPE_FRAMEGENERATION_GPU_MEMORY_USAGE; u.gpuMemoryUsageFrameGeneration = &m; up_query(&fg_ctx, &u.header);
    printf("generacion de cuadros: AMD version %s, %dx%d, %.0f MB\n", q ? p.versionName : "?", g.ow, g.oh, m.totalUsageInBytes / 1048576.0); fflush(stdout);
    return true;
}
static bool fg_do(VkCommandBuffer cmd, ffxDispatchDescHeader* h, void** cl) {
#ifdef TTT_DX12
    DxCmd& q = *dx(cmd); dx_flush(q); *cl = q.l; ffxReturnCode_t r = up_run(&fg_ctx, h); dx_forget(q);
#else
    *cl = (void*)cmd; ffxReturnCode_t r = up_run(&fg_ctx, h);
    vc->pipe = VK_NULL_HANDLE; vc->key_ok = false; vc->dyn_ok = false; vc->set = VK_NULL_HANDLE;
#endif
    vc->wrote = true;
    if (r != FFX_API_RETURN_OK) { static int n = 0; if (n++ < 3) printf("generacion de cuadros: fallo (%u)\n", (unsigned)r); }
    return r == FFX_API_RETURN_OK;
}
static int __stdcall v_tttFrameGen(const GfxFrameGen* g, int kind) {   // kind: 0 AMD, 1 NVIDIA; null: only asks if it can be used; without color: the data of the scene
    if (kind == 1) {   // that one takes everything at once, with the finished picture
        if (!g) return ng_fg_open();
        if (!g->color) return 1;
        VkTex *c = vt_tex.get(g->color), *z = vt_tex.get(g->depth), *m = vt_tex.get(g->motion), *k = vt_tex.get(g->clean), *o = vt_tex.get(g->out);
        if (!c || !z || !m || !k || !o || !c->img || !z->img || !m->img || !k->img || !o->img) return 0;
        if (!o->stor) { o->stor = true; if (!vk_tex_make(*o, o->fmt, o->w, o->h, 1, 1)) return 0; vk_view_dirty(*o); }
        fg_close(); return ng_fg_run(*g, *c, *z, *m, *k, *o);
    }
    if (!up_load() || !up_conf) return 0;
    if (!g) {
        uint64_t n = 0; UpBackend b; up_backend(b); ffxQueryDescGetVersions q{}; q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS; q.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION; q.device = up_device(b); q.outputCount = &n;
        ffxReturnCode_t r = up_query(nullptr, &q.header); if (r || !n) { printf("generacion de cuadros: falta el archivo de AMD\n"); return 0; }
        return 1;
    }
    if (!g->color) {
        if (!fg_open(*g)) return 0;
        VkTex *z = vt_tex.get(g->depth), *m = vt_tex.get(g->motion), *k = vt_tex.get(g->clean); if (!z || !m || !k || !z->img || !m->img || !k->img) return 0;
        VkCommandBuffer cmd = vk_xfer();
        ffxConfigureDescFrameGeneration c{}; c.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION; c.frameGenerationEnabled = true; c.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
        c.HUDLessColor = up_res(cmd, *k, false); c.generationRect = {0, 0, g->ow, g->oh}; c.frameID = g->id;
        ffxReturnCode_t r = up_conf(&fg_ctx, &c.header); if (r != FFX_API_RETURN_OK) { printf("generacion de cuadros: sin configurar (%u)\n", (unsigned)r); return 0; }
        ffxDispatchDescFrameGenerationPrepareV2 d{}; d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2; d.frameID = g->id; d.flags = c.flags;
        d.renderSize = {(uint32_t)g->rw, (uint32_t)g->rh}; d.jitterOffset = {g->jx, g->jy}; d.motionVectorScale = {1.0f, 1.0f}; d.frameTimeDelta = g->ms; d.reset = g->reset;
        d.cameraNear = g->znear; d.cameraFar = 1e6f; d.cameraFovAngleVertical = g->fov; d.viewSpaceToMetersFactor = 1.0f; d.depth = up_res(cmd, *z, false); d.motionVectors = up_res(cmd, *m, false);
        for (int i = 0; i < 3; i++) { d.cameraPosition[i] = g->eye[i]; d.cameraRight[i] = g->right[i]; d.cameraUp[i] = g->up[i]; d.cameraForward[i] = g->fwd[i]; }
        return fg_do(cmd, &d.header, &d.commandList);
    }
    VkTex *c = vt_tex.get(g->color), *o = vt_tex.get(g->out); if (!fg_ctx || !c || !o || !c->img || !o->img) return 0;
    if (!o->stor) { o->stor = true; if (!vk_tex_make(*o, o->fmt, o->w, o->h, 1, 1)) return 0; vk_view_dirty(*o); }
    VkCommandBuffer cmd = vk_xfer();
    ffxDispatchDescFrameGeneration d{}; d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION; d.presentColor = up_res(cmd, *c, false); d.outputs[0] = up_res(cmd, *o, true); d.numGeneratedFrames = 1;
    d.reset = g->reset; d.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB; d.minMaxLuminance[1] = 200.0f; d.generationRect = {0, 0, g->ow, g->oh}; d.frameID = g->id;
    return fg_do(cmd, &d.header, &d.commandList);
}
static void __stdcall v_tttJitter(float x, float y) { vc->s.jt[0] = x; vc->s.jt[1] = y; }
