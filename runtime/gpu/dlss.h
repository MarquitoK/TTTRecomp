// NVIDIA DLSS: the NGX core that comes with the driver of the card (_nvngx.dll) is called through its public interface; nothing of NVIDIA is compiled in
// or shipped with the port. The model (nvngx_dlss.dll) is NVIDIA's own file, with its own licence, looked for beside the game. Same route as NX2navi (MIT).
// Part of backend_vk.cpp: compiled once for Vulkan and once for DirectX 12
typedef int NgxR; static inline bool ngx_ok(NgxR r) { return ((unsigned)r & 0xFFF00000u) != 0xBAD00000u; }
struct NgxPar { void** vt; };   // C++ object of the core: its overloaded Set (0-7) and Get (8-15), as MSVC lays them out
enum { NG_SP = 0, NG_SD12, NG_SD11, NG_SI, NG_SU, NG_SD, NG_SF, NG_SU64, NG_GP, NG_GD12, NG_GD11, NG_GI, NG_GU, NG_GD, NG_GF, NG_GU64 };
static void ng_i(NgxPar* p, const char* n, int v) { ((void (*)(NgxPar*, const char*, int))p->vt[NG_SI])(p, n, v); }
static void ng_u(NgxPar* p, const char* n, unsigned v) { ((void (*)(NgxPar*, const char*, unsigned))p->vt[NG_SU])(p, n, v); }
static void ng_f(NgxPar* p, const char* n, float v) { ((void (*)(NgxPar*, const char*, float))p->vt[NG_SF])(p, n, v); }
static void ng_p(NgxPar* p, const char* n, void* v) { ((void (*)(NgxPar*, const char*, void*))p->vt[NG_SP])(p, n, v); }
template <class T> static bool ng_get(NgxPar* p, int s, const char* n, T* v) { return ngx_ok(((NgxR (*)(const NgxPar*, const char*, T*))p->vt[s])(p, n, v)); }
struct NgxLog { void (*cb)(const char*, int, int); int level; bool only; };
struct NgxInfo { const wchar_t* const* path; unsigned n; void* own; NgxLog log; };
static const char* const NGX_ID = "6f0d3b52-9a5e-4c1f-8c57-2b1e6a47d3c9";   // project number of the port, as NGX asks of engines of their own
#ifdef TTT_DX12
#define NGX_FN "NVSDK_NGX_D3D12_"
typedef NgxR (*NgxInit)(const char*, int, const char*, const wchar_t*, ID3D12Device*, int, const NgxInfo*);
typedef ID3D12GraphicsCommandList* NgxCmd;
#else
#define NGX_FN "NVSDK_NGX_VULKAN_"
typedef NgxR (*NgxInit)(const char*, int, const char*, const wchar_t*, VkInstance, VkPhysicalDevice, VkDevice, PFN_vkGetInstanceProcAddr, PFN_vkGetDeviceProcAddr, int, const NgxInfo*);
typedef VkCommandBuffer NgxCmd;
struct NgxRes { VkImageView view; VkImage img; VkImageSubresourceRange rg; VkFormat fmt; unsigned w, h; int type; bool rw; };
#endif
static struct {
    HMODULE core; std::wstring dir;   // dir: folder of the model
    NgxInit init; NgxR (*caps)(NgxPar**); NgxR (*alloc)(NgxPar**); NgxR (*create)(NgxCmd, int, NgxPar*, void**); NgxR (*eval)(NgxCmd, const void*, const NgxPar*, void*); NgxR (*release)(void*);
    NgxPar* p; void* feat; int sz[4], preset; int st, base;   // st: -1 off, 1 ready; base: the same for the core
    int fg; NgxPar* gp; void* gfeat; int gsz[4]; float gm[4][16];   // frame generation
} ng;
static void ng_log(const char* m, int, int) { static int n = 0; if (n++ < 200) { std::string s = m ? m : ""; while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back(); printf("dlss: ngx: %.300s\n", s.c_str()); } }

static std::wstring ng_exe() { wchar_t me[1024]; DWORD k = GetModuleFileNameW(nullptr, me, 1000); while (k && me[k - 1] != L'\\' && me[k - 1] != L'/') k--; return std::wstring(me, k); }
static bool ng_model() {   // the file of NVIDIA, if the player has it
    if (!ng.dir.empty()) return true;
    for (const wchar_t* f : {L"nvngx_dlss.dll", L"nvngx_dlssg.dll"}) for (const wchar_t* s : {L"dlss\\", L"..\\..\\runtime\\third_party\\dlss\\", L""}) {
        wchar_t full[1024]; if (!GetFullPathNameW((ng_exe() + s + f).c_str(), 1024, full, nullptr) || GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES) continue;
        ng.dir = full; ng.dir.resize(ng.dir.find_last_of(L'\\')); return true;
    }
    return false;
}
static bool ng_core() {   // the core is in the folder of the driver: its registry key, or beside the Vulkan driver of the card
    if (ng.core) return true;
    static bool tried = false; if (tried) return false; tried = true;
    HMODULE adv = LoadLibraryA("advapi32.dll");
    auto get = (LSTATUS(WINAPI*)(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD))(void*)GetProcAddress(adv, "RegGetValueA");
    if (!get) return false;
    char d[600] = ""; DWORD n = 500; const char* tst = getenv("TTT_NGX_CORE");
    if (tst && *tst) snprintf(d, sizeof d, "%s", tst);
    else if (get(HKEY_LOCAL_MACHINE, "SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", "FullPath", 0x2, nullptr, d, &n) != ERROR_SUCCESS || !*d) {
        *d = 0;
        for (int i = 0; i < 24 && !*d; i++) {
            char k[160], v[500] = ""; snprintf(k, sizeof k, "SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}\\%04d", i); n = 490;
            if (get(HKEY_LOCAL_MACHINE, k, "VulkanDriverName", 0x2 | 0x20, nullptr, v, &n) != ERROR_SUCCESS) continue;
            char* s = strrchr(v, '\\'); if (!s) continue; *s = 0;
            std::string f = std::string(v) + "\\_nvngx.dll"; if (GetFileAttributesA(f.c_str()) != INVALID_FILE_ATTRIBUTES) snprintf(d, sizeof d, "%s", v);
        }
    }
    if (!*d) { printf("dlss: el controlador de la tarjeta no lo trae\n"); return false; }
    std::string f = std::string(d) + "\\_nvngx.dll"; ng.core = LoadLibraryA(f.c_str());
    if (!ng.core) { printf("dlss: no pude cargar el nucleo del controlador (error %lu)\n", GetLastError()); return false; }
    return true;
}
#ifndef TTT_DX12
static void ng_extensions(std::vector<std::string>& in, std::vector<std::string>& de) {   // what DLSS asks of Vulkan before the device exists; only with its model at hand
    if (!ng_model() || !ng_core()) return;
    auto req = (NgxR (*)(unsigned*, const char***, unsigned*, const char***))(void*)GetProcAddress(ng.core, "NVSDK_NGX_VULKAN_RequiredExtensions");
    unsigned a = 0, b = 0; const char **x = nullptr, **y = nullptr;
    if (!req || !ngx_ok(req(&a, &x, &b, &y))) return;
    for (unsigned i = 0; x && i < a; i++) in.push_back(x[i]);
    for (unsigned i = 0; y && i < b; i++) de.push_back(y[i]);
    for (const char* s : {"VK_NVX_binary_import", "VK_NVX_image_view_handle"}) if (std::find(de.begin(), de.end(), s) == de.end()) de.push_back(s);   // frame generation
}
static const bool ng_set = (vk_more = ng_extensions, true);
#endif
static bool ng_base() {
    if (ng.base) return ng.base > 0;
    ng.base = -1;
    if (vk_vendor.find("NVIDIA") == std::string::npos && !getenv("TTT_NGX_CORE")) { printf("dlss: solo funciona en tarjetas NVIDIA RTX\n"); return false; }
    if (!ng_model()) { printf("dlss: falta el archivo de NVIDIA (nvngx_dlss.dll)\n"); return false; }
    if (!ng_core()) return false;
    auto fn = [](const char* n) { return (void*)GetProcAddress(ng.core, (std::string(NGX_FN) + n).c_str()); };
#ifdef TTT_DX12
    ng.init = (NgxInit)fn("Init_ProjectID");
#else
    ng.init = (NgxInit)fn("Init_ProjectID_Ext");
#endif
    ng.caps = (decltype(ng.caps))fn("GetCapabilityParameters"); ng.alloc = (decltype(ng.alloc))fn("AllocateParameters"); ng.create = (decltype(ng.create))fn("CreateFeature");
    ng.eval = (decltype(ng.eval))fn("EvaluateFeature"); ng.release = (decltype(ng.release))fn("ReleaseFeature");
    if (!ng.init || !ng.caps || !ng.alloc || !ng.create || !ng.eval || !ng.release) { printf("dlss: el controlador es demasiado antiguo\n"); return false; }
    const std::wstring exe = ng_exe(); const wchar_t* pl[1] = {ng.dir.c_str()}; NgxInfo in{}; in.path = pl; in.n = 1;
    const char* lg = getenv("TTT_FSR_LOG"); if (lg && *lg == '1') { in.log.cb = ng_log; in.log.level = 1; }
#ifdef TTT_DX12
    NgxR r = ng.init(NGX_ID, 0, "1.0", exe.c_str(), dx_dev, 0x15, &in);
#else
    NgxR r = ng.init(NGX_ID, 0, "1.0", exe.c_str(), vk_inst, vk_gpu, vk_dev, vk_gipa, vkGetDeviceProcAddr, 0x15, &in);
#endif
    if (!ngx_ok(r)) { printf("dlss: NGX no arranco (%08X)\n", (unsigned)r); return false; }
    if (!ngx_ok(ng.alloc(&ng.p)) || !ng.p) { printf("dlss: NGX sin parametros\n"); return false; }
    {   // the order of the overloads, checked before anything relies on it
        int i = 0; unsigned u = 0; float f = 0; void* q = nullptr; ng_i(ng.p, "TTT.I", -12345); ng_u(ng.p, "TTT.U", 4000000000u); ng_f(ng.p, "TTT.F", 1.25f); ng_p(ng.p, "TTT.P", (void*)ng.p);
        if (!ng_get(ng.p, NG_GI, "TTT.I", &i) || i != -12345 || !ng_get(ng.p, NG_GU, "TTT.U", &u) || u != 4000000000u || !ng_get(ng.p, NG_GF, "TTT.F", &f) || f != 1.25f || !ng_get(ng.p, NG_GP, "TTT.P", &q) || q != (void*)ng.p) { printf("dlss: NGX de otra version\n"); return false; }
    }
    ng.base = 1; return true;
}
static bool ng_has(const char* nm, int& dr, int& ir) {   // what the core says of one of its features on this card
    NgxPar* c = nullptr; int av = 0; dr = ir = 0; const std::string s = nm;
    if (ngx_ok(ng.caps(&c)) && c) { ng_get(c, NG_GI, (s + ".Available").c_str(), &av); ng_get(c, NG_GI, (s + ".NeedsUpdatedDriver").c_str(), &dr); ng_get(c, NG_GI, (s + ".FeatureInitResult").c_str(), &ir); }
    return av != 0;
}
static bool ng_open() {
    if (ng.st) return ng.st > 0;
    ng.st = -1; int dr = 0, ir = 0;
    if (!ng_base()) return false;
    const bool av = ng_has("SuperSampling", dr, ir);
    if (!av) { printf("dlss: la tarjeta no lo ofrece (%08X)%s\n", (unsigned)ir, dr ? ", hace falta un controlador mas nuevo" : ""); return false; }
    ng.st = 1; printf("dlss: listo\n");
    return true;
}
static int ng_preset() { static int v = 0, n = 0; if ((n++ & 63) == 0) { const char* e = getenv("TTT_DLSS_PRESET"); int c = e && *e ? *e | 0x20 : 0; v = c >= 'j' && c <= 'm' ? c - 'a' + 1 : 0; } return v; }   // model: J, K, L, M; 0 = the one NVIDIA picks for each size
static void ng_drop() { if (!ng.feat) return; vk_submit(); vk_idle(); ng.release(ng.feat); ng.feat = nullptr; }
static bool ng_run(const GfxUpscale& u, VkTex& c, VkTex& z, VkTex& m, VkTex* k, VkTex& o) {
    if (!ng_open()) return false;
    NgxPar* p = ng.p; bool fresh = false; const int s4[4] = {u.rw, u.rh, u.ow, u.oh}, pr = ng_preset();
    if (!ng.feat || memcmp(s4, ng.sz, sizeof s4) || pr != ng.preset) {
        ng_drop();
        const double q = (double)u.rw / u.ow; const int pq = q > 0.99 ? 5 : q >= 0.66 ? 2 : q >= 0.57 ? 1 : q >= 0.49 ? 0 : 3;
        ng_u(p, "CreationNodeMask", 1); ng_u(p, "VisibilityNodeMask", 1); ng_u(p, "Width", u.rw); ng_u(p, "Height", u.rh); ng_u(p, "OutWidth", u.ow); ng_u(p, "OutHeight", u.oh);
        ng_i(p, "PerfQualityValue", pq); ng_i(p, "DLSS.Feature.Create.Flags", 1 << 1 | 1 << 3); ng_i(p, "DLSS.Enable.Output.Subrects", 0);   // vectors of the small picture, depth 1 = near
        for (const char* n : {"DLAA", "UltraQuality", "Quality", "Balanced", "Performance", "UltraPerformance"}) ng_u(p, (std::string("DLSS.Hint.Render.Preset.") + n).c_str(), (unsigned)pr);
        VkCommandBuffer cmd = vk_xfer();
#ifdef TTT_DX12
        DxCmd& w = *dx(cmd); dx_flush(w); NgxR r = ng.create(w.l, 1, p, &ng.feat); dx_forget(w);
#else
        NgxR r = ng.create(cmd, 1, p, &ng.feat);
#endif
        vc->wrote = true;
        if (!ngx_ok(r) || !ng.feat) { printf("dlss: no se pudo preparar (%08X)\n", (unsigned)r); ng.feat = nullptr; return false; }
        memcpy(ng.sz, s4, sizeof s4); ng.preset = pr; fresh = true;
        static const char* PQ[6] = {"rendimiento", "equilibrado", "calidad", "ultra rendimiento", "", "nativo"}; printf("dlss: %dx%d a %dx%d, modo %s\n", u.rw, u.rh, u.ow, u.oh, PQ[pq]);
    }
    VkCommandBuffer cmd = vk_xfer();
    VkTex* in[4] = {&c, &z, &m, k}; static const char* const nm[4] = {"Color", "Depth", "MotionVectors", "DLSS.Input.Bias.Current.Color.Mask"};
#ifdef TTT_DX12
    DxCmd& w = *dx(cmd); auto res = [&](const char* n, VkTex* t, int st) { DxImg* i = t ? dx(t->img) : nullptr; if (i) dx_trans(w, i, 0, i->lv, st); ((void (*)(NgxPar*, const char*, ID3D12Resource*))p->vt[NG_SD12])(p, n, i ? i->r : nullptr); };
    for (int i = 0; i < 4; i++) res(nm[i], in[i], DX_SRV);
    res("Output", &o, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); dx_flush(w); NgxCmd cl = w.l;
#else
    NgxRes rs[5]; VkImageMemoryBarrier b[4]; int nb = 0;
    auto res = [&](int i, VkTex& t, bool rw) { memset(&rs[i], 0, sizeof rs[i]); rs[i].view = vk_tex_view(t); rs[i].img = t.img; rs[i].rg = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; rs[i].fmt = t.fmt; rs[i].w = (unsigned)t.w; rs[i].h = (unsigned)t.h; rs[i].type = 0; rs[i].rw = rw; return (void*)&rs[i]; };
    for (int i = 0; i < 4; i++) {
        ng_p(p, nm[i], in[i] ? res(i, *in[i], false) : nullptr); if (!in[i]) continue;
        VkImageMemoryBarrier& q = b[nb++]; q = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; q.oldLayout = VK_IMAGE_LAYOUT_GENERAL; q.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; q.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; q.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        q.srcQueueFamilyIndex = q.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; q.image = in[i]->img; q.subresourceRange = rs[i].rg;
    }
    ng_p(p, "Output", res(4, o, true)); NgxCmd cl = cmd;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, (uint32_t)nb, b);
#endif
    ng_f(p, "Jitter.Offset.X", u.jx); ng_f(p, "Jitter.Offset.Y", u.jy); ng_f(p, "MV.Scale.X", 1.0f); ng_f(p, "MV.Scale.Y", 1.0f); ng_f(p, "Sharpness", 0.0f); ng_i(p, "Reset", u.reset || fresh);
    ng_u(p, "DLSS.Render.Subrect.Dimensions.Width", u.rw); ng_u(p, "DLSS.Render.Subrect.Dimensions.Height", u.rh);
    ng_f(p, "DLSS.Pre.Exposure", 1.0f); ng_f(p, "DLSS.Exposure.Scale", 1.0f); ng_f(p, "FrameTimeDeltaInMsec", u.ms);
    NgxR r = ng.eval(cl, ng.feat, p, nullptr);
#ifdef TTT_DX12
    dx_forget(w);
#else
    for (int i = 0; i < nb; i++) { std::swap(b[i].oldLayout, b[i].newLayout); b[i].srcAccessMask = 0; b[i].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT; }
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, (uint32_t)nb, b);
    vc->pipe = VK_NULL_HANDLE; vc->key_ok = false; vc->dyn_ok = false; vc->set = VK_NULL_HANDLE;
#endif
    vc->wrote = true;
    if (!ngx_ok(r)) { static int n = 0; if (n++ < 3) printf("dlss: el cuadro no se pudo ampliar (%08X)\n", (unsigned)r); return false; }
    return true;
}
// ---- frame generation of NVIDIA (RTX 40 or newer), with its own model (nvngx_dlssg.dll)
static bool ng_fg_open() {
    if (ng.fg) return ng.fg > 0;
    ng.fg = -1; int dr = 0, ir = 0;
    if (!ng_base()) return false;
    if (GetFileAttributesW((ng.dir + L"\\nvngx_dlssg.dll").c_str()) == INVALID_FILE_ATTRIBUTES) { printf("generacion de cuadros: falta el archivo de NVIDIA (nvngx_dlssg.dll)\n"); return false; }
    if (!ng_has("FrameGeneration", dr, ir)) { printf("generacion de cuadros: esta tarjeta no ofrece la de NVIDIA (%08X)%s\n", (unsigned)ir, dr ? ", hace falta un controlador mas nuevo" : ""); return false; }
    if (!ngx_ok(ng.alloc(&ng.gp)) || !ng.gp) return false;
    ng.fg = 1; return true;
}
static void ng_fg_drop() { if (!ng.gfeat) return; vk_submit(); vk_idle(); ng.release(ng.gfeat); ng.gfeat = nullptr; }
static bool ng_fg_run(const GfxFrameGen& g, VkTex& c, VkTex& z, VkTex& m, VkTex& k, VkTex& o) {
    if (!ng_fg_open()) return false;
    NgxPar* p = ng.gp; bool fresh = false; const int s4[4] = {g.rw, g.rh, g.ow, g.oh};
    if (!ng.gfeat || memcmp(s4, ng.gsz, sizeof s4)) {
        ng_fg_drop();
        ng_u(p, "CreationNodeMask", 1); ng_u(p, "VisibilityNodeMask", 1); ng_u(p, "Width", g.ow); ng_u(p, "Height", g.oh); ng_u(p, "DLSSG.InternalWidth", g.rw); ng_u(p, "DLSSG.InternalHeight", g.rh); ng_u(p, "DLSSG.DynamicResolution", 0);
        VkCommandBuffer cmd = vk_xfer();
#ifdef TTT_DX12
        ng_u(p, "DLSSG.BackbufferFormat", DXGI_FORMAT_R8G8B8A8_UNORM); DxCmd& w = *dx(cmd); dx_flush(w); NgxR r = ng.create(w.l, 11, p, &ng.gfeat); dx_forget(w);
#else
        ng_u(p, "DLSSG.BackbufferFormat", VK_FORMAT_R8G8B8A8_UNORM); NgxR r = ng.create(cmd, 11, p, &ng.gfeat);
#endif
        vc->wrote = true;
        if (!ngx_ok(r) || !ng.gfeat) { printf("generacion de cuadros: la de NVIDIA no se pudo preparar (%08X)\n", (unsigned)r); ng.gfeat = nullptr; return false; }
        memcpy(ng.gsz, s4, sizeof s4); fresh = true; printf("generacion de cuadros: NVIDIA, 3D %dx%d, salida %dx%d\n", g.rw, g.rh, g.ow, g.oh); fflush(stdout);
    }
    VkCommandBuffer cmd = vk_xfer();
    VkTex* in[4] = {&c, &z, &m, &k}; static const char* const nm[4] = {"DLSSG.Backbuffer", "DLSSG.Depth", "DLSSG.MVecs", "DLSSG.HUDLess"}; static const char* const none[5] = {"DLSSG.UI", "DLSSG.UIAlpha", "DLSSG.BidirectionalDistortionField", "DLSSG.OutputReal", "DLSSG.OutputDisableInterpolation"};
#ifdef TTT_DX12
    DxCmd& w = *dx(cmd); auto set = [&](const char* n, ID3D12Resource* r) { ((void (*)(NgxPar*, const char*, ID3D12Resource*))p->vt[NG_SD12])(p, n, r); };
    auto res = [&](const char* n, VkTex& t, int st) { DxImg* i = dx(t.img); dx_trans(w, i, 0, i->lv, st); set(n, i->r); };
    for (int i = 0; i < 4; i++) res(nm[i], *in[i], DX_SRV);
    for (auto n : none) set(n, nullptr);
    res("DLSSG.OutputInterpolated", o, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); dx_flush(w); NgxCmd cl = w.l;
#else
    NgxRes rs[5]; VkImageMemoryBarrier b[4];
    auto res = [&](int i, VkTex& t, bool rw) { memset(&rs[i], 0, sizeof rs[i]); rs[i].view = vk_tex_view(t); rs[i].img = t.img; rs[i].rg = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; rs[i].fmt = t.fmt; rs[i].w = (unsigned)t.w; rs[i].h = (unsigned)t.h; rs[i].rw = rw; return (void*)&rs[i]; };
    for (int i = 0; i < 4; i++) {
        ng_p(p, nm[i], res(i, *in[i], false));
        b[i] = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b[i].oldLayout = VK_IMAGE_LAYOUT_GENERAL; b[i].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; b[i].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b[i].image = in[i]->img; b[i].subresourceRange = rs[i].rg;
    }
    for (auto n : none) ng_p(p, n, nullptr);
    ng_p(p, "DLSSG.OutputInterpolated", res(4, o, true)); NgxCmd cl = cmd;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 4, b);
#endif
    memcpy(ng.gm, g.mt, sizeof ng.gm);
    static const char* const mn[4] = {"DLSSG.CameraViewToClip", "DLSSG.ClipToCameraView", "DLSSG.ClipToPrevClip", "DLSSG.PrevClipToClip"}; for (int i = 0; i < 4; i++) ng_p(p, mn[i], ng.gm[i]);
    ng_p(p, "DLSSG.ClipToLensClip", nullptr);
    static const char* const ax[3] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; i++) { const std::string a = ax[i]; ng_f(p, ("DLSSG.CameraPos" + a).c_str(), g.eye[i]); ng_f(p, ("DLSSG.CameraUp" + a).c_str(), -g.up[i]); ng_f(p, ("DLSSG.CameraRight" + a).c_str(), g.right[i]); ng_f(p, ("DLSSG.CameraFwd" + a).c_str(), g.fwd[i]); }   // the pictures are stored upside down
    ng_u(p, "DLSSG.MultiFrameCount", 1); ng_u(p, "DLSSG.MultiFrameIndex", 1); ng_f(p, "DLSSG.JitterOffsetX", g.jx); ng_f(p, "DLSSG.JitterOffsetY", g.jy); ng_f(p, "DLSSG.MvecScaleX", 1.0f); ng_f(p, "DLSSG.MvecScaleY", 1.0f);
    ng_f(p, "DLSSG.CameraNear", g.znear); ng_f(p, "DLSSG.CameraFar", 1e6f); ng_f(p, "DLSSG.CameraFOV", g.fov); ng_f(p, "DLSSG.CameraAspectRatio", (float)g.ow / (float)g.oh);
    ng_u(p, "DLSSG.ColorBuffersHDR", 0); ng_u(p, "DLSSG.DepthInverted", 1); ng_u(p, "DLSSG.CameraMotionIncluded", 1); ng_u(p, "DLSSG.Reset", g.reset || fresh); ng_u(p, "DLSSG.NotRenderingGameFrames", 0); ng_u(p, "DLSSG.OrthoProjection", 0);
    ((void (*)(NgxPar*, const char*, unsigned long long))p->vt[NG_SU64])(p, "DLSSG.BackbufferFrameID", g.id);
    NgxR r = ng.eval(cl, ng.gfeat, p, nullptr);
#ifdef TTT_DX12
    dx_forget(w);
#else
    for (int i = 0; i < 4; i++) { std::swap(b[i].oldLayout, b[i].newLayout); b[i].srcAccessMask = 0; b[i].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT; }
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 4, b);
    vc->pipe = VK_NULL_HANDLE; vc->key_ok = false; vc->dyn_ok = false; vc->set = VK_NULL_HANDLE;
#endif
    vc->wrote = true;
    if (!ngx_ok(r)) { static int n = 0; if (n++ < 3) printf("generacion de cuadros: la de NVIDIA fallo (%08X)\n", (unsigned)r); return false; }
    return true;
}
