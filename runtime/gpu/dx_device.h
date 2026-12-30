#pragma once
#include <functional>

// DirectX 12 device under the engine of backend_vk.cpp: the Vulkan functions that engine uses, written over D3D12.
// d3d12.dll, dxgi.dll and d3dcompiler_47.dll are taken at run time (no import libraries).
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include "third_party/vulkan/vulkan.h"
#ifndef WIDL_EXPLICIT_AGGREGATE_RETURNS
#define WIDL_EXPLICIT_AGGREGATE_RETURNS   // methods that return structures, called the way Windows expects
#endif
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <d3dcommon.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "gpu/hlsl.h"

#ifndef GL_FRONT
#define GL_FRONT 0x0404
#define GL_BACK 0x0405
#endif
#ifndef GL_CCW
#define GL_CCW 0x0901
#endif

static VkInstance vk_inst = VK_NULL_HANDLE;
static VkPhysicalDevice vk_gpu = VK_NULL_HANDLE;
static VkDevice vk_dev = VK_NULL_HANDLE;
static VkQueue vk_queue = VK_NULL_HANDLE;
static uint32_t vk_family = 0;
static VkPipelineCache vk_pcache = VK_NULL_HANDLE;
static const VkFormat vk_depth_fmt = VK_FORMAT_D24_UNORM_S8_UINT;
static const VkDeviceSize vk_ubo_align = 256, vk_row_align = 256, vk_copy_align = 512;
static VkSampleCountFlags vk_samples = 1;
static const float vk_max_aniso = 16.0f;
static const int vk_max_tex = 16384;
static const bool vk_clamp = true;
static double vk_tick = 1.0;
static const uint32_t vk_max_sbuf = 1u << 27;
static std::string vk_vendor, vk_name, vk_version;
static const bool vk_pass2 = true;
typedef struct DxBuf* VmaAllocation;

static ID3D12Device* dx_dev = nullptr;
static ID3D12CommandQueue* dx_queue = nullptr;
static IDXGIFactory4* dx_fac = nullptr;
static ID3D12Fence* dx_fence = nullptr; static uint64_t dx_fence_n = 0;
static bool dx_tear = false;
static D3D12_HEAP_PROPERTIES dx_write_heap;
typedef HRESULT (WINAPI *DxSerialize)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
static DxSerialize dx_serialize = nullptr;
typedef HRESULT (WINAPI *DxCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
static DxCompile dx_compile = nullptr;
template <class T> static void dx_free(T*& p) { if (p) p->Release(); p = nullptr; }
static bool dx_ok(HRESULT r, const char* what) {
    if (SUCCEEDED(r)) return true;
    static std::atomic<int> n{0}; if (n++ < 20) printf("dx: %s fallo (0x%08lX)%s\n", what, (unsigned long)r, r == DXGI_ERROR_DEVICE_REMOVED || r == DXGI_ERROR_DEVICE_HUNG || r == DXGI_ERROR_DEVICE_RESET ? ", la tarjeta dejo de responder" : "");
    if (r == DXGI_ERROR_DEVICE_REMOVED || r == DXGI_ERROR_DEVICE_HUNG || r == DXGI_ERROR_DEVICE_RESET) gfx_device_lost(what);
    static std::atomic<bool> told{false}; if (dx_dev && r == DXGI_ERROR_DEVICE_REMOVED && !told.exchange(true)) printf("dx: motivo 0x%08lX\n", (unsigned long)dx_dev->GetDeviceRemovedReason());
    return false;
}

// ---- objects behind the handles
enum { DX_SRV = (int)D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | (int)D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, DX_LV = 15, DX_NONE = -1 };
struct DxImg { ID3D12Resource* r = nullptr; VkFormat f = VK_FORMAT_UNDEFINED; int w = 0, h = 0, lv = 1, sm = 1; bool dep = false; int st[DX_LV] = {}; };
struct DxBuf { ID3D12Resource* r = nullptr; uint64_t va = 0, n = 0; bool plain = false; uint64_t rd = 0; int rs = 0; };   // plain: its state never changes; rd, rs: command list that last read it and how
struct DxView { DxImg* i; D3D12_SHADER_RESOURCE_VIEW_DESC sd; D3D12_CPU_DESCRIPTOR_HANDLE at; bool has; };
struct DxSamp { D3D12_SAMPLER_DESC d; };
struct DxMod { std::vector<uint8_t> code; };
struct DxSL { std::vector<VkDescriptorSetLayoutBinding> b; int srv = 0; };
struct DxPL { ID3D12RootSignature* rs = nullptr; DxSL* sl; int ubo = -1, srv = -1, smp = -1, uav = -1, pc = -1; std::vector<std::pair<uint32_t, int>> bufs; };
struct DxPipe {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{}; std::vector<D3D12_INPUT_ELEMENT_DESC> in; std::vector<uint8_t> vs, ps; UINT stride[17] = {}; int nb = 0;
    bool sten = false, ca = false; DxPL* pl = nullptr; ID3D12PipelineState* cs = nullptr;
    std::mutex mx; std::vector<std::pair<uint32_t, ID3D12PipelineState*>> v;   // one state per pair of stencil masks: in D3D12 they are part of it
};
struct DxPass { VkFormat c = VK_FORMAT_UNDEFINED, z = VK_FORMAT_UNDEFINED; int sm = 1; bool res = false; };
struct DxFb { DxView* v[2] = {}; int n = 0; };
struct DxSet { DxSL* sl; UINT srv; D3D12_GPU_DESCRIPTOR_HANDLE smp; int heap; DxBuf* ubo; std::vector<DxImg*> img; std::vector<std::pair<uint32_t, DxBuf*>> bufs; DxBuf* out; };
struct DxDP { std::vector<UINT> chunk; UINT at = 0; std::deque<DxSet> sets; size_t n = 0, max = 0; };
struct DxFen { std::atomic<uint64_t> v{~0ull}; };
struct DxQP { ID3D12QueryHeap* h = nullptr; ID3D12Resource* rb = nullptr; uint32_t n = 0, used = 0; };
struct DxLoc { int first[DX_LV], cur[DX_LV]; };
struct DxCmd {
    ID3D12CommandAllocator *al = nullptr, *al0 = nullptr; ID3D12GraphicsCommandList *l = nullptr, *l0 = nullptr; ID3D12GraphicsCommandList1* l1 = nullptr;   // l0: state changes needed before l
    uint64_t id = 0;
    std::unordered_map<DxImg*, DxLoc> loc; uint64_t ep = 1; std::vector<D3D12_RESOURCE_BARRIER> bar; std::vector<std::pair<DxBuf*, int>> wrote;
    DxPipe *pipe = nullptr, *cpipe = nullptr; DxSet *set = nullptr, *cset = nullptr; uint32_t off = 0, coff = 0;   // c: compute
    DxBuf* vb[17] = {}; int nvb = 0; DxBuf* ib = nullptr;
    D3D12_VIEWPORT vp{}; D3D12_RECT sc{}; float bc[4] = {}; UINT rm = 255, wm = 255, ref = 0;
    DxFb* fb = nullptr; DxPass* pass = nullptr;
    ID3D12PipelineState* now = nullptr; ID3D12RootSignature* rs = nullptr; int heap = -1; bool d_vb = true, d_ib = true, d_dyn = true, d_rt = true; DxSet* set_now = nullptr; uint32_t off_now = 0; uint64_t set_ep = 0;
    std::vector<UINT> tmp; UINT tmp_at = 0; ID3D12DescriptorHeap *rtv = nullptr, *dsv = nullptr; UINT rtv_at = 0, dsv_at = 0;
    std::vector<ID3D12Resource*> trash; std::vector<DxQP*> qp;
};
struct DxPool { std::vector<DxCmd*> c; };
struct DxSurf { HWND h; };
struct DxChain { IDXGISwapChain3* c = nullptr; std::vector<DxImg*> img; int sync = 0; bool tear = false; UINT flags = 0; };
#define DXH(V, D) static inline D* dx(V h) { return (D*)h; } static inline V vk_h(D* p, V*) { return (V)p; }
DXH(VkImage, DxImg) DXH(VkBuffer, DxBuf) DXH(VkImageView, DxView) DXH(VkSampler, DxSamp) DXH(VkShaderModule, DxMod) DXH(VkDescriptorSetLayout, DxSL) DXH(VkPipelineLayout, DxPL) DXH(VkPipeline, DxPipe)
DXH(VkRenderPass, DxPass) DXH(VkFramebuffer, DxFb) DXH(VkDescriptorSet, DxSet) DXH(VkDescriptorPool, DxDP) DXH(VkFence, DxFen) DXH(VkQueryPool, DxQP) DXH(VkCommandBuffer, DxCmd) DXH(VkCommandPool, DxPool)
DXH(VkSurfaceKHR, DxSurf) DXH(VkSwapchainKHR, DxChain)
#undef DXH

static DXGI_FORMAT dx_fmt(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM; case VK_FORMAT_B8G8R8A8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM; case VK_FORMAT_R16G16B16A16_SFLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case VK_FORMAT_R8_UNORM: return DXGI_FORMAT_R8_UNORM; case VK_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_D24_UNORM_S8_UINT; case VK_FORMAT_R32_SFLOAT: return DXGI_FORMAT_R32_FLOAT;
    case VK_FORMAT_R32G32_SFLOAT: return DXGI_FORMAT_R32G32_FLOAT; case VK_FORMAT_R32G32B32_SFLOAT: return DXGI_FORMAT_R32G32B32_FLOAT; case VK_FORMAT_R32G32B32A32_SFLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case VK_FORMAT_R8G8B8A8_SNORM: return DXGI_FORMAT_R8G8B8A8_SNORM;
    default: break;
    }
    static int n = 0; if (n++ < 5) printf("dx: formato %d sin equivalente\n", (int)f);
    return DXGI_FORMAT_R8G8B8A8_UNORM;
}

// ---- descriptors: one big heap for the textures, blocks of 256; samplers in heaps of 2048, one run per combination
static const UINT DX_HEAP = 262144, DX_BLK = 256;
static ID3D12DescriptorHeap* dx_heap = nullptr; static UINT dx_inc = 0, dx_sinc = 0, dx_rinc = 0, dx_dinc = 0;
static D3D12_CPU_DESCRIPTOR_HANDLE dx_hc; static D3D12_GPU_DESCRIPTOR_HANDLE dx_hg;
static std::mutex dx_mx; static std::vector<UINT> dx_blk;
struct DxSmpHeap { ID3D12DescriptorHeap* h; UINT at; };
static std::vector<DxSmpHeap> dx_smp; static std::unordered_map<std::string, std::pair<int, UINT>> dx_smp_by;
struct DxCpuHeap { ID3D12DescriptorHeap* h; };
static std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> dx_free_v[2];   // places for the views of targets: color, depth
static UINT dx_block() { std::lock_guard<std::mutex> g(dx_mx); if (dx_blk.empty()) { static int n = 0; if (n++ < 3) printf("dx: sin lugar para mas texturas\n"); return 0; } UINT b = dx_blk.back(); dx_blk.pop_back(); return b; }
static void dx_unblock(const std::vector<UINT>& b) { std::lock_guard<std::mutex> g(dx_mx); for (UINT x : b) if (x) dx_blk.push_back(x); }
static D3D12_CPU_DESCRIPTOR_HANDLE dx_at(UINT i) { D3D12_CPU_DESCRIPTOR_HANDLE h = dx_hc; h.ptr += (SIZE_T)i * dx_inc; return h; }
static D3D12_GPU_DESCRIPTOR_HANDLE dx_gat(UINT i) { D3D12_GPU_DESCRIPTOR_HANDLE h = dx_hg; h.ptr += (UINT64)i * dx_inc; return h; }
static ID3D12DescriptorHeap* dx_make_heap(D3D12_DESCRIPTOR_HEAP_TYPE t, UINT n, bool vis) {
    D3D12_DESCRIPTOR_HEAP_DESC d{t, n, vis ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0}; ID3D12DescriptorHeap* h = nullptr;
    dx_ok(dx_dev->CreateDescriptorHeap(&d, __uuidof(ID3D12DescriptorHeap), (void**)&h), "la tabla de texturas"); return h;
}
static D3D12_CPU_DESCRIPTOR_HANDLE dx_view_place(int k) {
    std::lock_guard<std::mutex> g(dx_mx);
    if (dx_free_v[k].empty()) {
        ID3D12DescriptorHeap* h = dx_make_heap(k ? D3D12_DESCRIPTOR_HEAP_TYPE_DSV : D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 512, false);
        D3D12_CPU_DESCRIPTOR_HANDLE c = h->GetCPUDescriptorHandleForHeapStart();
        for (int i = 511; i >= 0; i--) { D3D12_CPU_DESCRIPTOR_HANDLE q = c; q.ptr += (SIZE_T)i * (k ? dx_dinc : dx_rinc); dx_free_v[k].push_back(q); }
    }
    D3D12_CPU_DESCRIPTOR_HANDLE r = dx_free_v[k].back(); dx_free_v[k].pop_back(); return r;
}
static D3D12_RENDER_TARGET_VIEW_DESC dx_rtv_desc(const DxImg& i, UINT l) { D3D12_RENDER_TARGET_VIEW_DESC d{}; d.Format = dx_fmt(i.f); d.ViewDimension = i.sm > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D; if (i.sm == 1) d.Texture2D.MipSlice = l; return d; }
static D3D12_DEPTH_STENCIL_VIEW_DESC dx_dsv_desc(const DxImg& i) { D3D12_DEPTH_STENCIL_VIEW_DESC d{}; d.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; d.ViewDimension = i.sm > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D; return d; }
static D3D12_SHADER_RESOURCE_VIEW_DESC dx_srv_desc(const DxImg& i, UINT l, UINT n, bool sten = false) {
    D3D12_SHADER_RESOURCE_VIEW_DESC d{}; d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    d.Format = !i.dep ? dx_fmt(i.f) : sten ? DXGI_FORMAT_X24_TYPELESS_G8_UINT : DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    if (i.sm > 1) { d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS; return d; }
    d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; d.Texture2D.MostDetailedMip = l; d.Texture2D.MipLevels = n; d.Texture2D.PlaneSlice = i.dep && sten ? 1 : 0;
    return d;
}

// ---- states of the textures. Each command list only knows its own changes; the first state it needs is reached when it is submitted
static void dx_push(std::vector<D3D12_RESOURCE_BARRIER>& v, ID3D12Resource* r, UINT sub, int a, int b) {
    if (a == b) return;
    D3D12_RESOURCE_BARRIER k{}; k.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; k.Transition.pResource = r; k.Transition.Subresource = sub; k.Transition.StateBefore = (D3D12_RESOURCE_STATES)a; k.Transition.StateAfter = (D3D12_RESOURCE_STATES)b; v.push_back(k);
}
static void dx_move(std::vector<D3D12_RESOURCE_BARRIER>& v, const DxImg& i, int l, int a, int b) { dx_push(v, i.r, (UINT)l, a, b); if (i.dep) dx_push(v, i.r, (UINT)(l + i.lv), a, b); }
static void dx_trans(DxCmd& c, DxImg* i, int l0, int n, int st) {
    auto it = c.loc.find(i);
    if (it == c.loc.end()) { DxLoc z; for (int k = 0; k < DX_LV; k++) z.first[k] = z.cur[k] = DX_NONE; it = c.loc.emplace(i, z).first; }
    DxLoc& z = it->second;
    if (n >= i->lv && i->lv * (i->dep ? 2 : 1) > 1) {   // everything from the same state: one change
        bool one = z.cur[0] != DX_NONE; for (int l = 1; l < i->lv && one; l++) one = z.cur[l] == z.cur[0];
        if (one) { if (z.cur[0] != st) { dx_push(c.bar, i->r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, z.cur[0], st); for (int l = 0; l < i->lv; l++) z.cur[l] = st; c.ep++; } return; }
    }
    for (int l = l0; l < std::min(l0 + n, i->lv); l++) {
        if (z.cur[l] == st) continue;
        if (z.cur[l] == DX_NONE) z.first[l] = st; else dx_move(c.bar, *i, l, z.cur[l], st);
        z.cur[l] = st; c.ep++;
    }
}
static void dx_flush(DxCmd& c) { if (!c.bar.empty()) { c.l->ResourceBarrier((UINT)c.bar.size(), c.bar.data()); c.bar.clear(); } }
static void dx_read(DxCmd& c, DxBuf* b, int st) { if (b->plain) return; if (b->rd != c.id) { b->rd = c.id; b->rs = 0; } b->rs |= st; }
static void dx_write(DxCmd& c, DxBuf* b, int st) {
    if (b->plain) return;
    int was = b->rd == c.id ? b->rs : 0;
    for (auto& w : c.wrote) if (w.first == b) { if (w.second != st) { dx_push(c.bar, b->r, 0, w.second, st); w.second = st; } return; }
    if (was) dx_push(c.bar, b->r, 0, was, st);
    c.wrote.push_back({b, st}); b->rd = 0;
}

// ---- memory
static VkResult dx_buffer(VkDeviceSize n, const D3D12_HEAP_PROPERTIES& hp, D3D12_RESOURCE_FLAGS f, D3D12_RESOURCE_STATES st, ID3D12Resource** r) {
    D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = n; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = f;
    return dx_ok(dx_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, st, nullptr, __uuidof(ID3D12Resource), (void**)r), "reservar un bufer") ? VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
}
static void vk_buffer_make(VkDeviceSize n, VkBufferUsageFlags u, bool write, VkBuffer* b, VmaAllocation* m, uint8_t** map) {
    DxBuf* o = new DxBuf; o->n = (n + 255) / 256 * 256; bool work = write && (u & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); o->plain = !work;
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = write ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK;
    VkResult r = work ? dx_buffer(o->n, dx_write_heap, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON, &o->r)
                      : dx_buffer(o->n, hp, D3D12_RESOURCE_FLAG_NONE, write ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, &o->r);
    *b = VK_NULL_HANDLE; *m = nullptr; *map = nullptr;
    if (r != VK_SUCCESS) { delete o; return; }
    D3D12_RANGE no{0, 0}; o->r->Map(0, write ? &no : nullptr, (void**)map);
    o->va = o->r->GetGPUVirtualAddress();
    *b = (VkBuffer)o; *m = o;
}
static const bool vk_local = true;
static void vk_buffer_local(VkDeviceSize n, VkBuffer* b, VmaAllocation* m) {   // memory of the card: filled only by copies and compute
    DxBuf* o = new DxBuf; o->n = (n + 255) / 256 * 256; D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; *b = VK_NULL_HANDLE; *m = nullptr;
    if (dx_buffer(o->n, hp, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON, &o->r) != VK_SUCCESS) { delete o; return; }
    o->va = o->r->GetGPUVirtualAddress(); *b = (VkBuffer)o; *m = o;
}
static void* vk_vma = nullptr;
struct VmaAllocationCreateInfo { int usage; }; enum { VMA_MEMORY_USAGE_AUTO };
static void vmaDestroyBuffer(void*, VkBuffer b, VmaAllocation) { DxBuf* o = dx(b); if (!o) return; dx_free(o->r); delete o; }
static void vmaInvalidateAllocation(void*, VmaAllocation, VkDeviceSize, VkDeviceSize) {}
static VkResult vmaCreateImage(void*, const VkImageCreateInfo* ii, const VmaAllocationCreateInfo*, VkImage* img, VmaAllocation* m, void*) {
    DxImg* o = new DxImg; o->f = ii->format; o->w = (int)ii->extent.width; o->h = (int)ii->extent.height; o->lv = (int)ii->mipLevels; o->sm = (int)ii->samples; o->dep = ii->format == VK_FORMAT_D24_UNORM_S8_UINT;
    D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = o->w; d.Height = o->h; d.DepthOrArraySize = 1; d.MipLevels = (UINT16)o->lv; d.SampleDesc.Count = o->sm;
    d.Format = o->dep ? DXGI_FORMAT_R24G8_TYPELESS : dx_fmt(o->f); d.Flags = o->dep ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : (ii->usage & VK_IMAGE_USAGE_STORAGE_BIT) ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_CLEAR_VALUE cv{}; cv.Format = o->dep ? DXGI_FORMAT_D24_UNORM_S8_UINT : d.Format;
    const int st = o->dep ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET; for (int& s : o->st) s = st;   // the engine clears every new texture first
    *img = VK_NULL_HANDLE; *m = nullptr;
    if (!dx_ok(dx_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, (D3D12_RESOURCE_STATES)st, &cv, __uuidof(ID3D12Resource), (void**)&o->r), "reservar una textura")) { delete o; return VK_ERROR_OUT_OF_DEVICE_MEMORY; }
    *img = (VkImage)o; return VK_SUCCESS;
}
static void vmaDestroyImage(void*, VkImage i, VmaAllocation) { DxImg* o = dx(i); if (!o) return; dx_free(o->r); delete o; }
static VkResult vkCreateImageView(VkDevice, const VkImageViewCreateInfo* vi, const void*, VkImageView* o) {
    DxView* v = new DxView{}; v->i = dx(vi->image); const DxImg& i = *v->i;
    v->sd = dx_srv_desc(i, vi->subresourceRange.baseMipLevel, vi->subresourceRange.levelCount);
    if (vi->subresourceRange.levelCount == 1 && (!i.dep || (vi->subresourceRange.aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT))) {   // usable as a target
        v->has = true; v->at = dx_view_place(i.dep);
        if (i.dep) { auto d = dx_dsv_desc(i); dx_dev->CreateDepthStencilView(i.r, &d, v->at); } else { auto d = dx_rtv_desc(i, 0); dx_dev->CreateRenderTargetView(i.r, &d, v->at); }
    }
    *o = (VkImageView)v; return VK_SUCCESS;
}
static void vkDestroyImageView(VkDevice, VkImageView h, const void*) {
    DxView* v = dx(h); if (!v) return;
    if (v->has) { std::lock_guard<std::mutex> g(dx_mx); dx_free_v[v->sd.Format == DXGI_FORMAT_R24_UNORM_X8_TYPELESS].push_back(v->at); }
    delete v;
}
static VkResult vkCreateSampler(VkDevice, const VkSamplerCreateInfo* s, const void*, VkSampler* o) {
    DxSamp* q = new DxSamp{}; bool mi = s->minFilter == VK_FILTER_LINEAR, ma = s->magFilter == VK_FILTER_LINEAR, mp = s->mipmapMode == VK_SAMPLER_MIPMAP_MODE_LINEAR;
    q->d.Filter = s->anisotropyEnable ? D3D12_FILTER_ANISOTROPIC : (D3D12_FILTER)((mi ? 0x10 : 0) | (ma ? 0x4 : 0) | (mp ? 1 : 0));
    auto w = [](VkSamplerAddressMode m) { return m == VK_SAMPLER_ADDRESS_MODE_REPEAT ? D3D12_TEXTURE_ADDRESS_MODE_WRAP : D3D12_TEXTURE_ADDRESS_MODE_CLAMP; };
    q->d.AddressU = w(s->addressModeU); q->d.AddressV = w(s->addressModeV); q->d.AddressW = w(s->addressModeW);
    q->d.MipLODBias = s->mipLodBias; q->d.MaxAnisotropy = s->anisotropyEnable ? (UINT)s->maxAnisotropy : 1; q->d.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER; q->d.MaxLOD = s->maxLod;
    *o = (VkSampler)q; return VK_SUCCESS;
}

// ---- programs
static std::unordered_map<uint64_t, std::vector<uint8_t>> dx_code; static bool dx_code_new = false;   // compiled shaders, kept in dx_shaders.bin
static uint64_t dx_hash(const void* d, size_t n) { uint64_t h = 1469598103934665603ull; const uint8_t* p = (const uint8_t*)d; for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull; return h; }
static std::string dx_file() { const char* e = getenv("TTT_VK_CACHE"); return (e && *e ? std::string(e) + "/" : std::string()) + "dx_shaders.bin"; }
static const uint32_t DX_MAGIC = 0x31435844u;
static void dx_code_load() {
    FILE* f = fopen(dx_file().c_str(), "rb"); if (!f) return;
    uint32_t m = 0, n = 0; if (fread(&m, 4, 1, f) == 1 && m == DX_MAGIC && fread(&n, 4, 1, f) == 1)
        for (uint32_t i = 0; i < n && i < 65536; i++) { uint64_t h[2]; uint32_t s; if (fread(h, 8, 2, f) != 2 || fread(&s, 4, 1, f) != 1 || s > (16u << 20)) break; std::vector<uint8_t> d(s); if (fread(d.data(), 1, s, f) != s || dx_hash(d.data(), s) != h[1]) break; dx_code[h[0]] = std::move(d); }
    fclose(f); printf("dx: %zu programas ya compilados de otras partidas\n", dx_code.size());
}
static void dx_code_save() {
    std::lock_guard<std::mutex> g(dx_mx); if (!dx_code_new) return; dx_code_new = false;
    std::string p = dx_file(), t = p + ".tmp"; FILE* f = fopen(t.c_str(), "wb"); if (!f) return;
    uint32_t hd[2] = {DX_MAGIC, (uint32_t)dx_code.size()}; bool ok = fwrite(hd, 4, 2, f) == 2;
    for (auto& e : dx_code) { uint64_t h[2] = {e.first, dx_hash(e.second.data(), e.second.size())}; uint32_t s = (uint32_t)e.second.size(); ok = ok && fwrite(h, 8, 2, f) == 2 && fwrite(&s, 4, 1, f) == 1 && fwrite(e.second.data(), 1, s, f) == s; }
    ok = !fclose(f) && ok; if (ok) MoveFileExA(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING); else remove(t.c_str());
}
static bool dx_build(const std::string& s, const char* target, std::vector<uint8_t>& out) {
    static const UINT lv = [] { const char* q = getenv("TTT_DX_OPT"); int v = q && *q ? atoi(q) : 1; return v == 0 ? 1u << 14 : v == 3 ? 1u << 15 : v == 2 ? 3u << 14 : 0u; }();   // D3DCOMPILE_OPTIMIZATION_LEVEL
    ID3DBlob *b = nullptr, *e = nullptr; auto t0 = std::chrono::steady_clock::now();
    HRESULT r = dx_compile(s.data(), s.size(), nullptr, nullptr, nullptr, "main", target, lv, 0, &b, &e);
    int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(); if (ms > 300) printf("dx: programa de %zu KB compilado en %d ms\n", s.size() / 1024, ms);
    if (FAILED(r)) { static int n = 0; if (n++ < 6) printf("dx: programa %s sin compilar (0x%08lX): %.1200s\n", target, (unsigned long)r, e ? (const char*)e->GetBufferPointer() : ""); }
    else { const uint8_t* p = (const uint8_t*)b->GetBufferPointer(); out.assign(p, p + b->GetBufferSize()); }
    dx_free(b); dx_free(e); return SUCCEEDED(r);
}
static VkResult vkCreateShaderModule(VkDevice, const VkShaderModuleCreateInfo* mi, const void*, VkShaderModule* o) {
    static const uint64_t ver = 1;   // changes when the translation does
    DxMod* m = new DxMod; *o = (VkShaderModule)m; uint64_t h = dx_hash(mi->pCode, mi->codeSize) ^ ver * 0x9E3779B97F4A7C15ull;
    { std::lock_guard<std::mutex> g(dx_mx); auto e = dx_code.find(h); if (e != dx_code.end()) { m->code = e->second; return VK_SUCCESS; } }
    std::vector<uint32_t> c(mi->pCode, mi->pCode + mi->codeSize / 4); std::string s, log;
    int st = -1; for (size_t i = 5; i < c.size();) { if ((c[i] & 0xFFFF) == 15) { st = (int)c[i + 1]; break; } size_t n = c[i] >> 16; if (!n) break; i += n; }
    if (!spv_to_hlsl(c, s, log)) { printf("dx: programa sin traducir: %s\n", log.c_str()); return VK_SUCCESS; }
    const char* dump = getenv("TTT_DX_DUMP"); if (dump && *dump == '1') { char f[64]; snprintf(f, sizeof f, "dx_%016llX.hlsl", (unsigned long long)h); if (FILE* q = fopen(f, "wb")) { fwrite(s.data(), 1, s.size(), q); fclose(q); } }
    if (dx_build(s, st == 0 ? "vs_5_1" : st == 5 ? "cs_5_1" : "ps_5_1", m->code)) { std::lock_guard<std::mutex> g(dx_mx); dx_code[h] = m->code; dx_code_new = true; }
    return VK_SUCCESS;
}
static void vkDestroyShaderModule(VkDevice, VkShaderModule m, const void*) { delete dx(m); }
static VkResult vkCreateDescriptorSetLayout(VkDevice, const VkDescriptorSetLayoutCreateInfo* li, const void*, VkDescriptorSetLayout* o) {
    DxSL* s = new DxSL; s->b.assign(li->pBindings, li->pBindings + li->bindingCount); for (auto& b : s->b) if (b.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) s->srv += (int)b.descriptorCount;
    *o = (VkDescriptorSetLayout)s; return VK_SUCCESS;
}
static void vkDestroyDescriptorSetLayout(VkDevice, VkDescriptorSetLayout s, const void*) { delete dx(s); }
static ID3D12RootSignature* dx_root(const D3D12_ROOT_SIGNATURE_DESC& d) {
    ID3DBlob *b = nullptr, *e = nullptr; ID3D12RootSignature* r = nullptr;
    if (dx_ok(dx_serialize(&d, D3D_ROOT_SIGNATURE_VERSION_1_0, &b, &e), "la firma de un programa")) dx_ok(dx_dev->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&r), "la firma de un programa");
    else if (e) printf("dx: %s\n", (const char*)e->GetBufferPointer());
    dx_free(b); dx_free(e); return r;
}
static VkResult vkCreatePipelineLayout(VkDevice, const VkPipelineLayoutCreateInfo* pi, const void*, VkPipelineLayout* o) {
    DxPL* p = new DxPL; p->sl = dx(pi->pSetLayouts[0]);
    std::vector<D3D12_ROOT_PARAMETER> rp; std::vector<D3D12_DESCRIPTOR_RANGE> rg[2]; UINT at = 0;
    auto root = [&](D3D12_ROOT_PARAMETER_TYPE t, UINT b) { D3D12_ROOT_PARAMETER q{}; q.ParameterType = t; q.Descriptor.RegisterSpace = b + 1; rp.push_back(q); return (int)rp.size() - 1; };
    for (auto& b : p->sl->b) {
        if (b.descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) p->ubo = root(D3D12_ROOT_PARAMETER_TYPE_CBV, b.binding);
        else if (b.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) { if (b.binding == SPV_OUT_BINDING) p->uav = root(D3D12_ROOT_PARAMETER_TYPE_UAV, b.binding); else p->bufs.push_back({b.binding, root(D3D12_ROOT_PARAMETER_TYPE_SRV, b.binding)}); }
        else { for (int k = 0; k < 2; k++) rg[k].push_back({k ? D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER : D3D12_DESCRIPTOR_RANGE_TYPE_SRV, b.descriptorCount, 0, b.binding + 1, at}); at += b.descriptorCount; }
    }
    if (at) for (int k = 0; k < 2; k++) { D3D12_ROOT_PARAMETER q{}; q.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; q.DescriptorTable.NumDescriptorRanges = (UINT)rg[k].size(); q.DescriptorTable.pDescriptorRanges = rg[k].data(); (k ? p->smp : p->srv) = (int)rp.size(); rp.push_back(q); }
    if (pi->pushConstantRangeCount) { D3D12_ROOT_PARAMETER q{}; q.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; q.Constants.RegisterSpace = 100; q.Constants.Num32BitValues = pi->pPushConstantRanges[0].size / 4; q.Constants.Num32BitValues = 4; p->pc = (int)rp.size(); rp.push_back(q); }
    D3D12_ROOT_SIGNATURE_DESC d{}; d.NumParameters = (UINT)rp.size(); d.pParameters = rp.data(); d.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    p->rs = dx_root(d); *o = (VkPipelineLayout)p; return p->rs ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
}
static void vkDestroyPipelineLayout(VkDevice, VkPipelineLayout h, const void*) { DxPL* p = dx(h); if (p) { dx_free(p->rs); delete p; } }
static VkResult vkCreateRenderPass(VkDevice, const VkRenderPassCreateInfo* ri, const void*, VkRenderPass* o) {
    DxPass* p = new DxPass; for (uint32_t i = 0; i < ri->attachmentCount; i++) { const auto& a = ri->pAttachments[i]; (a.format == VK_FORMAT_D24_UNORM_S8_UINT ? p->z : p->c) = a.format; p->sm = (int)a.samples; }
    *o = (VkRenderPass)p; return VK_SUCCESS;
}
static D3D12_BLEND dx_blend(VkBlendFactor f, bool a) {
    switch (f) {
    case VK_BLEND_FACTOR_ZERO: return D3D12_BLEND_ZERO; case VK_BLEND_FACTOR_ONE: return D3D12_BLEND_ONE;
    case VK_BLEND_FACTOR_SRC_COLOR: return a ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_SRC_COLOR; case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR: return a ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_INV_SRC_COLOR;
    case VK_BLEND_FACTOR_DST_COLOR: return a ? D3D12_BLEND_DEST_ALPHA : D3D12_BLEND_DEST_COLOR; case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return a ? D3D12_BLEND_INV_DEST_ALPHA : D3D12_BLEND_INV_DEST_COLOR;
    case VK_BLEND_FACTOR_SRC_ALPHA: return D3D12_BLEND_SRC_ALPHA; case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA: return D3D12_BLEND_INV_SRC_ALPHA;
    case VK_BLEND_FACTOR_DST_ALPHA: return D3D12_BLEND_DEST_ALPHA; case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return D3D12_BLEND_INV_DEST_ALPHA;
    case VK_BLEND_FACTOR_CONSTANT_COLOR: case VK_BLEND_FACTOR_CONSTANT_ALPHA: return D3D12_BLEND_BLEND_FACTOR;
    case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR: case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return D3D12_BLEND_INV_BLEND_FACTOR;
    case VK_BLEND_FACTOR_SRC1_COLOR: return a ? D3D12_BLEND_SRC1_ALPHA : D3D12_BLEND_SRC1_COLOR; case VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR: return a ? D3D12_BLEND_INV_SRC1_ALPHA : D3D12_BLEND_INV_SRC1_COLOR;
    case VK_BLEND_FACTOR_SRC1_ALPHA: return D3D12_BLEND_SRC1_ALPHA; case VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA: return D3D12_BLEND_INV_SRC1_ALPHA;
    case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE: return a ? D3D12_BLEND_ONE : D3D12_BLEND_SRC_ALPHA_SAT;
    default: return D3D12_BLEND_ONE;
    }
}
static ID3D12PipelineState* dx_state(DxPipe& p, UINT rm, UINT wm) {
    if (!p.sten) rm = wm = 255;
    uint32_t k = rm << 8 | wm; std::lock_guard<std::mutex> g(p.mx);
    for (auto& e : p.v) if (e.first == k) return e.second;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = p.d; d.DepthStencilState.StencilReadMask = (UINT8)rm; d.DepthStencilState.StencilWriteMask = (UINT8)wm;
    ID3D12PipelineState* s = nullptr; dx_ok(dx_dev->CreateGraphicsPipelineState(&d, __uuidof(ID3D12PipelineState), (void**)&s), "un estado de dibujo");
    p.v.push_back({k, s}); return s;
}
static VkResult vkCreateGraphicsPipelines(VkDevice, VkPipelineCache, uint32_t, const VkGraphicsPipelineCreateInfo* pi, const void*, VkPipeline* o) {
    DxPipe* p = new DxPipe; auto& d = p->d; p->pl = dx(pi->layout); d.pRootSignature = p->pl->rs;
    p->vs = dx(pi->pStages[0].module)->code; p->ps = dx(pi->pStages[1].module)->code;
    if (p->vs.empty() || p->ps.empty()) { delete p; return VK_ERROR_INITIALIZATION_FAILED; }
    d.VS = {p->vs.data(), p->vs.size()}; d.PS = {p->ps.data(), p->ps.size()};
    const auto& vi = *pi->pVertexInputState; p->nb = (int)vi.vertexBindingDescriptionCount;
    for (uint32_t i = 0; i < vi.vertexBindingDescriptionCount; i++) p->stride[vi.pVertexBindingDescriptions[i].binding] = vi.pVertexBindingDescriptions[i].stride;
    for (uint32_t i = 0; i < vi.vertexAttributeDescriptionCount; i++) { const auto& a = vi.pVertexAttributeDescriptions[i]; p->in.push_back({"TEXCOORD", a.location, dx_fmt(a.format), a.binding, a.offset, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}); }
    d.InputLayout = {p->in.data(), (UINT)p->in.size()}; d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    const auto& rs = *pi->pRasterizationState; d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = rs.cullMode == VK_CULL_MODE_NONE ? D3D12_CULL_MODE_NONE : rs.cullMode == VK_CULL_MODE_FRONT_BIT ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_BACK;
    d.RasterizerState.FrontCounterClockwise = rs.frontFace == VK_FRONT_FACE_COUNTER_CLOCKWISE; d.RasterizerState.DepthClipEnable = !rs.depthClampEnable;
    d.SampleDesc.Count = pi->pMultisampleState->rasterizationSamples; d.SampleMask = 0xFFFFFFFFu; d.RasterizerState.MultisampleEnable = d.SampleDesc.Count > 1;
    const auto& ds = *pi->pDepthStencilState; d.DepthStencilState.DepthEnable = ds.depthTestEnable; d.DepthStencilState.DepthWriteMask = ds.depthWriteEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO; d.DepthStencilState.DepthFunc = (D3D12_COMPARISON_FUNC)(ds.depthCompareOp + 1);
    d.DepthStencilState.StencilEnable = p->sten = ds.stencilTestEnable; auto so = [](VkStencilOp s) { static const D3D12_STENCIL_OP m[] = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_ZERO, D3D12_STENCIL_OP_REPLACE, D3D12_STENCIL_OP_INCR_SAT, D3D12_STENCIL_OP_DECR_SAT, D3D12_STENCIL_OP_INVERT, D3D12_STENCIL_OP_INCR, D3D12_STENCIL_OP_DECR}; return m[s & 7]; };
    d.DepthStencilState.FrontFace = {so(ds.front.failOp), so(ds.front.depthFailOp), so(ds.front.passOp), (D3D12_COMPARISON_FUNC)(ds.front.compareOp + 1)}; d.DepthStencilState.BackFace = d.DepthStencilState.FrontFace;
    for (auto& t : d.BlendState.RenderTarget) { t.SrcBlend = t.SrcBlendAlpha = D3D12_BLEND_ONE; t.DestBlend = t.DestBlendAlpha = D3D12_BLEND_ZERO; t.BlendOp = t.BlendOpAlpha = D3D12_BLEND_OP_ADD; t.LogicOp = D3D12_LOGIC_OP_NOOP; t.RenderTargetWriteMask = 15; }
    if (pi->pColorBlendState->attachmentCount) {
        const auto& b = pi->pColorBlendState->pAttachments[0]; auto& t = d.BlendState.RenderTarget[0]; t.BlendEnable = b.blendEnable; t.RenderTargetWriteMask = (UINT8)b.colorWriteMask;
        if (b.blendEnable) { t.SrcBlend = dx_blend(b.srcColorBlendFactor, false); t.DestBlend = dx_blend(b.dstColorBlendFactor, false); t.SrcBlendAlpha = dx_blend(b.srcAlphaBlendFactor, true); t.DestBlendAlpha = dx_blend(b.dstAlphaBlendFactor, true); t.BlendOp = (D3D12_BLEND_OP)(b.colorBlendOp + 1); t.BlendOpAlpha = (D3D12_BLEND_OP)(b.alphaBlendOp + 1); }
        auto ca = [](VkBlendFactor f) { return f == VK_BLEND_FACTOR_CONSTANT_ALPHA || f == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA; }; p->ca = ca(b.srcColorBlendFactor) || ca(b.dstColorBlendFactor);
    }
    const DxPass& ps = *dx(pi->renderPass); if (ps.c != VK_FORMAT_UNDEFINED) { d.NumRenderTargets = 1; d.RTVFormats[0] = dx_fmt(ps.c); } if (ps.z != VK_FORMAT_UNDEFINED) d.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
    if (!dx_state(*p, 255, 255)) { delete p; return VK_ERROR_INITIALIZATION_FAILED; }
    *o = (VkPipeline)p; return VK_SUCCESS;
}
static VkResult vkCreateComputePipelines(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo* ci, const void*, VkPipeline* o) {
    DxPipe* p = new DxPipe; p->pl = dx(ci->layout); const auto& c = dx(ci->stage.module)->code; D3D12_COMPUTE_PIPELINE_STATE_DESC d{}; d.pRootSignature = p->pl->rs; d.CS = {c.data(), c.size()};
    if (c.empty() || !dx_ok(dx_dev->CreateComputePipelineState(&d, __uuidof(ID3D12PipelineState), (void**)&p->cs), "un programa de calculo")) { delete p; return VK_ERROR_INITIALIZATION_FAILED; }
    *o = (VkPipeline)p; return VK_SUCCESS;
}
static void vkDestroyPipeline(VkDevice, VkPipeline h, const void*) { DxPipe* p = dx(h); if (!p) return; for (auto& e : p->v) dx_free(e.second); dx_free(p->cs); delete p; }
static VkResult vkCreatePipelineCache(VkDevice, const VkPipelineCacheCreateInfo*, const void*, VkPipelineCache*) { return VK_ERROR_INITIALIZATION_FAILED; }
static void vkDestroyPipelineCache(VkDevice, VkPipelineCache, const void*) {}
static VkResult vkGetPipelineCacheData(VkDevice, VkPipelineCache, size_t* n, void*) { *n = 0; dx_code_save(); return VK_SUCCESS; }
static VkResult vkCreateFramebuffer(VkDevice, const VkFramebufferCreateInfo* fi, const void*, VkFramebuffer* o) { DxFb* f = new DxFb; for (uint32_t i = 0; i < fi->attachmentCount && i < 2; i++) f->v[f->n++] = dx(fi->pAttachments[i]); *o = (VkFramebuffer)f; return VK_SUCCESS; }
static void vkDestroyFramebuffer(VkDevice, VkFramebuffer f, const void*) { delete dx(f); }

// ---- texture sets
static VkResult vkCreateDescriptorPool(VkDevice, const VkDescriptorPoolCreateInfo* pi, const void*, VkDescriptorPool* o) { DxDP* p = new DxDP; p->max = pi->maxSets; *o = (VkDescriptorPool)p; return VK_SUCCESS; }
static VkResult vkResetDescriptorPool(VkDevice, VkDescriptorPool h, VkDescriptorPoolResetFlags) { DxDP* p = dx(h); p->n = 0; p->at = 0; return VK_SUCCESS; }
static void vkDestroyDescriptorPool(VkDevice, VkDescriptorPool h, const void*) { DxDP* p = dx(h); if (p) { dx_unblock(p->chunk); delete p; } }
static UINT dx_take(std::vector<UINT>& ch, UINT& at, UINT n) {   // n places in a row
    if (!n) return 0;
    if (at % DX_BLK + n > DX_BLK) at = (at / DX_BLK + 1) * DX_BLK;
    while (ch.size() <= at / DX_BLK) ch.push_back(dx_block());
    UINT r = ch[at / DX_BLK] + at % DX_BLK; at += n; return r;
}
static VkResult vkAllocateDescriptorSets(VkDevice, const VkDescriptorSetAllocateInfo* ai, VkDescriptorSet* o) {
    DxDP* p = dx(ai->descriptorPool); if (p->n >= p->max) return VK_ERROR_OUT_OF_POOL_MEMORY;
    if (p->n >= p->sets.size()) p->sets.emplace_back();
    DxSet& s = p->sets[p->n++]; s.sl = dx(ai->pSetLayouts[0]); s.srv = dx_take(p->chunk, p->at, (UINT)s.sl->srv); s.heap = -1; s.ubo = s.out = nullptr; s.img.clear(); s.bufs.clear();
    *o = (VkDescriptorSet)&s; return VK_SUCCESS;
}
static void vkUpdateDescriptorSets(VkDevice, uint32_t n, const VkWriteDescriptorSet* w, uint32_t, const void*) {   // always the whole set, in the order of its layout
    if (!n) return;
    DxSet& s = *dx(w[0].dstSet); DxSamp* sm[64]; UINT k = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (w[i].descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) { s.ubo = dx(w[i].pBufferInfo->buffer); continue; }
        if (w[i].descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) { if (w[i].dstBinding == SPV_OUT_BINDING) s.out = dx(w[i].pBufferInfo->buffer); else s.bufs.push_back({w[i].dstBinding, dx(w[i].pBufferInfo->buffer)}); continue; }
        for (uint32_t e = 0; e < w[i].descriptorCount && k < 64; e++) {
            DxView* v = dx(w[i].pImageInfo[e].imageView); dx_dev->CreateShaderResourceView(v->i->r, &v->sd, dx_at(s.srv + k));
            if (std::find(s.img.begin(), s.img.end(), v->i) == s.img.end()) s.img.push_back(v->i);
            sm[k++] = dx(w[i].pImageInfo[e].sampler);
        }
    }
    if (!k) return;
    std::string key((const char*)sm, k * sizeof(sm[0])); std::lock_guard<std::mutex> g(dx_mx);
    auto e = dx_smp_by.find(key);
    if (e == dx_smp_by.end()) {
        if (dx_smp.empty() || dx_smp.back().at + k > 2048) { dx_smp.push_back({dx_make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 2048, true), 0}); if (dx_smp.size() > 1) printf("dx: %zu tablas de filtros\n", dx_smp.size()); }
        DxSmpHeap& h = dx_smp.back(); D3D12_CPU_DESCRIPTOR_HANDLE c = h.h->GetCPUDescriptorHandleForHeapStart(); c.ptr += (SIZE_T)h.at * dx_sinc;
        for (UINT q = 0; q < k; q++) { dx_dev->CreateSampler(&sm[q]->d, c); c.ptr += dx_sinc; }
        e = dx_smp_by.emplace(key, std::make_pair((int)dx_smp.size() - 1, h.at)).first; h.at += k;
    }
    s.heap = e->second.first; s.smp = dx_smp[s.heap].h->GetGPUDescriptorHandleForHeapStart(); s.smp.ptr += (UINT64)e->second.second * dx_sinc;
}

// ---- command lists and order
static VkResult vkCreateFence(VkDevice, const VkFenceCreateInfo*, const void*, VkFence* o) { *o = (VkFence) new DxFen; return VK_SUCCESS; }
static VkResult vkResetFences(VkDevice, uint32_t n, const VkFence* f) { for (uint32_t i = 0; i < n; i++) dx(f[i])->v = ~0ull; return VK_SUCCESS; }
static VkResult vkGetFenceStatus(VkDevice, VkFence f) { uint64_t v = dx(f)->v.load(); return v != ~0ull && dx_fence->GetCompletedValue() >= v ? VK_SUCCESS : VK_NOT_READY; }
static void dx_wait(uint64_t v) {
    if (dx_fence->GetCompletedValue() >= v) return;
    HANDLE e = CreateEventA(nullptr, FALSE, FALSE, nullptr); dx_fence->SetEventOnCompletion(v, e); WaitForSingleObject(e, INFINITE); CloseHandle(e);
}
static VkResult vkWaitForFences(VkDevice, uint32_t, const VkFence* f, VkBool32, uint64_t) { uint64_t v = dx(f[0])->v.load(); if (v != ~0ull) dx_wait(v); return VK_SUCCESS; }
static VkResult vkCreateSemaphore(VkDevice, const VkSemaphoreCreateInfo*, const void*, VkSemaphore* o) { static std::atomic<uint64_t> n{1}; *o = (VkSemaphore)(uintptr_t)n++; return VK_SUCCESS; }   // one queue: the order is the one of the submits
static VkResult vkCreateCommandPool(VkDevice, const VkCommandPoolCreateInfo*, const void*, VkCommandPool* o) { *o = (VkCommandPool) new DxPool; return VK_SUCCESS; }
static VkResult vkResetCommandPool(VkDevice, VkCommandPool, VkCommandPoolResetFlags) { return VK_SUCCESS; }
static VkResult vkAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer* o) {
    DxCmd* c = new DxCmd; const auto T = D3D12_COMMAND_LIST_TYPE_DIRECT;
    for (int i = 0; i < 2; i++) {
        ID3D12CommandAllocator** a = i ? &c->al0 : &c->al; ID3D12GraphicsCommandList** l = i ? &c->l0 : &c->l;
        if (!dx_ok(dx_dev->CreateCommandAllocator(T, __uuidof(ID3D12CommandAllocator), (void**)a), "una lista de comandos") || !dx_ok(dx_dev->CreateCommandList(0, T, *a, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)l), "una lista de comandos")) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        (*l)->Close();
    }
    c->l->QueryInterface(__uuidof(ID3D12GraphicsCommandList1), (void**)&c->l1);
    c->rtv = dx_make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 16, false); c->dsv = dx_make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 4, false);
    *o = (VkCommandBuffer)c; return VK_SUCCESS;
}
static void dx_forget(DxCmd& c) { c.now = nullptr; c.rs = nullptr; c.heap = -1; c.d_vb = c.d_ib = c.d_dyn = c.d_rt = true; c.set_now = nullptr; c.set_ep = 0; }
static VkResult vkBeginCommandBuffer(VkCommandBuffer h, const VkCommandBufferBeginInfo*) {
    static std::atomic<uint64_t> id{1}; DxCmd& c = *dx(h);
    c.al->Reset(); c.l->Reset(c.al, nullptr); for (auto* r : c.trash) r->Release(); c.trash.clear();
    c.id = ++id; c.loc.clear(); c.bar.clear(); c.wrote.clear(); c.pipe = nullptr; c.set = nullptr; c.nvb = 0; c.ib = nullptr; c.fb = nullptr; c.pass = nullptr; c.tmp_at = 0; c.qp.clear(); for (auto& v : c.vb) v = nullptr;
    dx_forget(c); return VK_SUCCESS;
}
static void dx_settle(DxCmd& c) { for (auto& w : c.wrote) dx_push(c.bar, w.first->r, 0, w.second, 0); c.wrote.clear(); }
static VkResult vkEndCommandBuffer(VkCommandBuffer h) {
    DxCmd& c = *dx(h); dx_settle(c); dx_flush(c);
    for (DxQP* q : c.qp) if (q->used) c.l->ResolveQueryData(q->h, D3D12_QUERY_TYPE_TIMESTAMP, 0, q->used, q->rb, 0);
    return dx_ok(c.l->Close(), "cerrar una lista de comandos") ? VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
}
static VkResult vkQueueSubmit(VkQueue, uint32_t, const VkSubmitInfo* si, VkFence f) {   // under the lock of the queue
    DxCmd& c = *dx(si->pCommandBuffers[0]); std::vector<D3D12_RESOURCE_BARRIER> b;
    for (auto& e : c.loc) for (int l = 0; l < e.first->lv; l++) { if (e.second.first[l] == DX_NONE) continue; if (e.first->st[l] != e.second.first[l]) dx_move(b, *e.first, l, e.first->st[l], e.second.first[l]); e.first->st[l] = e.second.cur[l]; }
    ID3D12CommandList* l[2]; UINT n = 0;
    if (!b.empty()) { c.al0->Reset(); c.l0->Reset(c.al0, nullptr); c.l0->ResourceBarrier((UINT)b.size(), b.data()); c.l0->Close(); l[n++] = c.l0; }
    l[n++] = c.l; dx_queue->ExecuteCommandLists(n, l);
    uint64_t v = ++dx_fence_n; bool ok = dx_ok(dx_queue->Signal(dx_fence, v), "enviar a la tarjeta"); dx(f)->v = v; return ok ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
}
static VkResult vkDeviceWaitIdle(VkDevice) { uint64_t v = ++dx_fence_n; dx_queue->Signal(dx_fence, v); dx_wait(v); return VK_SUCCESS; }

static void vkCmdPipelineBarrier(VkCommandBuffer h, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t, const VkMemoryBarrier*, uint32_t, const void*, uint32_t n, const VkImageMemoryBarrier* b) {
    DxCmd& c = *dx(h); dx_settle(c);
    for (uint32_t i = 0; i < n; i++) if (b[i].newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) dx_trans(c, dx(b[i].image), 0, 1, D3D12_RESOURCE_STATE_PRESENT);
}
static void vkCmdBeginRenderPass(VkCommandBuffer h, const VkRenderPassBeginInfo* bi, VkSubpassContents) {
    DxCmd& c = *dx(h); c.fb = dx(bi->framebuffer); c.pass = dx(bi->renderPass); c.d_rt = true;
    for (int i = 0; i < c.fb->n; i++) dx_trans(c, c.fb->v[i]->i, 0, 1, c.fb->v[i]->i->dep ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET);
}
static void vkCmdEndRenderPass(VkCommandBuffer h) { dx(h)->fb = nullptr; }
static void vkCmdBindPipeline(VkCommandBuffer h, VkPipelineBindPoint bp, VkPipeline p) { DxCmd& c = *dx(h); if (bp == VK_PIPELINE_BIND_POINT_COMPUTE) { c.cpipe = dx(p); return; } c.pipe = dx(p); c.d_vb = true; if (c.pipe->ca) c.d_dyn = true; }
static void vkCmdBindVertexBuffers(VkCommandBuffer h, uint32_t, uint32_t n, const VkBuffer* b, const VkDeviceSize*) { DxCmd& c = *dx(h); for (uint32_t i = 0; i < n; i++) { DxBuf* q = dx(b[i]); if (c.vb[i] != q) { c.vb[i] = q; c.d_vb = true; } dx_read(c, q, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER); } if (c.nvb != (int)n) { c.nvb = (int)n; c.d_vb = true; } }
static void vkCmdBindIndexBuffer(VkCommandBuffer h, VkBuffer b, VkDeviceSize, VkIndexType) { DxCmd& c = *dx(h); DxBuf* q = dx(b); if (c.ib != q) { c.ib = q; c.d_ib = true; } dx_read(c, q, D3D12_RESOURCE_STATE_INDEX_BUFFER); }
static void vkCmdBindDescriptorSets(VkCommandBuffer h, VkPipelineBindPoint bp, VkPipelineLayout, uint32_t, uint32_t, const VkDescriptorSet* s, uint32_t n, const uint32_t* off) { DxCmd& c = *dx(h); const bool k = bp == VK_PIPELINE_BIND_POINT_COMPUTE; (k ? c.cset : c.set) = dx(*s); (k ? c.coff : c.off) = n ? *off : 0; }
static void vkCmdSetViewport(VkCommandBuffer h, uint32_t, uint32_t, const VkViewport* v) { DxCmd& c = *dx(h); c.vp = {v->x, v->y, v->width, v->height, v->minDepth, v->maxDepth}; c.d_dyn = true; }
static void vkCmdSetScissor(VkCommandBuffer h, uint32_t, uint32_t, const VkRect2D* r) { DxCmd& c = *dx(h); c.sc = {r->offset.x, r->offset.y, r->offset.x + (LONG)r->extent.width, r->offset.y + (LONG)r->extent.height}; c.d_dyn = true; }
static void vkCmdSetBlendConstants(VkCommandBuffer h, const float* v) { DxCmd& c = *dx(h); memcpy(c.bc, v, 16); c.d_dyn = true; }
static void vkCmdSetStencilCompareMask(VkCommandBuffer h, VkStencilFaceFlags, uint32_t m) { dx(h)->rm = m; }
static void vkCmdSetStencilWriteMask(VkCommandBuffer h, VkStencilFaceFlags, uint32_t m) { dx(h)->wm = m; }
static void vkCmdSetStencilReference(VkCommandBuffer h, VkStencilFaceFlags, uint32_t r) { DxCmd& c = *dx(h); c.ref = r; c.d_dyn = true; }
static void dx_targets(DxCmd& c) {
    D3D12_CPU_DESCRIPTOR_HANDLE rt{}, ds{}; bool a = false, b = false;
    for (int i = 0; i < c.fb->n; i++) if (c.fb->v[i]->i->dep) { ds = c.fb->v[i]->at; b = true; } else { rt = c.fb->v[i]->at; a = true; }
    c.l->OMSetRenderTargets(a ? 1 : 0, a ? &rt : nullptr, FALSE, b ? &ds : nullptr); c.d_rt = false;
}
static void dx_heaps(DxCmd& c, int k) {
    if (c.heap == k) return;
    ID3D12DescriptorHeap* p[2] = {dx_heap, nullptr}; if (k > 0) { std::lock_guard<std::mutex> g(dx_mx); p[1] = dx_smp[k - 1].h; }
    c.l->SetDescriptorHeaps(p[1] ? 2 : 1, p); c.heap = k; c.set_now = nullptr;
}
static void dx_images(DxCmd& c) {
    if (c.set_ep == c.ep && c.set_now == c.set) return;
    for (DxImg* i : c.set->img) { bool own = false; if (c.fb) for (int k = 0; k < c.fb->n; k++) own |= c.fb->v[k]->i == i; if (!own) dx_trans(c, i, 0, i->lv, DX_SRV); }   // a texture left bound while it is the target: nobody reads it
    c.set_ep = c.ep;
}
static bool dx_ready(DxCmd& c, bool indexed) {
    DxPipe* p = c.pipe; if (!p || !c.set || !c.fb) return false;
    ID3D12PipelineState* s = dx_state(*p, c.rm, c.wm); if (!s) return false;
    dx_images(c); for (auto& b : c.set->bufs) dx_read(c, b.second, DX_SRV);
    dx_flush(c);
    if (c.d_rt) dx_targets(c);
    if (s != c.now) { c.l->SetPipelineState(s); c.now = s; }
    if (p->pl->rs != c.rs) { c.l->SetGraphicsRootSignature(p->pl->rs); c.rs = p->pl->rs; c.set_now = nullptr; c.l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); }
    dx_heaps(c, c.set->heap + 1);
    if (c.set_now != c.set) {
        const DxPL& l = *p->pl;
        if (l.srv >= 0) { c.l->SetGraphicsRootDescriptorTable(l.srv, dx_gat(c.set->srv)); c.l->SetGraphicsRootDescriptorTable(l.smp, c.set->smp); }
        for (auto& b : c.set->bufs) for (auto& q : l.bufs) if (q.first == b.first) c.l->SetGraphicsRootShaderResourceView(q.second, b.second->va);
        if (l.ubo >= 0) c.l->SetGraphicsRootConstantBufferView(l.ubo, c.set->ubo->va + c.off);
        c.set_now = c.set; c.off_now = c.off;
    } else if (c.off_now != c.off) { if (p->pl->ubo >= 0) c.l->SetGraphicsRootConstantBufferView(p->pl->ubo, c.set->ubo->va + c.off); c.off_now = c.off; }
    if (c.d_vb && c.nvb) { D3D12_VERTEX_BUFFER_VIEW v[17]; for (int i = 0; i < c.nvb; i++) v[i] = {c.vb[i]->va, (UINT)c.vb[i]->n, p->stride[i]}; c.l->IASetVertexBuffers(0, c.nvb, v); } c.d_vb = false;
    if (indexed && c.d_ib) { D3D12_INDEX_BUFFER_VIEW v{c.ib->va, (UINT)c.ib->n, DXGI_FORMAT_R32_UINT}; c.l->IASetIndexBuffer(&v); c.d_ib = false; }
    if (c.d_dyn) { c.l->RSSetViewports(1, &c.vp); c.l->RSSetScissorRects(1, &c.sc); float a[4] = {c.bc[3], c.bc[3], c.bc[3], c.bc[3]}; c.l->OMSetBlendFactor(p->ca ? a : c.bc); c.l->OMSetStencilRef(c.ref); c.d_dyn = false; }
    return true;
}
static void vkCmdDraw(VkCommandBuffer h, uint32_t n, uint32_t, uint32_t first, uint32_t) { DxCmd& c = *dx(h); if (dx_ready(c, false)) c.l->DrawInstanced(n, 1, first, 0); }
static void vkCmdDrawIndexed(VkCommandBuffer h, uint32_t n, uint32_t, uint32_t first, int32_t, uint32_t) { DxCmd& c = *dx(h); if (dx_ready(c, true)) c.l->DrawIndexedInstanced(n, 1, first, 0, 0); }
static void vkCmdPushConstants(VkCommandBuffer h, VkPipelineLayout, VkShaderStageFlags, uint32_t, uint32_t, const void* v) {   // last call before the dispatch
    DxCmd& c = *dx(h); DxPipe* p = c.cpipe; DxSet* s = c.cset;
    for (DxImg* i : s->img) dx_trans(c, i, 0, i->lv, DX_SRV); for (auto& b : s->bufs) dx_read(c, b.second, DX_SRV);
    dx_write(c, s->out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); dx_flush(c);
    c.l->SetPipelineState(p->cs); c.now = nullptr; c.l->SetComputeRootSignature(p->pl->rs); dx_heaps(c, s->heap + 1);
    const DxPL& l = *p->pl;
    if (l.srv >= 0) { c.l->SetComputeRootDescriptorTable(l.srv, dx_gat(s->srv)); c.l->SetComputeRootDescriptorTable(l.smp, s->smp); }
    for (auto& b : s->bufs) for (auto& q : l.bufs) if (q.first == b.first) c.l->SetComputeRootShaderResourceView(q.second, b.second->va);
    if (l.ubo >= 0) c.l->SetComputeRootConstantBufferView(l.ubo, s->ubo->va + c.coff);
    if (l.uav >= 0) c.l->SetComputeRootUnorderedAccessView(l.uav, s->out->va);
    if (l.pc >= 0) c.l->SetComputeRoot32BitConstants(l.pc, 3, v, 0);
    c.set_now = nullptr;
}
static void vkCmdDispatch(VkCommandBuffer h, uint32_t x, uint32_t y, uint32_t z) { dx(h)->l->Dispatch(x, y, z); }
static void vkCmdClearAttachments(VkCommandBuffer h, uint32_t n, const VkClearAttachment* a, uint32_t, const VkClearRect* r) {
    DxCmd& c = *dx(h); if (!c.fb) return; dx_flush(c); D3D12_RECT q{r->rect.offset.x, r->rect.offset.y, r->rect.offset.x + (LONG)r->rect.extent.width, r->rect.offset.y + (LONG)r->rect.extent.height};
    for (uint32_t i = 0; i < n; i++) for (int k = 0; k < c.fb->n; k++) {
        DxView* v = c.fb->v[k];
        if (v->i->dep && (a[i].aspectMask & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT))) c.l->ClearDepthStencilView(v->at, (D3D12_CLEAR_FLAGS)((a[i].aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT ? D3D12_CLEAR_FLAG_DEPTH : 0) | (a[i].aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT ? D3D12_CLEAR_FLAG_STENCIL : 0)), a[i].clearValue.depthStencil.depth, (UINT8)a[i].clearValue.depthStencil.stencil, 1, &q);
        else if (!v->i->dep && (a[i].aspectMask & VK_IMAGE_ASPECT_COLOR_BIT)) c.l->ClearRenderTargetView(v->at, a[i].clearValue.color.float32, 1, &q);
    }
}
static D3D12_CPU_DESCRIPTOR_HANDLE dx_tmp_target(DxCmd& c, DxImg* i, UINT l) {   // read when the command is recorded: a few places are enough
    if (i->dep) { D3D12_CPU_DESCRIPTOR_HANDLE h = c.dsv->GetCPUDescriptorHandleForHeapStart(); h.ptr += (SIZE_T)(c.dsv_at++ % 4) * dx_dinc; auto d = dx_dsv_desc(*i); dx_dev->CreateDepthStencilView(i->r, &d, h); return h; }
    D3D12_CPU_DESCRIPTOR_HANDLE h = c.rtv->GetCPUDescriptorHandleForHeapStart(); h.ptr += (SIZE_T)(c.rtv_at++ % 16) * dx_rinc; auto d = dx_rtv_desc(*i, l); dx_dev->CreateRenderTargetView(i->r, &d, h); return h;
}
static void vkCmdClearColorImage(VkCommandBuffer h, VkImage im, VkImageLayout, const VkClearColorValue* v, uint32_t, const VkImageSubresourceRange*) {
    DxCmd& c = *dx(h); DxImg* i = dx(im); dx_trans(c, i, 0, i->lv, D3D12_RESOURCE_STATE_RENDER_TARGET); dx_flush(c);
    for (int l = 0; l < i->lv; l++) c.l->ClearRenderTargetView(dx_tmp_target(c, i, l), v->float32, 0, nullptr);
}
static void vkCmdClearDepthStencilImage(VkCommandBuffer h, VkImage im, VkImageLayout, const VkClearDepthStencilValue* v, uint32_t, const VkImageSubresourceRange*) {
    DxCmd& c = *dx(h); DxImg* i = dx(im); dx_trans(c, i, 0, i->lv, D3D12_RESOURCE_STATE_DEPTH_WRITE); dx_flush(c);
    c.l->ClearDepthStencilView(dx_tmp_target(c, i, 0), (D3D12_CLEAR_FLAGS)(D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL), v->depth, (UINT8)v->stencil, 0, nullptr);
}

// ---- copies. D3D12 has no scaled copies, nor partial ones of depth: those are small draws
static ID3D12RootSignature* dx_q_rs = nullptr; static std::vector<uint8_t> dx_q_vs; static std::unordered_map<uint32_t, ID3D12PipelineState*> dx_q_ps; static std::mutex dx_q_mx;
enum { DXQ_NEAR, DXQ_LIN, DXQ_Z, DXQ_S };
static ID3D12PipelineState* dx_quad_state(int kind, VkFormat f, bool ms, int bit) {
    std::lock_guard<std::mutex> g(dx_q_mx);
    ID3D12PipelineState*& s = dx_q_ps[(uint32_t)kind | (uint32_t)ms << 3 | (uint32_t)bit << 4 | (uint32_t)f << 8]; if (s) return s;
    if (!dx_q_rs) {
        D3D12_DESCRIPTOR_RANGE r{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0}; D3D12_ROOT_PARAMETER p[2]{};
        p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 8; p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable = {1, &r};
        D3D12_STATIC_SAMPLER_DESC sm[2]{}; for (int i = 0; i < 2; i++) { sm[i].Filter = i ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_POINT; sm[i].AddressU = sm[i].AddressV = sm[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sm[i].MaxLOD = 1000; sm[i].ShaderRegister = i; }
        D3D12_ROOT_SIGNATURE_DESC d{2, p, 2, sm, D3D12_ROOT_SIGNATURE_FLAG_NONE}; dx_q_rs = dx_root(d);
        dx_build("cbuffer K : register(b0) { float4 uv; int4 k; }; void main(uint i : SV_VertexID, out float2 t : TEXCOORD0, out float4 p : SV_Position) { float2 q = float2((i << 1) & 2, i & 2); t = lerp(uv.xy, uv.zw, q); p = float4(q * float2(2, -2) + float2(-1, 1), 0, 1); }", "vs_5_1", dx_q_vs);
    }
    std::string src = "cbuffer K : register(b0) { float4 uv; int4 k; }; ";
    std::string tx = ms ? "Texture2DMS" : "Texture2D", at = ms ? "x.Load(int2(p.xy) + k.xy, 0)" : "x.Load(int3(int2(p.xy) + k.xy, 0))";
    if (kind <= DXQ_LIN) src += "Texture2D x : register(t0); SamplerState s : register(s" + std::to_string(kind) + "); float4 main(float2 t : TEXCOORD0) : SV_Target { return x.SampleLevel(s, t, 0); }";
    else if (kind == DXQ_Z) src += tx + "<float> x : register(t0); float main(float2 t : TEXCOORD0, float4 p : SV_Position) : SV_Depth { return " + at + "; }";
    else src += tx + "<uint2> x : register(t0); void main(float2 t : TEXCOORD0, float4 p : SV_Position) { if (!(" + at + ".g & " + std::to_string(1 << bit) + ")) discard; }";
    std::vector<uint8_t> ps; if (!dx_build(src, "ps_5_1", ps)) return nullptr;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{}; d.pRootSignature = dx_q_rs; d.VS = {dx_q_vs.data(), dx_q_vs.size()}; d.PS = {ps.data(), ps.size()}; d.SampleMask = 0xFFFFFFFFu; d.SampleDesc.Count = 1; d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; d.RasterizerState.DepthClipEnable = TRUE;
    for (auto& t : d.BlendState.RenderTarget) { t.SrcBlend = t.SrcBlendAlpha = D3D12_BLEND_ONE; t.DestBlend = t.DestBlendAlpha = D3D12_BLEND_ZERO; t.BlendOp = t.BlendOpAlpha = D3D12_BLEND_OP_ADD; t.LogicOp = D3D12_LOGIC_OP_NOOP; t.RenderTargetWriteMask = 15; }
    auto& z = d.DepthStencilState; z.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS; z.FrontFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_REPLACE, D3D12_COMPARISON_FUNC_ALWAYS}; z.BackFace = z.FrontFace; z.StencilReadMask = 255;
    if (kind <= DXQ_LIN) { d.NumRenderTargets = 1; d.RTVFormats[0] = dx_fmt(f); } else { d.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT; if (kind == DXQ_Z) { z.DepthEnable = TRUE; z.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL; } else { z.StencilEnable = TRUE; z.StencilWriteMask = (UINT8)(1 << bit); } }
    dx_ok(dx_dev->CreateGraphicsPipelineState(&d, __uuidof(ID3D12PipelineState), (void**)&s), "un estado de copia"); return s;
}
static void dx_quad(DxCmd& c, DxImg* a, int al, DxImg* b, int bl, D3D12_RECT to, const float* uv, int ox, int oy, int kind) {
    dx_trans(c, a, al, 1, DX_SRV); dx_trans(c, b, bl, 1, b->dep ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET); dx_flush(c);
    dx_heaps(c, c.heap < 0 ? 0 : c.heap); D3D12_CPU_DESCRIPTOR_HANDLE t = dx_tmp_target(c, b, bl); c.l->OMSetRenderTargets(b->dep ? 0 : 1, b->dep ? nullptr : &t, FALSE, b->dep ? &t : nullptr);
    UINT s = dx_take(c.tmp, c.tmp_at, 1); auto sd = dx_srv_desc(*a, al, 1, kind == DXQ_S); dx_dev->CreateShaderResourceView(a->r, &sd, dx_at(s));
    D3D12_VIEWPORT vp{(float)to.left, (float)to.top, (float)(to.right - to.left), (float)(to.bottom - to.top), 0, 1};
    struct { float uv[4]; int k[4]; } k = {{uv[0], uv[1], uv[2], uv[3]}, {ox, oy, 0, 0}};
    if (kind == DXQ_S) c.l->ClearDepthStencilView(t, D3D12_CLEAR_FLAG_STENCIL, 0, 0, 1, &to);
    for (int i = 0; i < (kind == DXQ_S ? 8 : 1); i++) {
        ID3D12PipelineState* p = dx_quad_state(kind, b->f, a->sm > 1, i); if (!p) break;
        if (!i) { c.l->SetGraphicsRootSignature(dx_q_rs); c.l->SetGraphicsRoot32BitConstants(0, 8, &k, 0); c.l->SetGraphicsRootDescriptorTable(1, dx_gat(s)); c.l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); c.l->RSSetViewports(1, &vp); c.l->RSSetScissorRects(1, &to); c.l->OMSetStencilRef(255); }
        c.l->SetPipelineState(p); c.l->DrawInstanced(3, 1, 0, 0);
    }
    int hk = c.heap; dx_forget(c); c.heap = hk;
}
static void vkCmdBlitImage(VkCommandBuffer h, VkImage a, VkImageLayout, VkImage b, VkImageLayout, uint32_t, const VkImageBlit* k, VkFilter f) {
    DxCmd& c = *dx(h); DxImg *s = dx(a), *d = dx(b); int sl = (int)k->srcSubresource.mipLevel, dl = (int)k->dstSubresource.mipLevel;
    float w = (float)std::max(1, s->w >> sl), hh = (float)std::max(1, s->h >> sl), uv[4] = {k->srcOffsets[0].x / w, k->srcOffsets[0].y / hh, k->srcOffsets[1].x / w, k->srcOffsets[1].y / hh};
    D3D12_RECT r{k->dstOffsets[0].x, k->dstOffsets[0].y, k->dstOffsets[1].x, k->dstOffsets[1].y};
    if (r.left > r.right) { std::swap(r.left, r.right); std::swap(uv[0], uv[2]); } if (r.top > r.bottom) { std::swap(r.top, r.bottom); std::swap(uv[1], uv[3]); }
    if (r.left < r.right && r.top < r.bottom) dx_quad(c, s, sl, d, dl, r, uv, 0, 0, f == VK_FILTER_LINEAR ? DXQ_LIN : DXQ_NEAR);
}
static D3D12_TEXTURE_COPY_LOCATION dx_sub(DxImg* i, UINT n) { D3D12_TEXTURE_COPY_LOCATION l{}; l.pResource = i->r; l.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; l.SubresourceIndex = n; return l; }
static void dx_depth_draw(DxCmd& c, DxImg* s, DxImg* d, int sx, int sy, int dx_, int dy, int w, int h, VkImageAspectFlags as) {
    D3D12_RECT r{dx_, dy, dx_ + w, dy + h}; float uv[4] = {0, 0, 1, 1};
    if (as & VK_IMAGE_ASPECT_DEPTH_BIT) dx_quad(c, s, 0, d, 0, r, uv, sx - dx_, sy - dy, DXQ_Z);
    if (as & VK_IMAGE_ASPECT_STENCIL_BIT) dx_quad(c, s, 0, d, 0, r, uv, sx - dx_, sy - dy, DXQ_S);
}
static void vkCmdCopyImage(VkCommandBuffer h, VkImage a, VkImageLayout, VkImage b, VkImageLayout, uint32_t, const VkImageCopy* k) {
    DxCmd& c = *dx(h); DxImg *s = dx(a), *d = dx(b); int sl = (int)k->srcSubresource.mipLevel, dl = (int)k->dstSubresource.mipLevel, w = (int)k->extent.width, hh = (int)k->extent.height;
    bool same = std::max(1, s->w >> sl) == std::max(1, d->w >> dl) && std::max(1, s->h >> sl) == std::max(1, d->h >> dl) && !k->srcOffset.x && !k->srcOffset.y && !k->dstOffset.x && !k->dstOffset.y;
    bool all = same && w == std::max(1, s->w >> sl) && hh == std::max(1, s->h >> sl), whole = s->dep || s->sm > 1;
    if (whole && !all) {
        if (s->dep && s->sm == 1) { dx_depth_draw(c, s, d, k->srcOffset.x, k->srcOffset.y, k->dstOffset.x, k->dstOffset.y, w, hh, k->srcSubresource.aspectMask); return; }
        static int n = 0; if (n++ < 5) printf("dx: copia parcial con suavizado (%d muestras, %dx%d de %dx%d)\n", s->sm, w, hh, s->w, s->h);
        if (!same) return;
    }
    dx_trans(c, s, sl, 1, D3D12_RESOURCE_STATE_COPY_SOURCE); dx_trans(c, d, dl, 1, D3D12_RESOURCE_STATE_COPY_DEST); dx_flush(c);
    D3D12_BOX bx{(UINT)k->srcOffset.x, (UINT)k->srcOffset.y, 0, (UINT)(k->srcOffset.x + w), (UINT)(k->srcOffset.y + hh), 1};
    for (int p = 0; p < (s->dep ? 2 : 1); p++) {
        if (s->dep && !(k->srcSubresource.aspectMask & (p ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT))) continue;
        auto x = dx_sub(s, (UINT)(sl + p * s->lv)), y = dx_sub(d, (UINT)(dl + p * d->lv));
        c.l->CopyTextureRegion(&y, (UINT)k->dstOffset.x, (UINT)k->dstOffset.y, 0, &x, all || whole ? nullptr : &bx);
    }
}
static void vkCmdResolveImage(VkCommandBuffer h, VkImage a, VkImageLayout, VkImage b, VkImageLayout, uint32_t, const VkImageResolve* k) {
    DxCmd& c = *dx(h); DxImg *s = dx(a), *d = dx(b); dx_trans(c, s, 0, 1, D3D12_RESOURCE_STATE_RESOLVE_SOURCE); dx_trans(c, d, 0, 1, D3D12_RESOURCE_STATE_RESOLVE_DEST); dx_flush(c);
    int w = (int)k->extent.width, hh = (int)k->extent.height;
    if (w == s->w && hh == s->h && w == d->w && hh == d->h) { c.l->ResolveSubresource(d->r, 0, s->r, 0, dx_fmt(s->f)); return; }
    if (!c.l1) { static int n = 0; if (n++ < 3) printf("dx: este Windows no resuelve partes de una imagen con suavizado\n"); return; }
    D3D12_RECT r{k->srcOffset.x, k->srcOffset.y, k->srcOffset.x + w, k->srcOffset.y + hh}; c.l1->ResolveSubresourceRegion(d->r, 0, (UINT)k->dstOffset.x, (UINT)k->dstOffset.y, s->r, 0, &r, dx_fmt(s->f), D3D12_RESOLVE_MODE_AVERAGE);
}
static void vkCmdCopyBuffer(VkCommandBuffer h, VkBuffer a, VkBuffer b, uint32_t, const VkBufferCopy* k) {
    DxCmd& c = *dx(h); DxBuf *s = dx(a), *d = dx(b); dx_settle(c); if (s != d) dx_read(c, s, D3D12_RESOURCE_STATE_COPY_SOURCE); dx_write(c, d, D3D12_RESOURCE_STATE_COPY_DEST); dx_flush(c);
    if (s != d) { c.l->CopyBufferRegion(d->r, k->dstOffset, s->r, k->srcOffset, k->size); return; }
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; ID3D12Resource* t = nullptr;   // a buffer cannot be read and written by the same copy
    if (dx_buffer(k->size, hp, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON, &t) != VK_SUCCESS) return;
    c.trash.push_back(t); dx_push(c.bar, d->r, 0, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE); dx_flush(c); c.l->CopyBufferRegion(t, 0, s->r, k->srcOffset, k->size);
    dx_push(c.bar, d->r, 0, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST); dx_push(c.bar, t, 0, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE); dx_flush(c); c.l->CopyBufferRegion(d->r, k->dstOffset, t, 0, k->size);
}
static D3D12_TEXTURE_COPY_LOCATION dx_rows(ID3D12Resource* r, const VkBufferImageCopy* k, DXGI_FORMAT f, UINT bpp) {
    D3D12_TEXTURE_COPY_LOCATION l{}; l.pResource = r; l.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; l.PlacedFootprint.Offset = k->bufferOffset;
    l.PlacedFootprint.Footprint = {f, k->imageExtent.width, k->imageExtent.height, 1, (k->bufferRowLength ? k->bufferRowLength : k->imageExtent.width) * bpp}; return l;
}
static UINT dx_px(const DxImg& i) { return i.f == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : i.f == VK_FORMAT_R8_UNORM ? 1 : 4; }
static void vkCmdCopyBufferToImage(VkCommandBuffer h, VkBuffer b, VkImage im, VkImageLayout, uint32_t, const VkBufferImageCopy* k) {
    DxCmd& c = *dx(h); DxImg* i = dx(im); int l = (int)k->imageSubresource.mipLevel; dx_trans(c, i, l, 1, D3D12_RESOURCE_STATE_COPY_DEST); dx_flush(c);
    auto s = dx_rows(dx(b)->r, k, dx_fmt(i->f), dx_px(*i)), d = dx_sub(i, (UINT)l); c.l->CopyTextureRegion(&d, (UINT)k->imageOffset.x, (UINT)k->imageOffset.y, 0, &s, nullptr);
}
static void vkCmdCopyImageToBuffer(VkCommandBuffer h, VkImage im, VkImageLayout, VkBuffer b, uint32_t, const VkBufferImageCopy* k) {
    DxCmd& c = *dx(h); DxImg* i = dx(im); dx_trans(c, i, 0, 1, D3D12_RESOURCE_STATE_COPY_SOURCE); dx_flush(c); auto s = dx_sub(i, 0);
    if (!i->dep) { auto d = dx_rows(dx(b)->r, k, dx_fmt(i->f), dx_px(*i)); D3D12_BOX bx{(UINT)k->imageOffset.x, (UINT)k->imageOffset.y, 0, (UINT)k->imageOffset.x + k->imageExtent.width, (UINT)k->imageOffset.y + k->imageExtent.height, 1}; c.l->CopyTextureRegion(&d, 0, 0, 0, &s, &bx); return; }
    UINT row = ((UINT)i->w * 4 + 255) / 256 * 256; D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; ID3D12Resource* t = nullptr;   // depth only leaves whole
    if (dx_buffer((VkDeviceSize)row * i->h, hp, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON, &t) != VK_SUCCESS) return;
    c.trash.push_back(t); D3D12_TEXTURE_COPY_LOCATION d{}; d.pResource = t; d.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; d.PlacedFootprint.Footprint = {DXGI_FORMAT_R32_TYPELESS, (UINT)i->w, (UINT)i->h, 1, row};
    c.l->CopyTextureRegion(&d, 0, 0, 0, &s, nullptr); dx_push(c.bar, t, 0, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE); dx_flush(c);
    UINT out = (k->bufferRowLength ? k->bufferRowLength : k->imageExtent.width) * 4;
    for (UINT y = 0; y < k->imageExtent.height; y++) c.l->CopyBufferRegion(dx(b)->r, (UINT64)y * out, t, (UINT64)(k->imageOffset.y + y) * row + (UINT64)k->imageOffset.x * 4, k->imageExtent.width * 4);
}

// ---- times
static VkResult vkCreateQueryPool(VkDevice, const VkQueryPoolCreateInfo* i, const void*, VkQueryPool* o) {
    DxQP* q = new DxQP; q->n = i->queryCount; D3D12_QUERY_HEAP_DESC d{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, q->n, 0}; D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
    if (!dx_ok(dx_dev->CreateQueryHeap(&d, __uuidof(ID3D12QueryHeap), (void**)&q->h), "el medidor de tiempos") || dx_buffer((VkDeviceSize)q->n * 8, hp, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, &q->rb) != VK_SUCCESS) { delete q; return VK_ERROR_INITIALIZATION_FAILED; }
    *o = (VkQueryPool)q; return VK_SUCCESS;
}
static void vkCmdResetQueryPool(VkCommandBuffer h, VkQueryPool q, uint32_t, uint32_t) { dx(q)->used = 0; dx(h)->qp.push_back(dx(q)); }
static void vkCmdWriteTimestamp(VkCommandBuffer h, VkPipelineStageFlagBits, VkQueryPool q, uint32_t n) { dx(h)->l->EndQuery(dx(q)->h, D3D12_QUERY_TYPE_TIMESTAMP, n); dx(q)->used = std::max(dx(q)->used, n + 1); }
static VkResult vkGetQueryPoolResults(VkDevice, VkQueryPool q, uint32_t, uint32_t n, size_t, void* o, VkDeviceSize, VkQueryResultFlags) {
    void* p = nullptr; D3D12_RANGE r{0, (SIZE_T)n * 8}, w{0, 0}; if (FAILED(dx(q)->rb->Map(0, &r, &p))) return VK_NOT_READY; memcpy(o, p, (size_t)n * 8); dx(q)->rb->Unmap(0, &w); return VK_SUCCESS;
}

// ---- window
static VkResult vkCreateWin32SurfaceKHR(VkInstance, const VkWin32SurfaceCreateInfoKHR* si, const void*, VkSurfaceKHR* o) { *o = (VkSurfaceKHR) new DxSurf{si->hwnd}; return VK_SUCCESS; }
static void vkDestroySurfaceKHR(VkInstance, VkSurfaceKHR s, const void*) { delete dx(s); }
static VkResult vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32* o) { *o = VK_TRUE; return VK_SUCCESS; }
static VkResult vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice, VkSurfaceKHR s, VkSurfaceCapabilitiesKHR* c) { *c = {}; RECT r; GetClientRect(dx(s)->h, &r); c->minImageCount = 3; c->currentExtent = {(uint32_t)r.right, (uint32_t)r.bottom}; return VK_SUCCESS; }
static VkResult vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* n, VkSurfaceFormatKHR* f) { *n = 1; if (f) f[0] = {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}; return VK_SUCCESS; }
static VkResult vkGetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* n, VkPresentModeKHR* m) { *n = 2; if (m) { m[0] = VK_PRESENT_MODE_FIFO_KHR; m[1] = dx_tear ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_MAILBOX_KHR; } return VK_SUCCESS; }
static void dx_chain_drop(DxChain& c) { for (DxImg* i : c.img) { dx_free(i->r); delete i; } c.img.clear(); }
static VkResult vkCreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR* si, const void*, VkSwapchainKHR* o) {   // the queue is idle here
    DxChain* c = new DxChain; DxChain* was = dx(si->oldSwapchain); HRESULT r; *o = VK_NULL_HANDLE; c->flags = dx_tear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    if (was && was->c) { dx_chain_drop(*was); c->c = was->c; was->c = nullptr; r = c->c->ResizeBuffers(si->minImageCount, si->imageExtent.width, si->imageExtent.height, dx_fmt(si->imageFormat), c->flags); }
    else {
        DXGI_SWAP_CHAIN_DESC1 d{}; d.Width = si->imageExtent.width; d.Height = si->imageExtent.height; d.Format = dx_fmt(si->imageFormat); d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = si->minImageCount; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Scaling = DXGI_SCALING_STRETCH; d.Flags = c->flags;
        IDXGISwapChain1* s = nullptr; r = dx_fac->CreateSwapChainForHwnd(dx_queue, dx(si->surface)->h, &d, nullptr, nullptr, &s);
        if (SUCCEEDED(r)) { r = s->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&c->c); s->Release(); dx_fac->MakeWindowAssociation(dx(si->surface)->h, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES); }
    }
    if (!dx_ok(r, "la imagen de la ventana")) { dx_free(c->c); delete c; return VK_ERROR_INITIALIZATION_FAILED; }
    c->sync = si->presentMode == VK_PRESENT_MODE_FIFO_KHR; c->tear = si->presentMode == VK_PRESENT_MODE_IMMEDIATE_KHR;
    for (uint32_t i = 0; i < si->minImageCount; i++) { DxImg* q = new DxImg; q->f = si->imageFormat; q->w = (int)si->imageExtent.width; q->h = (int)si->imageExtent.height; c->c->GetBuffer(i, __uuidof(ID3D12Resource), (void**)&q->r); c->img.push_back(q); }
    *o = (VkSwapchainKHR)c; return VK_SUCCESS;
}
static void vkDestroySwapchainKHR(VkDevice, VkSwapchainKHR h, const void*) { DxChain* c = dx(h); if (!c) return; dx_chain_drop(*c); dx_free(c->c); delete c; }
static VkResult vkGetSwapchainImagesKHR(VkDevice, VkSwapchainKHR h, uint32_t* n, VkImage* o) { DxChain* c = dx(h); if (!c) { *n = 0; return VK_SUCCESS; } *n = (uint32_t)c->img.size(); if (o) for (size_t i = 0; i < c->img.size(); i++) o[i] = (VkImage)c->img[i]; return VK_SUCCESS; }
static VkResult vkAcquireNextImageKHR(VkDevice, VkSwapchainKHR h, uint64_t, VkSemaphore, VkFence, uint32_t* i) { *i = dx(h)->c->GetCurrentBackBufferIndex(); return VK_SUCCESS; }
static ID3D12InfoQueue* dx_info = nullptr;
static void dx_warnings() {   // what the checker of Windows says (TTT_VK_DEBUG=1, needs its "Graphics Tools")
    if (!dx_info) return;
    static std::unordered_map<int, int> seen; UINT64 n = dx_info->GetNumStoredMessages(); static std::vector<uint8_t> m;
    for (UINT64 i = 0; i < n && i < 256; i++) {
        SIZE_T z = 0; if (FAILED(dx_info->GetMessage(i, nullptr, &z)) || !z) continue;
        m.resize(z); auto* q = (D3D12_MESSAGE*)m.data(); if (FAILED(dx_info->GetMessage(i, q, &z)) || q->Severity > D3D12_MESSAGE_SEVERITY_WARNING || q->ID == 820 || q->ID == 821 || q->ID == 679) continue;
        int k = seen[(int)q->ID]++; if (k < 3 || k == 1000) { printf("dx: aviso %d (vez %d): %.700s\n", (int)q->ID, k + 1, q->pDescription); fflush(stdout); }
    }
    dx_info->ClearStoredMessages();
}
static VkResult vkQueuePresentKHR(VkQueue, const VkPresentInfoKHR* p) { dx_warnings(); DxChain* c = dx(p->pSwapchains[0]); return dx_ok(c->c->Present(c->sync, c->tear ? DXGI_PRESENT_ALLOW_TEARING : 0), "mostrar la imagen") ? VK_SUCCESS : VK_ERROR_OUT_OF_DATE_KHR; }

// ---- start
static void vk_close() {
    for (auto& e : dx_q_ps) dx_free(e.second); dx_q_ps.clear(); dx_free(dx_q_rs);
    dx_free(dx_heap); dx_free(dx_fence); dx_free(dx_queue); dx_free(dx_dev); dx_free(dx_fac);
}
static bool vk_fail(const char* why) { printf("dx: %s\n", why); vk_close(); return false; }
static bool vk_open(HWND) {
    HMODULE a = LoadLibraryA("d3d12.dll"), b = LoadLibraryA("dxgi.dll"), c = LoadLibraryA("d3dcompiler_47.dll");
    if (!a || !b) return vk_fail("este Windows no tiene DirectX 12");
    if (!c) return vk_fail("falta d3dcompiler_47.dll");
    auto make = (HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**))(void*)GetProcAddress(a, "D3D12CreateDevice"); dx_serialize = (DxSerialize)(void*)GetProcAddress(a, "D3D12SerializeRootSignature"); dx_compile = (DxCompile)(void*)GetProcAddress(c, "D3DCompile");
    auto fac = (HRESULT(WINAPI*)(UINT, REFIID, void**))(void*)GetProcAddress(b, "CreateDXGIFactory2");
    if (!make || !dx_serialize || !dx_compile || !fac) return vk_fail("este Windows no tiene todo lo necesario de DirectX 12");
    const char* dbg = getenv("TTT_VK_DEBUG"); UINT ff = 0;
    if (dbg && *dbg == '1') { auto gd = (HRESULT(WINAPI*)(REFIID, void**))(void*)GetProcAddress(a, "D3D12GetDebugInterface"); ID3D12Debug* q = nullptr; if (gd && SUCCEEDED(gd(__uuidof(ID3D12Debug), (void**)&q))) { q->EnableDebugLayer(); q->Release(); printf("dx: avisos de depuracion activos\n"); } }
    if (FAILED(fac(ff, __uuidof(IDXGIFactory4), (void**)&dx_fac))) return vk_fail("no se pudo iniciar DXGI");
    IDXGIFactory6* f6 = nullptr; dx_fac->QueryInterface(__uuidof(IDXGIFactory6), (void**)&f6);
    const char* want = getenv("TTT_VK_GPU"); int wi = want && *want ? atoi(want) : -1; IDXGIAdapter1* best = nullptr; DXGI_ADAPTER_DESC1 bd{};
    for (UINT i = 0; i < 16; i++) {
        IDXGIAdapter1* ad = nullptr; if (FAILED(f6 ? f6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1), (void**)&ad) : dx_fac->EnumAdapters1(i, &ad))) break;
        DXGI_ADAPTER_DESC1 d{}; ad->GetDesc1(&d); bool ok = !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(make((IUnknown*)ad, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr));
        printf("dx: tarjeta %u %ls%s\n", i, d.Description, ok ? "" : " (no sirve)");
        if (ok && (!best || (int)i == wi)) { dx_free(best); best = ad; bd = d; } else ad->Release();
    }
    dx_free(f6); if (!best) return vk_fail("ninguna tarjeta compatible con DirectX 12");
    HRESULT r = make((IUnknown*)best, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&dx_dev); dx_free(best); if (FAILED(r)) return vk_fail("la tarjeta no acepta DirectX 12");
    if (dbg && *dbg == '1') { if (SUCCEEDED(dx_dev->QueryInterface(__uuidof(ID3D12InfoQueue), (void**)&dx_info))) dx_info->SetMessageCountLimit(4096); else printf("dx: Windows no tiene instaladas las herramientas de graficos, sin avisos\n"); }
    D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_5_1}; dx_dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof sm); D3D12_FEATURE_DATA_D3D12_OPTIONS op{}; dx_dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &op, sizeof op);
    if (sm.HighestShaderModel < D3D_SHADER_MODEL_5_1) return vk_fail("la tarjeta no acepta los programas del port");
    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT; if (FAILED(dx_dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&dx_queue)) || FAILED(dx_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&dx_fence))) return vk_fail("sin cola de comandos");
    UINT64 fq = 0; if (SUCCEEDED(dx_queue->GetTimestampFrequency(&fq)) && fq) vk_tick = 1e9 / (double)fq;
    dx_inc = dx_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); dx_sinc = dx_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER); dx_rinc = dx_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV); dx_dinc = dx_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    dx_heap = dx_make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, DX_HEAP, true); if (!dx_heap) return vk_fail("sin tabla de texturas");
    dx_hc = dx_heap->GetCPUDescriptorHandleForHeapStart(); dx_hg = dx_heap->GetGPUDescriptorHandleForHeapStart(); for (UINT i = DX_HEAP / DX_BLK - 1; i > 0; i--) dx_blk.push_back(i * DX_BLK);
    D3D12_HEAP_PROPERTIES hp = dx_dev->GetCustomHeapProperties(0, D3D12_HEAP_TYPE_UPLOAD); dx_write_heap = {}; dx_write_heap.Type = D3D12_HEAP_TYPE_CUSTOM; dx_write_heap.CPUPageProperty = hp.CPUPageProperty; dx_write_heap.MemoryPoolPreference = hp.MemoryPoolPreference;
    vk_samples = 1; for (UINT n = 2; n <= 8; n *= 2) { bool ok = true; for (DXGI_FORMAT f : {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_D24_UNORM_S8_UINT}) { D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS q{f, n}; ok = ok && SUCCEEDED(dx_dev->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &q, sizeof q)) && q.NumQualityLevels > 0; } if (ok) vk_samples |= n; }
    IDXGIFactory5* f5 = nullptr; if (SUCCEEDED(dx_fac->QueryInterface(__uuidof(IDXGIFactory5), (void**)&f5))) { BOOL t = FALSE; if (SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &t, sizeof t))) dx_tear = t; f5->Release(); }
    char v[160]; snprintf(v, sizeof v, "%ls", bd.Description); vk_name = v; vk_vendor = bd.VendorId == 0x10DE ? "NVIDIA Corporation" : bd.VendorId == 0x1002 ? "ATI Technologies Inc." : bd.VendorId == 0x8086 ? "Intel" : "DirectX";
    vk_version = "3.3 sobre DirectX 12"; dx_code_load();
    printf("dx: %s | %s | nivel de recursos %d, muestras %X, sin sincronia %s\n", vk_vendor.c_str(), vk_name.c_str(), (int)op.ResourceBindingTier, (unsigned)vk_samples, dx_tear ? "si" : "no");
    return true;
}
