#define NOMINMAX
#include "gpu/backend.h"

#ifdef _WIN32
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <memory>
#include <thread>
#include <unordered_map>
#include <vector>
#include "gpu/spirv.h"
#ifdef TTT_DX12   // the same engine over DirectX 12: see backend_dx.cpp
#include "gpu/dx_device.h"
#else
#include "gpu/vk_device.h"
#endif

namespace {   // compiled twice: nothing of one may be taken by the other

// Vulkan engine: the drawing functions of the port (gl.h) over one device and one queue. Every drawing thread has
// its own state and its own command buffers; the order between threads is the order in which they are submitted.
// Images stay in the GENERAL layout and keep the row order of OpenGL (row 0 is the bottom one).

struct VkTex {
    VkImage img = VK_NULL_HANDLE; VmaAllocation mem = nullptr;
    VkImageView view = VK_NULL_HANDLE, att = VK_NULL_HANDLE; uint64_t vser = 0;   // vser: number of the view, never repeated
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    int w = 0, h = 0, levels = 0, made = 0, samples = 1;
    bool depth = false, stor = false;   // stor: also written by compute programs
    int minf = 0x2702, magf = GL_LINEAR, wraps = GL_REPEAT, wrapt = GL_REPEAT, maxl = 1000;
    float aniso = 1.0f, bias = 0.0f;
    VkSampler smp = VK_NULL_HANDLE;
    uint32_t gen = 0; GLuint tbuf = 0;   // tbuf: buffer read through this texture
};
struct VkBufMem { VkBuffer b = VK_NULL_HANDLE; VmaAllocation mem = nullptr; uint8_t* map = nullptr; VkDeviceSize cap = 0; uint64_t free_at = 0; };
struct VkBuf { VkBufMem cur; std::vector<VkBufMem> old; VkDeviceSize size = 0; bool used = false; };
struct VkAttr { bool on = false; GLuint buf = 0; int n = 4, stride = 0; GLenum type = GL_FLOAT; bool norm = false; uint32_t off = 0; };
struct VkVao { VkAttr a[16]; GLuint ibo = 0; uint32_t gen = 1; };
struct VkFbo {
    GLuint col = 0, dep = 0; bool col_rb = false, dep_rb = false;
    VkFramebuffer fb = VK_NULL_HANDLE; uint32_t gc = 0, gd = 0; int w = 0, h = 0;
};
struct VkShad { GLenum type = 0; std::string src; };
struct VkProg {
    GLuint sh[2] = {0, 0};
    bool ok = false; std::string log;
    SpvProgram r;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    VkDescriptorSetLayout sl = VK_NULL_HANDLE; VkPipelineLayout pl = VK_NULL_HANDLE;
    std::vector<uint8_t> block; std::vector<int> unit; uint32_t ugen = 1; bool bufs = false;   // ugen: changes of unit
    std::vector<std::pair<int, int>> loc;   // location -> uniform (or -1 - sampler), element
    uint32_t gen = 1;
    uint64_t hash = 0; int busy = 0;   // hash of the sources; busy: draw states being prepared by the helper threads
    std::vector<std::string> cap; VkPipeline cs = VK_NULL_HANDLE;   // outputs captured into a buffer and the compute pipeline that does it
};

template <class T> struct VkSlots {
    std::unique_ptr<std::atomic<T*>[]> v{new std::atomic<T*>[1 << 17]()};
    std::vector<GLuint> gone; GLuint next = 1;
    T* get(GLuint i) const { return i && i < (1u << 17) ? v[i].load(std::memory_order_acquire) : nullptr; }
    GLuint add() {
        GLuint i;
        if (!gone.empty()) { i = gone.back(); gone.pop_back(); }
        else if (next < (1u << 17)) i = next++;
        else return 0;
        v[i].store(new T(), std::memory_order_release);
        return i;
    }
    T* take(GLuint i) { T* p = get(i); if (p) { v[i].store(nullptr, std::memory_order_release); gone.push_back(i); } return p; }
};

static VkSlots<VkTex> vt_tex, vt_rb;
static VkSlots<VkBuf> vt_buf;
static VkSlots<VkVao> vt_vao;
static VkSlots<VkFbo> vt_fbo;
struct VkSlot;
struct VkQuery { VkSlot* in = nullptr; uint64_t t[2] = {0, 0}; int left = 0; bool span = false; };
static VkSlots<VkQuery> vt_q;
static VkSlots<VkShad> vt_sh;
static VkSlots<VkProg> vt_prog;
static std::atomic<uint32_t> vk_gen{1};

struct VkPipeKey {
    uint32_t prog = 0, state = 0, blend = 0, sten[2] = {0, 0}, pass = 0, nb = 0, na = 0;
    uint32_t bind[17] = {}, attr[16] = {};
    bool operator==(const VkPipeKey& o) const { return !memcmp(this, &o, sizeof(*this)); }
};
struct VkKeyHash {
    size_t operator()(const VkPipeKey& k) const {
        uint64_t h = 1469598103934665603ull; const uint32_t* p = (const uint32_t*)&k;
        for (size_t i = 0; i < sizeof(k) / 4; i++) h = (h ^ p[i]) * 1099511628211ull;
        return (size_t)(h ^ (h >> 29));
    }
};
static std::unordered_map<VkPipeKey, VkPipeline, VkKeyHash> vk_pipes;
static std::unordered_map<uint32_t, VkRenderPass> vk_passes;
static std::unordered_map<uint64_t, VkSampler> vk_samplers;

// ---- state and command recording of one thread
struct VkState {
    int vp[4] = {0, 0, 0, 0}, sc[4] = {0, 0, 0, 0};
    bool scissor = false, depth = false, blend = false, stencil = false, cull = false, clamp = false, discard = false;
    GLenum bf[4] = {GL_ONE, GL_ZERO, GL_ONE, GL_ZERO}, be = GL_FUNC_ADD, df = GL_LESS, cf = GL_BACK, ff = GL_CCW;
    GLenum sf = GL_ALWAYS, so[3] = {GL_KEEP, GL_KEEP, GL_KEEP};
    int sref = 0; GLuint smask = 0xFFFFFFFFu, swm = 0xFFFFFFFFu;
    float bc[4] = {0, 0, 0, 0}, cc[4] = {0, 0, 0, 0}, cd = 1.0f; int cs = 0;
    bool cm[4] = {true, true, true, true}, dm = true;
    GLuint prog = 0, vao = 0, dfb = 0, rfb = 0, abuf = 0, rb = 0, tbuf = 0, crbuf = 0, fbuf = 0; GLintptr foff = 0; bool fon = false;
    int at = 0; GLuint tex[48] = {}, texms[48] = {}, texb[48] = {};
    int ua = 4, ur = 0, pa = 4;
    float jt[2] = {0, 0};   // shift of the viewport, less than a pixel
};
struct VkChunk { VkBuffer b; VmaAllocation mem; uint8_t* map; VkDeviceSize cap, at; };
struct VkSlot {
    VkCommandPool pool = VK_NULL_HANDLE; VkCommandBuffer cmd = VK_NULL_HANDLE; VkFence fence = VK_NULL_HANDLE;
    std::vector<VkDescriptorPool> dp; size_t dpi = 0;
    std::vector<VkChunk> up; size_t upi = 0;
    std::unordered_map<uint64_t, VkDescriptorSet> sets;
    VkQueryPool qp = VK_NULL_HANDLE; std::vector<std::pair<GLuint, int>> marks;   // timestamps written here: query, start or end
    uint64_t ticket = 0; std::atomic<uint64_t> begun{0}; bool flying = false;   // begun: epoch when recording started, 0 = nothing pending
};
struct VkView { HWND h = nullptr; VkSurfaceKHR surf = VK_NULL_HANDLE; VkSwapchainKHR sc = VK_NULL_HANDLE; std::vector<VkImage> img; std::vector<VkSemaphore> done; int w = 0, h_ = 0; GLuint tex = 0, fbo = 0; int mode = -1; };
struct VCtx {
    VkState s;
    std::vector<VkSlot*> slots; VkSlot* cur = nullptr;
    bool pass = false, wrote = false; GLuint pass_fbo = 0; int fw = 0, fh = 0; uint32_t pass_key = 0;
    VkPipeline pipe = VK_NULL_HANDLE; VkPipeKey key; bool key_ok = false;
    VkViewport vp{}; VkRect2D rc{}; bool dyn_ok = false; uint32_t sm = 0, sw = 0, sr = 0; float bc[4] = {};
    VkDescriptorSet set = VK_NULL_HANDLE; VkPipelineLayout set_pl = VK_NULL_HANDLE; uint32_t set_off = 0;
    GLuint u_prog = 0; uint32_t u_gen = 0, u_off = 0; VkBuffer u_buf = VK_NULL_HANDLE; VkSlot* u_slot = nullptr;
    VkView* view = nullptr;
    GLuint query = 0;
    uint32_t tgen = 1;   // changes of the bound textures
    struct { VkSlot* slot = nullptr; GLuint prog = 0; uint32_t tgen = 0, ugen = 0, xgen = 0; VkBuffer ubuf = VK_NULL_HANDLE; } last;   // what c.set was built from
    std::unordered_map<uint64_t, VkDescriptorSet> sets; std::vector<VkDescriptorPool> dp; uint32_t vgen = 0;   // sets kept between frames, keyed by view number: a set of a deleted view is never found again
};
static std::atomic<uint32_t> vk_xgen{1}, vk_vgen{1};   // changes of any sampler or view; program layouts that went away
static std::recursive_mutex vk_mx;   // tables, garbage, pipelines
static std::mutex vk_qmx;            // queue
// submits go to the card from a helper thread, in order: the driver spends a good part of the frame in them
struct VkSend { VkCommandBuffer cmd; VkFence fence; VkSemaphore wait, signal; };
struct VkSender { std::mutex mx; std::condition_variable cv, done; std::deque<VkSend> q; uint64_t in = 0; std::atomic<uint64_t> out{0}; int waiting = 0; bool on = false, asleep = false; };
static VkSender& vk_send = *new VkSender;   // never destroyed: the thread may outlive the statics at exit
// cycles spent per kind of work (TTT_BENCHMARK or TTT_VK_PROF=1)
enum { VP_DRAW, VP_PASS, VP_PIPE, VP_SET, VP_COPY, VP_BUF, VP_TEX, VP_SEND, VP_WAIT, VP_CARD, VP_N };
static const char* const VP_NAME[VP_N] = {"dibujos", "pases", "estados", "texturas de cada dibujo", "copias", "vertices", "subidas de texturas", "cerrar envio", "esperas", "envio (hilo aparte)"};
static std::atomic<uint64_t> vp_t[VP_N], vp_n[VP_N], vp_sets, vp_flush, vp_ub;
static const bool vp_on = [] { const char* a = getenv("TTT_VK_PROF"); const char* b = getenv("TTT_BENCHMARK"); return a && *a ? *a != '0' : b && *b && *b != '0'; }();
struct VkCount { int k; uint64_t t; VkCount(int k) : k(k), t(vp_on ? __rdtsc() : 0) {} ~VkCount() { if (vp_on) { vp_t[k].fetch_add(__rdtsc() - t, std::memory_order_relaxed); vp_n[k].fetch_add(1, std::memory_order_relaxed); } } };
static void vk_send_thread() {
    std::unique_lock<std::mutex> l(vk_send.mx);
    for (;;) {
        while (vk_send.q.empty()) { vk_send.asleep = true; vk_send.cv.wait(l); }
        vk_send.asleep = false;
        VkSend s = vk_send.q.front(); vk_send.q.pop_front();
        l.unlock();
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        VkPipelineStageFlags st = VK_PIPELINE_STAGE_TRANSFER_BIT;
        si.commandBufferCount = 1; si.pCommandBuffers = &s.cmd;
        if (s.wait) { si.waitSemaphoreCount = 1; si.pWaitSemaphores = &s.wait; si.pWaitDstStageMask = &st; }
        if (s.signal) { si.signalSemaphoreCount = 1; si.pSignalSemaphores = &s.signal; }
        VkResult r;
        { VkCount t(VP_CARD); vkEndCommandBuffer(s.cmd); std::lock_guard<std::mutex> g(vk_qmx); r = vkQueueSubmit(vk_queue, 1, &si, s.fence); }
        if (r != VK_SUCCESS) { static int n = 0; if (n++ < 5) printf("vk: envio fallido (%d)\n", (int)r); if (r == VK_ERROR_DEVICE_LOST) gfx_device_lost("envio"); }
        l.lock();
        vk_send.out++;
        if (vk_send.waiting) vk_send.done.notify_all();
    }
}
static void vk_sent(uint64_t ticket) {   // until that submit is in the queue of the card
    if (vk_send.out.load(std::memory_order_acquire) >= ticket) return;
    std::unique_lock<std::mutex> l(vk_send.mx);
    vk_send.waiting++; vk_send.done.wait(l, [&] { return vk_send.out.load() >= ticket; }); vk_send.waiting--;
}
static void vk_idle() {
    uint64_t n; { std::lock_guard<std::mutex> l(vk_send.mx); n = vk_send.in; }
    vk_sent(n);
    std::lock_guard<std::mutex> g(vk_qmx); vkDeviceWaitIdle(vk_dev);
}
static inline bool vk_slot_done(VkSlot* s) { return vk_send.out.load(std::memory_order_acquire) >= s->ticket && vkGetFenceStatus(vk_dev, s->fence) == VK_SUCCESS; }
static void vk_slot_wait(VkSlot* s) { VkCount t(VP_WAIT); vk_sent(s->ticket); vkWaitForFences(vk_dev, 1, &s->fence, VK_TRUE, UINT64_MAX); }
#ifdef _WIN32   // thread_local costs a function call on MinGW and this is read on every call: a slot of the thread block instead
static const DWORD vk_tlsi = TlsAlloc();
static inline VCtx* vk_tls_get() { return vk_tlsi < 64 ? (VCtx*)__readgsqword(0x1480 + vk_tlsi * 8) : (VCtx*)TlsGetValue(vk_tlsi); }
static inline void vk_tls_set(VCtx* c) { TlsSetValue(vk_tlsi, c); }
#else
static thread_local VCtx* vk_tls_v = nullptr;
static inline VCtx* vk_tls_get() { return vk_tls_v; }
static inline void vk_tls_set(VCtx* c) { vk_tls_v = c; }
#endif
static std::vector<VCtx*> vk_ctxs;
static VCtx* vk_ctx_new() { VCtx* c = new VCtx(); std::lock_guard<std::recursive_mutex> g(vk_mx); vk_ctxs.push_back(c); return c; }
static inline VCtx* vk_ctx() { VCtx* c = vk_tls_get(); if (!c) { c = vk_ctx_new(); vk_tls_set(c); } return c; }
#define vc vk_ctx()
static std::atomic<uint64_t> vk_epoch{1};
struct VkTrash { uint64_t at; std::function<void()> fn; };
static std::vector<VkTrash> vk_trash;
static VkView vk_main, vk_second;
static std::atomic<int> vk_vs{0};

static uint64_t vk_oldest() {
    uint64_t m = ~0ull;
    for (VCtx* c : vk_ctxs) for (VkSlot* s : c->slots) {
        uint64_t b = s->begun.load();
        if (!b) continue;
        if (s->flying && vk_slot_done(s)) continue;
        m = std::min(m, b);
    }
    return m;
}
static void vk_later(std::function<void()> fn) {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    vk_trash.push_back({++vk_epoch, std::move(fn)});
}
static void vk_sweep() {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    if (vk_trash.empty()) return;
    uint64_t m = vk_oldest(); size_t n = 0;
    while (n < vk_trash.size() && vk_trash[n].at <= m) vk_trash[n++].fn();
    vk_trash.erase(vk_trash.begin(), vk_trash.begin() + n);
}

static const uint32_t VK_MARKS = 4096;
static void vk_marks_read(VkSlot* s) {   // the commands of the slot are finished
    if (s->marks.empty()) return;
    std::vector<uint64_t> v(s->marks.size());
    bool ok = vkGetQueryPoolResults(vk_dev, s->qp, 0, (uint32_t)v.size(), v.size() * 8, v.data(), 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS;
    for (size_t i = 0; i < v.size(); i++) if (VkQuery* q = vt_q.get(s->marks[i].first)) { q->t[s->marks[i].second] = ok ? (uint64_t)((double)v[i] * vk_tick) : 0; if (q->left > 0) q->left--; if (q->in == s) q->in = nullptr; }
    s->marks.clear();
}
static void vk_slot_reset(VkSlot* s) {
    vk_marks_read(s);
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    vkResetFences(vk_dev, 1, &s->fence);
    vkResetCommandPool(vk_dev, s->pool, 0);
    for (size_t i = 0; i <= s->dpi && i < s->dp.size(); i++) vkResetDescriptorPool(vk_dev, s->dp[i], 0);
    s->dpi = 0; s->sets.clear();
    for (auto& c : s->up) c.at = 0;
    s->upi = 0; s->flying = false; s->begun = 0;
}
static VkSlot* vk_slot_new() {
    VkSlot* s = new VkSlot();
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT; pi.queueFamilyIndex = vk_family;
    vkCreateCommandPool(vk_dev, &pi, nullptr, &s->pool);
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool = s->pool; ai.commandBufferCount = 1;
    vkAllocateCommandBuffers(vk_dev, &ai, &s->cmd);
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    vkCreateFence(vk_dev, &fi, nullptr, &s->fence);
    return s;
}
static void vk_barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    const VkPipelineStageFlags gfx = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    vkCmdPipelineBarrier(cmd, gfx, gfx, 0, 1, &b, 0, nullptr, 0, nullptr);
}
static VkCommandBuffer vk_cmd() {
    VCtx& c = *vc;
    if (c.cur) return c.cur->cmd;
    VkSlot* s = nullptr;
    for (VkSlot* q : c.slots) if (!q->begun || (q->flying && vk_slot_done(q))) { s = q; break; }
    if (!s && c.slots.size() < 24) {
        s = vk_slot_new();
        std::lock_guard<std::recursive_mutex> g(vk_mx);
        c.slots.push_back(s);
    }
    if (!s) {
        s = c.slots[0];
        for (VkSlot* q : c.slots) if (q->begun < s->begun) s = q;
        vk_slot_wait(s);
    }
    vk_slot_reset(s);
    s->begun = vk_epoch.load();
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(s->cmd, &bi);
    if (s->qp) vkCmdResetQueryPool(s->cmd, s->qp, 0, VK_MARKS);
    c.cur = s; c.pass = false; c.wrote = true; c.pipe = VK_NULL_HANDLE; c.key_ok = false; c.dyn_ok = false; c.set = VK_NULL_HANDLE; c.u_slot = nullptr;
    return s->cmd;
}
static void vk_pass_end() { VCtx& c = *vc; if (c.pass) { vkCmdEndRenderPass(c.cur->cmd); c.pass = false; c.wrote = true; } }
// outside a render pass, with everything written before visible
static VkCommandBuffer vk_xfer() {
    VkCommandBuffer cmd = vk_cmd();
    vk_pass_end();
    if (vc->wrote) { vk_barrier(cmd); vc->wrote = false; }
    return cmd;
}
static bool vk_submit(VkSemaphore wait = VK_NULL_HANDLE, VkSemaphore signal = VK_NULL_HANDLE) {
    VCtx& c = *vc;
    if (!c.cur) return true;
    VkCount cn(VP_SEND);
    vk_pass_end();
    VkSlot* s = c.cur;
    bool wake;
    {
        std::lock_guard<std::recursive_mutex> g(vk_mx); std::lock_guard<std::mutex> l(vk_send.mx);
        if (!vk_send.on) { vk_send.on = true; std::thread(vk_send_thread).detach(); }
        s->ticket = ++vk_send.in; s->flying = true;
        vk_send.q.push_back({s->cmd, s->fence, wait, signal}); wake = vk_send.asleep;
    }
    if (wake) vk_send.cv.notify_one();
    c.cur = nullptr;
    vk_sweep();
    return true;
}
static void vk_submit_wait() {
    vk_cmd();
    VkSlot* s = vc->cur;
    if (vk_submit()) vk_slot_wait(s);
}
struct VkRoom { VkBuffer b; VkDeviceSize off; uint8_t* p; };
static VkRoom vk_room(VkDeviceSize n, VkDeviceSize align) {
    vk_cmd();
    VkSlot* s = vc->cur;
    for (; s->upi < s->up.size(); s->upi++) {
        VkChunk& c = s->up[s->upi];
        VkDeviceSize o = (c.at + align - 1) / align * align;
        if (o + n <= c.cap) { c.at = o + n; return {c.b, o, c.map + o}; }
    }
    VkChunk c{};
    c.cap = std::max<VkDeviceSize>(n, 2u << 20);
    vk_buffer_make(c.cap, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true, &c.b, &c.mem, &c.map);
    c.at = n;
    s->up.push_back(c); s->upi = s->up.size() - 1;
    return {c.b, 0, c.map};
}

static void vk_unknown(const char* what, GLenum v) {   // nothing of OpenGL may be ignored in silence
    static std::mutex m; static std::vector<std::pair<const char*, GLenum>> seen; std::lock_guard<std::mutex> g(m);
    for (auto& s : seen) if (s.second == v && !strcmp(s.first, what)) return;
    seen.push_back({what, v}); printf("vk: %s 0x%X sin equivalente\n", what, v);
}
// ---- textures
static VkImageAspectFlags vk_aspect(const VkTex& t) { return t.depth ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_COLOR_BIT; }
static int vk_px(VkFormat f) { return f == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : f == VK_FORMAT_R8_UNORM ? 1 : 4; }
static VkFormat vk_format(GLint f) {
    switch (f) {
    case GL_RGBA8: case GL_RGBA: return VK_FORMAT_R8G8B8A8_UNORM;
    case 0x881A: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case 0x8229: return VK_FORMAT_R8_UNORM;
    case 0x822E: return VK_FORMAT_R32_SFLOAT;
    case GL_DEPTH24_STENCIL8: return vk_depth_fmt;
    }
    static int n = 0; if (n++ < 10) printf("vk: formato de textura 0x%X sin equivalente\n", f);
    return VK_FORMAT_R8G8B8A8_UNORM;
}
static void vk_tex_drop(VkTex& t) {
    if (!t.img) return;
    VkImage i = t.img; VmaAllocation m = t.mem; VkImageView a = t.view, b = t.att;
    vk_xgen++;
    vk_later([=] { if (a) vkDestroyImageView(vk_dev, a, nullptr); if (b) vkDestroyImageView(vk_dev, b, nullptr); vmaDestroyImage(vk_vma, i, m); });
    t.img = VK_NULL_HANDLE; t.view = t.att = VK_NULL_HANDLE; t.gen = 0;
}
static VkImageView vk_view(const VkTex& t, VkImageAspectFlags as, int levels) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = t.img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = t.fmt;
    vi.subresourceRange = {as, 0, (uint32_t)levels, 0, 1};
    VkImageView v = VK_NULL_HANDLE; vkCreateImageView(vk_dev, &vi, nullptr, &v);
    return v;
}
static bool vk_tex_make(VkTex& t, VkFormat f, int w, int h, int levels, int samples) {
    VkTex old = t;
    t.img = VK_NULL_HANDLE; t.view = t.att = VK_NULL_HANDLE; vk_xgen++;
    t.fmt = f; t.w = w; t.h = h; t.levels = levels; t.samples = samples; t.depth = f == vk_depth_fmt;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = f; ii.extent = {(uint32_t)w, (uint32_t)h, 1}; ii.mipLevels = levels; ii.arrayLayers = 1;
    ii.samples = (VkSampleCountFlagBits)samples; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
               (t.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) | (t.stor ? VK_IMAGE_USAGE_STORAGE_BIT : 0);
    VmaAllocationCreateInfo ai{}; ai.usage = VMA_MEMORY_USAGE_AUTO;
    VkResult r = vmaCreateImage(vk_vma, &ii, &ai, &t.img, &t.mem, nullptr);
    if (r != VK_SUCCESS) { printf("vk: sin memoria para una textura de %dx%d (%d)\n", w, h, (int)r); t.img = VK_NULL_HANDLE; vk_tex_drop(old); return false; }
    VkCommandBuffer cmd = vk_xfer();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = t.img; b.subresourceRange = {vk_aspect(t), 0, (uint32_t)levels, 0, 1}; b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    if (t.depth) { VkClearDepthStencilValue z{0.0f, 0}; vkCmdClearDepthStencilImage(cmd, t.img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &b.subresourceRange); }
    else { VkClearColorValue z{}; vkCmdClearColorImage(cmd, t.img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &b.subresourceRange); }
    vc->wrote = true;
    if (old.img && old.fmt == f && old.w == w && old.h == h && old.samples == samples) {
        cmd = vk_xfer();
        for (int l = 0; l < old.levels && l < levels; l++) {
            VkImageCopy k{}; k.srcSubresource = k.dstSubresource = {vk_aspect(t), (uint32_t)l, 0, 1};
            k.extent = {(uint32_t)std::max(1, w >> l), (uint32_t)std::max(1, h >> l), 1};
            vkCmdCopyImage(cmd, old.img, VK_IMAGE_LAYOUT_GENERAL, t.img, VK_IMAGE_LAYOUT_GENERAL, 1, &k);
        }
        vc->wrote = true;
    }
    vk_tex_drop(old);
    t.att = vk_view(t, vk_aspect(t), 1);
    t.gen = ++vk_gen;
    return true;
}
static VkImageView vk_tex_view(VkTex& t) {
    if (!t.view) { static std::atomic<uint64_t> n{0}; t.view = vk_view(t, t.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, std::max(1, std::min(t.made ? t.made : 1, t.maxl + 1))); t.vser = ++n; }
    return t.view;
}
static void vk_view_dirty(VkTex& t) {
    if (!t.view) return;
    VkImageView v = t.view; t.view = VK_NULL_HANDLE; vk_xgen++;
    vk_later([=] { vkDestroyImageView(vk_dev, v, nullptr); });
}
static VkSampler vk_sampler(VkTex& t) {
    if (t.smp) return t.smp;
    bool mip = t.minf >= 0x2700, lin = t.minf == GL_LINEAR || t.minf == 0x2701 || t.minf == 0x2703, mlin = t.minf == 0x2702 || t.minf == 0x2703;
    float an = std::min(t.aniso, vk_max_aniso);
    int16_t bi = (int16_t)(t.bias * 256.0f);
    uint64_t k = (uint64_t)mip | (uint64_t)lin << 1 | (uint64_t)mlin << 2 | (uint64_t)(t.magf == GL_LINEAR) << 3 | (uint64_t)(t.wraps == GL_REPEAT) << 4 |
                 (uint64_t)(t.wrapt == GL_REPEAT) << 5 | (uint64_t)(an * 16.0f) << 8 | (uint64_t)(uint16_t)bi << 32;
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    VkSampler& s = vk_samplers[k];
    if (!s) {
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.minFilter = lin ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; si.magFilter = t.magf == GL_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        si.mipmapMode = mlin ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = t.wraps == GL_REPEAT ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeV = t.wrapt == GL_REPEAT ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod = mip ? VK_LOD_CLAMP_NONE : 0.25f; si.mipLodBias = mip ? t.bias : 0.0f;
        if (an > 1.0f) { si.anisotropyEnable = VK_TRUE; si.maxAnisotropy = an; }
        vkCreateSampler(vk_dev, &si, nullptr, &s);
    }
    return t.smp = s;
}
static GLuint* vk_units(GLenum t) { return t == GL_TEXTURE_2D_MULTISAMPLE ? vc->s.texms : t == 0x8C2A ? vc->s.texb : vc->s.tex; }
static VkTex* vk_bound(GLenum target) { return vt_tex.get(vk_units(target)[vc->s.at]); }

static uint16_t vk_half(float f) {
    uint32_t x; memcpy(&x, &f, 4);
    uint32_t s = (x >> 16) & 0x8000, m = x & 0x7FFFFF; int e = (int)((x >> 23) & 0xFF);
    if (e == 255) return (uint16_t)(s | 0x7C00 | (m ? 0x200 : 0));
    e -= 112;
    if (e >= 31) return (uint16_t)(s | 0x7C00);
    if (e <= 0) {
        if (e < -10) return (uint16_t)s;
        m |= 0x800000; int sh = 14 - e; uint32_t r = m >> sh, rem = m & ((1u << sh) - 1), hf = 1u << (sh - 1);
        return (uint16_t)(s | (r + (rem > hf || (rem == hf && (r & 1)))));
    }
    uint32_t r = s | (uint32_t)e << 10 | m >> 13, rem = m & 0x1FFF;
    return (uint16_t)(r + (rem > 0x1000 || (rem == 0x1000 && (r & 1))));
}
static float vk_unhalf(uint16_t h) {
    uint32_t s = (uint32_t)(h & 0x8000) << 16, e = (h >> 10) & 31, m = h & 0x3FF; float f;
    if (e == 0) { f = (float)m * (1.0f / 16777216.0f); return s ? -f : f; }
    uint32_t x = s | (e == 31 ? 0x7F800000u : (e + 112) << 23) | m << 13; memcpy(&f, &x, 4);
    return f;
}
static void vk_tex_put(VkTex& t, int l, int x, int y, int w, int h, GLenum fmt, GLenum type, const void* px) {
    if (!t.img || t.depth || w <= 0 || h <= 0 || !px) return;
    const VkState& s = vc->s;
    int bpp = vk_px(t.fmt), n = fmt == 0x1903 ? 1 : 4, sb = n * (type == GL_FLOAT ? 4 : type == 0x140B ? 2 : 1);
    size_t src = (size_t)(s.ur > 0 ? s.ur : w) * sb; src = (src + s.ua - 1) / s.ua * s.ua;
    VkCommandBuffer cmd = vk_xfer();
    const size_t row = ((size_t)w * bpp + vk_row_align - 1) / vk_row_align * vk_row_align;
    VkRoom r = vk_room((VkDeviceSize)row * h, vk_copy_align);
    for (int j = 0; j < h; j++) {
        const uint8_t* a = (const uint8_t*)px + src * j; uint8_t* d = r.p + row * j;
        if (t.fmt == VK_FORMAT_R16G16B16A16_SFLOAT && type == GL_FLOAT) { const float* q = (const float*)a; uint16_t* o = (uint16_t*)d; for (int i = 0; i < w * 4; i++) o[i] = vk_half(q[i]); }
        else if (fmt == GL_BGRA) { const uint32_t* q = (const uint32_t*)a; uint32_t* o = (uint32_t*)d; for (int i = 0; i < w; i++) { uint32_t v = q[i]; o[i] = (v & 0xFF00FF00u) | (v >> 16 & 0xFF) | (v & 0xFF) << 16; } }
        else memcpy(d, a, (size_t)w * bpp);
    }
    VkBufferImageCopy k{}; k.bufferOffset = r.off; k.bufferRowLength = (uint32_t)(row / bpp); k.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)l, 0, 1};
    k.imageOffset = {x, y, 0}; k.imageExtent = {(uint32_t)w, (uint32_t)h, 1};
    vkCmdCopyBufferToImage(cmd, r.b, t.img, VK_IMAGE_LAYOUT_GENERAL, 1, &k);
    vc->wrote = true;
}
static int vk_chain(int w, int h) { int n = 1; while ((w | h) >> n) n++; return n; }

static void __stdcall v_glGenTextures(GLsizei n, GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) o[i] = vt_tex.add(); }
static void __stdcall v_glDeleteTextures(GLsizei n, const GLuint* o) {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    for (int i = 0; i < n; i++) {
        if (!o[i]) continue;
        for (int u = 0; u < 48; u++) { if (vc->s.tex[u] == o[i]) vc->s.tex[u] = 0; if (vc->s.texms[u] == o[i]) vc->s.texms[u] = 0; if (vc->s.texb[u] == o[i]) vc->s.texb[u] = 0; }
        VkTex* t = vt_tex.take(o[i]);
        if (t) { vk_tex_drop(*t); vk_later([t] { delete t; }); }
    }
}
static void __stdcall v_glBindTexture(GLenum t, GLuint i) { GLuint& u = vk_units(t)[vc->s.at]; if (u != i) { u = i; vc->tgen++; } }
static void __stdcall v_glActiveTexture(GLenum u) { int i = (int)(u - GL_TEXTURE0); if (i >= 0 && i < 48) vc->s.at = i; }
static void __stdcall v_glTexImage2D(GLenum tg, GLint l, GLint inf, GLsizei w, GLsizei h, GLint, GLenum fmt, GLenum type, const void* px) { VkCount cn_(VP_TEX);
    VkTex* t = vk_bound(tg);
    if (!t || w <= 0 || h <= 0) return;
    VkFormat f = vk_format(inf);
    if (l == 0) {
        bool same = t->img && t->fmt == f && t->w == w && t->h == h && t->samples == 1;
        if (!same) { vk_tex_drop(*t); if (!vk_tex_make(*t, f, w, h, 1, 1)) return; }
        if (t->made != 1) { t->made = 1; vk_view_dirty(*t); }
    } else {
        if (!t->img) return;
        if (l >= t->levels && !vk_tex_make(*t, t->fmt, t->w, t->h, vk_chain(t->w, t->h), 1)) return;
        if (l >= t->levels) return;
        if (std::max(1, t->w >> l) != w || std::max(1, t->h >> l) != h) { static int n = 0; if (n++ < 5) printf("vk: nivel %d de %dx%d no encaja en %dx%d\n", l, w, h, t->w, t->h); return; }
        if (l + 1 > t->made) { t->made = l + 1; vk_view_dirty(*t); }
    }
    vk_tex_put(*t, l, 0, 0, w, h, fmt, type, px);
}
static void __stdcall v_glTexSubImage2D(GLenum tg, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, const void* px) { VkCount cn_(VP_TEX);
    VkTex* t = vk_bound(tg);
    if (!t || !t->img || l >= t->levels || x < 0 || y < 0 || x + w > std::max(1, t->w >> l) || y + h > std::max(1, t->h >> l)) return;
    vk_tex_put(*t, l, x, y, w, h, fmt, type, px);
}
static int vk_samples_for(int n) { VkSampleCountFlags f = vk_samples; int s = n >= 8 ? 8 : n >= 4 ? 4 : n >= 2 ? 2 : 1; while (s > 1 && !(f & s)) s >>= 1; return s; }
static void __stdcall v_glTexImage2DMultisample(GLenum tg, GLsizei n, GLenum f, GLsizei w, GLsizei h, GLboolean) {
    VkTex* t = vk_bound(tg);
    if (!t || w <= 0 || h <= 0) return;
    vk_tex_drop(*t); vk_tex_make(*t, vk_format((GLint)f), w, h, 1, vk_samples_for(n)); t->made = 1;
}
static void __stdcall v_glTexParameteri(GLenum tg, GLenum p, GLint v) {
    VkTex* t = vk_bound(tg); if (!t) return;
    auto set = [&](auto& f) { if (f == (std::decay_t<decltype(f)>)v) return false; f = (std::decay_t<decltype(f)>)v; return true; };
    switch (p) {
    case GL_TEXTURE_MIN_FILTER: if (!set(t->minf)) return; break;
    case GL_TEXTURE_MAG_FILTER: if (!set(t->magf)) return; break;
    case GL_TEXTURE_WRAP_S: if (!set(t->wraps)) return; break;
    case GL_TEXTURE_WRAP_T: if (!set(t->wrapt)) return; break;
    case GL_TEXTURE_MAX_LEVEL: if (t->maxl != v) { t->maxl = v; vk_view_dirty(*t); } return;
    default: vk_unknown("ajuste de textura", p); return;
    }
    t->smp = VK_NULL_HANDLE; vk_xgen++;
}
static void __stdcall v_glTexParameterf(GLenum tg, GLenum p, GLfloat v) {
    VkTex* t = vk_bound(tg); if (!t) return;
    if (p == GL_TEXTURE_MAX_ANISOTROPY_EXT) t->aniso = v; else if (p == GL_TEXTURE_LOD_BIAS) t->bias = v; else { v_glTexParameteri(tg, p, (GLint)v); return; }
    t->smp = VK_NULL_HANDLE; vk_xgen++;
}
static void __stdcall v_glGenerateMipmap(GLenum tg) { VkCount cn_(VP_COPY);
    VkTex* t = vk_bound(tg);
    if (!t || !t->img || t->depth) return;
    int n = vk_chain(t->w, t->h);
    if (t->levels < n && !vk_tex_make(*t, t->fmt, t->w, t->h, n, 1)) return;
    for (int l = 1; l < n; l++) {
        VkCommandBuffer cmd = vk_xfer();
        VkImageBlit b{}; b.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)l - 1, 0, 1}; b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)l, 0, 1};
        b.srcOffsets[1] = {std::max(1, t->w >> (l - 1)), std::max(1, t->h >> (l - 1)), 1}; b.dstOffsets[1] = {std::max(1, t->w >> l), std::max(1, t->h >> l), 1};
        vkCmdBlitImage(cmd, t->img, VK_IMAGE_LAYOUT_GENERAL, t->img, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
        vc->wrote = true;
    }
    if (t->made != n) { t->made = n; vk_view_dirty(*t); }
}
static void __stdcall v_glPixelStorei(GLenum p, GLint v) { if (p == GL_UNPACK_ALIGNMENT) vc->s.ua = v; else if (p == GL_UNPACK_ROW_LENGTH) vc->s.ur = v; else if (p == GL_PACK_ALIGNMENT) vc->s.pa = v; }

// ---- buffers
static VkBufMem vk_zero;
static std::vector<VkBufMem> vk_spare;   // memory of deleted buffers, already out of the GPU: the port renews some at every flush
static void vk_spare_put(const VkBufMem& m) { if (vk_spare.size() < 24 && m.cap <= (4u << 20)) vk_spare.push_back(m); else vmaDestroyBuffer(vk_vma, m.b, m.mem); }
static void vk_buf_new(VkBuf& b, VkDeviceSize n, bool local = false) {   // local: without a view for the CPU
    auto fits = [&](const VkBufMem& q) { return q.cap >= n && !q.map == local; };
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    if (b.cur.b) { b.cur.free_at = b.used ? ++vk_epoch : 0; b.old.push_back(b.cur); b.cur = VkBufMem(); }
    uint64_t m = vk_oldest();
    for (size_t i = 0; i < b.old.size(); i++) if (b.old[i].free_at <= m && fits(b.old[i])) { b.cur = b.old[i]; b.old.erase(b.old.begin() + i); break; }
    if (!b.cur.b) for (size_t i = vk_spare.size(); i-- > 0;) if (fits(vk_spare[i]) && vk_spare[i].cap <= n * 4 + 65536) { b.cur = vk_spare[i]; vk_spare.erase(vk_spare.begin() + i); break; }
    if (!b.cur.b) {
        for (size_t i = 0; i < b.old.size();) if (b.old[i].free_at <= m) { vmaDestroyBuffer(vk_vma, b.old[i].b, b.old[i].mem); b.old.erase(b.old.begin() + i); } else i++;
        b.cur.cap = std::max<VkDeviceSize>(n + n / 2, 4096);
        if (local) vk_buffer_local(b.cur.cap, &b.cur.b, &b.cur.mem);
        else vk_buffer_make(b.cur.cap, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, &b.cur.b, &b.cur.mem, &b.cur.map);
    }
    b.used = false;
}
static VkBuf* vk_buf_bound(GLenum t) { if (t == GL_ARRAY_BUFFER) return vt_buf.get(vc->s.abuf); if (t == GL_ELEMENT_ARRAY_BUFFER) { VkVao* v = vt_vao.get(vc->s.vao); return v ? vt_buf.get(v->ibo) : nullptr; } return vt_buf.get(t == 0x8C2A ? vc->s.tbuf : t == 0x8F36 ? vc->s.crbuf : t == 0x8C8E ? vc->s.fbuf : 0); }
static void __stdcall v_glGenBuffers(GLsizei n, GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) o[i] = vt_buf.add(); }
static void __stdcall v_glDeleteBuffers(GLsizei n, const GLuint* o) {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    for (int i = 0; i < n; i++) {
        VkBuf* b = vt_buf.take(o[i]); if (!b) continue;
        if (vc->s.abuf == o[i]) vc->s.abuf = 0;
        vk_later([b] { if (b->cur.b) b->old.push_back(b->cur); for (auto& m : b->old) vk_spare_put(m); delete b; });
    }
}
static void __stdcall v_glBindBuffer(GLenum t, GLuint i) { if (t == GL_ARRAY_BUFFER) vc->s.abuf = i; else if (t == GL_ELEMENT_ARRAY_BUFFER) { VkVao* v = vt_vao.get(vc->s.vao); if (v) v->ibo = i; } else if (t == 0x8C2A) vc->s.tbuf = i; else if (t == 0x8F36) vc->s.crbuf = i; }
static void __stdcall v_glBufferData(GLenum t, GLsizeiptr n, const void* p, GLenum) { VkCount cn_(VP_BUF);
    VkBuf* b = vk_buf_bound(t); if (!b) return;
    const bool local = vk_local && !p;
    if (!b->cur.b || b->used || b->cur.cap < (VkDeviceSize)n || !b->cur.map != local) vk_buf_new(*b, (VkDeviceSize)std::max<GLsizeiptr>(n, 1), local);
    b->size = (VkDeviceSize)n;
    if (p && b->cur.map) memcpy(b->cur.map, p, (size_t)n);
}
static void __stdcall v_glBufferSubData(GLenum t, GLintptr o, GLsizeiptr n, const void* p) { VkCount cn_(VP_BUF);
    VkBuf* b = vk_buf_bound(t);
    if (!b || !b->cur.b || o < 0 || n <= 0 || (VkDeviceSize)(o + n) > b->size) return;
    if (!b->cur.map) {   // through a copy, in order with the draws
        VkCommandBuffer cmd = vk_xfer(); VkRoom r = vk_room((VkDeviceSize)n, 16); memcpy(r.p, p, (size_t)n);
        VkBufferCopy k{r.off, (VkDeviceSize)o, (VkDeviceSize)n}; vkCmdCopyBuffer(cmd, r.b, b->cur.b, 1, &k); b->used = true; vc->wrote = true; return;
    }
    if (b->used) { VkBufMem was = b->cur; vk_buf_new(*b, b->size); if (b->cur.b != was.b && b->cur.map) memcpy(b->cur.map, was.map, (size_t)b->size); }
    if (b->cur.map) memcpy(b->cur.map + o, p, (size_t)n);
}
static void __stdcall v_glGenVertexArrays(GLsizei n, GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) o[i] = vt_vao.add(); }
static void __stdcall v_glDeleteVertexArrays(GLsizei n, const GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) { if (vc->s.vao == o[i]) vc->s.vao = 0; delete vt_vao.take(o[i]); } }
static void __stdcall v_glBindVertexArray(GLuint i) { vc->s.vao = i; }
static void vk_attr_on(GLuint i, bool on) { VkVao* v = vt_vao.get(vc->s.vao); if (v && i < 16) { v->a[i].on = on; v->gen++; } }
static void __stdcall v_glEnableVertexAttribArray(GLuint i) { vk_attr_on(i, true); }
static void __stdcall v_glDisableVertexAttribArray(GLuint i) { vk_attr_on(i, false); }
static void __stdcall v_glVertexAttribPointer(GLuint i, GLint n, GLenum type, GLboolean norm, GLsizei stride, const void* p) {
    VkVao* v = vt_vao.get(vc->s.vao); if (!v || i >= 16) return;
    VkAttr& a = v->a[i];
    a.buf = vc->s.abuf; a.n = n; a.type = type; a.norm = norm != 0; a.off = (uint32_t)(size_t)p;
    a.stride = stride ? stride : n * (type == GL_FLOAT ? 4 : 1); v->gen++;
}

static void __stdcall v_glTexBuffer(GLenum t, GLenum, GLuint b) { VkTex* x = vk_bound(t); if (x) x->tbuf = b; }
static void __stdcall v_glVertexAttribIPointer(GLuint, GLint, GLenum, GLsizei, const void*) {}
static void __stdcall v_glBindBufferRange(GLenum t, GLuint, GLuint b, GLintptr o, GLsizeiptr) { if (t == 0x8C8E) { vc->s.fbuf = b; vc->s.foff = o; } }
static void __stdcall v_glCopyBufferSubData(GLenum rt, GLenum wt, GLintptr ro, GLintptr wo, GLsizeiptr n) { VkCount cn_(VP_BUF);
    VkBuf *a = vk_buf_bound(rt), *b = vk_buf_bound(wt);
    if (!a || !b || !a->cur.b || !b->cur.b || n <= 0 || (VkDeviceSize)(ro + n) > a->size || (VkDeviceSize)(wo + n) > b->size) return;
    VkBufferCopy k{(VkDeviceSize)ro, (VkDeviceSize)wo, (VkDeviceSize)n};
    vkCmdCopyBuffer(vk_xfer(), a->cur.b, b->cur.b, 1, &k);
    a->used = b->used = true; vc->wrote = true;
}
static void __stdcall v_glGetBufferSubData(GLenum t, GLintptr o, GLsizeiptr n, void* p) {
    VkBuf* b = vk_buf_bound(t);
    if (!b || !b->cur.b || o < 0 || (VkDeviceSize)(o + n) > b->size) return;
    if (!b->cur.map) {
        VkBufMem q; vk_buffer_make((VkDeviceSize)n, VK_BUFFER_USAGE_TRANSFER_DST_BIT, false, &q.b, &q.mem, &q.map); if (!q.map) return;
        VkBufferCopy k{(VkDeviceSize)o, 0, (VkDeviceSize)n}; vkCmdCopyBuffer(vk_xfer(), b->cur.b, q.b, 1, &k); vk_submit_wait();
        memcpy(p, q.map, (size_t)n); vmaDestroyBuffer(vk_vma, q.b, q.mem); return;
    }
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(vk_xfer(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    vk_submit_wait();
    memcpy(p, b->cur.map + o, (size_t)n);
}

// ---- programs
static GLuint __stdcall v_glCreateShader(GLenum t) { std::lock_guard<std::recursive_mutex> g(vk_mx); GLuint i = vt_sh.add(); if (i) vt_sh.get(i)->type = t; return i; }
static void __stdcall v_glShaderSource(GLuint i, GLsizei n, const GLchar* const* s, const GLint* len) {
    VkShad* h = vt_sh.get(i); if (!h) return;
    h->src.clear();
    for (int k = 0; k < n; k++) if (len && len[k] >= 0) h->src.append(s[k], len[k]); else h->src += s[k];
}
static void __stdcall v_glCompileShader(GLuint) {}
static void __stdcall v_glGetShaderiv(GLuint, GLenum, GLint* o) { *o = 1; }
static void __stdcall v_glGetShaderInfoLog(GLuint, GLsizei n, GLsizei* l, GLchar* o) { if (n > 0) o[0] = 0; if (l) *l = 0; }
static void __stdcall v_glDeleteShader(GLuint i) { std::lock_guard<std::recursive_mutex> g(vk_mx); delete vt_sh.take(i); }
static GLuint __stdcall v_glCreateProgram() { std::lock_guard<std::recursive_mutex> g(vk_mx); return vt_prog.add(); }
struct VkSources { std::string s[2]; };
static std::unordered_map<GLuint, VkSources> vk_src;
static void __stdcall v_glAttachShader(GLuint p, GLuint i) {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    VkShad* h = vt_sh.get(i); if (h && vt_prog.get(p)) vk_src[p].s[h->type == GL_VERTEX_SHADER ? 0 : 1] = h->src;
}
static uint64_t vk_text_hash(const std::string& s) { uint64_t h = 1469598103934665603ull; for (char c : s) h = (h ^ (uint8_t)c) * 1099511628211ull; return h; }
static void vk_warm_prog(GLuint i, uint64_t h);
static void vk_warm_wait(GLuint i, VkProg* p);
static void __stdcall v_glLinkProgram(GLuint i) {
    VkProg* p = vt_prog.get(i); if (!p) return;
    VkSources src;
    { std::lock_guard<std::recursive_mutex> g(vk_mx); src = vk_src[i]; vk_src.erase(i); }
    p->ok = p->cap.empty() ? spv_build(src.s[0].c_str(), src.s[1].c_str(), p->r, p->log) : spv_build_cs(src.s[0].c_str(), p->cap, p->r, p->log);
    if (!p->ok) return;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    if (!p->r.cs.empty()) { mi.codeSize = p->r.cs.size() * 4; mi.pCode = p->r.cs.data(); vkCreateShaderModule(vk_dev, &mi, nullptr, &p->vs); }
    else {
    mi.codeSize = p->r.vs.size() * 4; mi.pCode = p->r.vs.data(); vkCreateShaderModule(vk_dev, &mi, nullptr, &p->vs);
    mi.codeSize = p->r.fs.size() * 4; mi.pCode = p->r.fs.data(); vkCreateShaderModule(vk_dev, &mi, nullptr, &p->fs);
    }
    const bool cs = !p->r.cs.empty();
    const VkShaderStageFlags stg = cs ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    std::vector<VkDescriptorSetLayoutBinding> b;
    if (cs) b.push_back({SPV_OUT_BINDING, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stg, nullptr});
    if (p->r.block_binding >= 0) b.push_back({(uint32_t)p->r.block_binding, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, stg, nullptr});
    for (auto& s : p->r.samplers) b.push_back({(uint32_t)s.binding, s.buf ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, (uint32_t)s.count, stg, nullptr});
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount = (uint32_t)b.size(); li.pBindings = b.data();
    vkCreateDescriptorSetLayout(vk_dev, &li, nullptr, &p->sl);
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pi.setLayoutCount = 1; pi.pSetLayouts = &p->sl;
    VkPushConstantRange pc{VK_SHADER_STAGE_COMPUTE_BIT, 0, 12}; if (cs) { pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &pc; }
    vkCreatePipelineLayout(vk_dev, &pi, nullptr, &p->pl);
    if (cs) {
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.layout = p->pl;
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module = p->vs; ci.stage.pName = "main";
        if (vkCreateComputePipelines(vk_dev, vk_pcache, 1, &ci, nullptr, &p->cs) != VK_SUCCESS) { p->ok = false; p->log = "compute pipeline"; return; }
    }
    for (auto& s : p->r.samplers) p->bufs |= s.buf;
    p->block.assign((size_t)std::max(p->r.block_size, 16), 0);
    p->unit.assign(p->r.samplers.empty() ? 0 : (size_t)(p->r.samplers.back().first + p->r.samplers.back().count), 0);
    for (size_t k = 0; k < p->r.uniforms.size(); k++) for (int e = 0; e < p->r.uniforms[k].count; e++) p->loc.push_back({(int)k, e});
    for (size_t k = 0; k < p->r.samplers.size(); k++) for (int e = 0; e < p->r.samplers[k].count; e++) p->loc.push_back({-1 - (int)k, e});
    if (!cs) { p->hash = vk_text_hash(src.s[0] + src.s[1]); vk_warm_prog(i, p->hash); }
}
static void __stdcall v_glGetProgramiv(GLuint i, GLenum, GLint* o) { VkProg* p = vt_prog.get(i); *o = p && p->ok; }
static void __stdcall v_glGetProgramInfoLog(GLuint i, GLsizei n, GLsizei* l, GLchar* o) {
    VkProg* p = vt_prog.get(i); if (n <= 0) return;
    snprintf(o, (size_t)n, "%s", p ? p->log.c_str() : ""); if (l) *l = (GLsizei)strlen(o);
}
static void __stdcall v_glUseProgram(GLuint i) { vc->s.prog = i; }
static void __stdcall v_glDeleteProgram(GLuint i) {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    VkProg* p = vt_prog.take(i); if (!p) return;
    vk_warm_wait(i, p);
    std::vector<VkPipeline> dead;
    for (auto it = vk_pipes.begin(); it != vk_pipes.end();) if (it->first.prog == i) { dead.push_back(it->second); it = vk_pipes.erase(it); } else ++it;
    for (VCtx* c : vk_ctxs) if (c->key.prog == i) c->key_ok = false;
    vk_later([p, dead] {
        if (p->cs) vkDestroyPipeline(vk_dev, p->cs, nullptr);
        for (VkPipeline q : dead) vkDestroyPipeline(vk_dev, q, nullptr);
        if (p->vs) vkDestroyShaderModule(vk_dev, p->vs, nullptr);
        if (p->fs) vkDestroyShaderModule(vk_dev, p->fs, nullptr);
        if (p->pl) vkDestroyPipelineLayout(vk_dev, p->pl, nullptr);
        if (p->sl) { vkDestroyDescriptorSetLayout(vk_dev, p->sl, nullptr); vk_vgen++; }
        delete p;
    });
}
static GLint __stdcall v_glGetUniformLocation(GLuint i, const GLchar* n) {
    VkProg* p = vt_prog.get(i); if (!p) return -1;
    std::string s = n; int e = 0; size_t b = s.find('[');
    if (b != std::string::npos && s.back() == ']') { e = atoi(s.c_str() + b + 1); s.resize(b); }
    for (size_t k = 0; k < p->loc.size(); k++) {
        int u = p->loc[k].first;
        if (p->loc[k].second == e && (u >= 0 ? p->r.uniforms[u].name : p->r.samplers[-1 - u].name) == s) return (GLint)k;
    }
    return -1;
}
static void vk_uniform(VkProg* p, GLint l, const void* v, int bytes, int n, bool integer) {
    if (!p || l < 0 || (size_t)l >= p->loc.size()) return;
    int u = p->loc[l].first, e = p->loc[l].second;
    if (u < 0) { if (integer) { int& q = p->unit[p->r.samplers[-1 - u].first + e]; if (q != *(const GLint*)v) { q = *(const GLint*)v; p->ugen++; } } return; }
    const SpvUniform& q = p->r.uniforms[u];
    float cv;
    if (integer && q.type == GL_FLOAT) { cv = (float)*(const GLint*)v; v = &cv; }
    for (int k = 0; k < n && e + k < q.count; k++) {
        size_t o = (size_t)q.offset + (size_t)(e + k) * q.stride;
        if (o + bytes > p->block.size()) return;
        const uint8_t* a = (const uint8_t*)v + (size_t)k * bytes;
        if (memcmp(p->block.data() + o, a, bytes)) { memcpy(p->block.data() + o, a, bytes); p->gen++; }
    }
}
static void __stdcall v_glUniform1i(GLint l, GLint a) { vk_uniform(vt_prog.get(vc->s.prog), l, &a, 4, 1, true); }
static void __stdcall v_glUniform1f(GLint l, GLfloat a) { vk_uniform(vt_prog.get(vc->s.prog), l, &a, 4, 1, false); }
static void __stdcall v_glUniform2f(GLint l, GLfloat a, GLfloat b) { float v[2] = {a, b}; vk_uniform(vt_prog.get(vc->s.prog), l, v, 8, 1, false); }
static void __stdcall v_glUniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { float v[4] = {a, b, c, d}; vk_uniform(vt_prog.get(vc->s.prog), l, v, 16, 1, false); }
static void __stdcall v_glUniform4fv(GLint l, GLsizei n, const GLfloat* v) { vk_uniform(vt_prog.get(vc->s.prog), l, v, 16, n, false); }
static void __stdcall v_glUniformMatrix4fv(GLint l, GLsizei n, GLboolean tr, const GLfloat* v) {
    for (int k = 0; k < n; k++) {
        float m[16]; for (int i = 0; i < 16; i++) m[i] = tr ? v[16 * k + (i % 4) * 4 + i / 4] : v[16 * k + i];
        vk_uniform(vt_prog.get(vc->s.prog), l + k, m, 64, 1, false);
    }
}
static void __stdcall v_glProgramUniform1i(GLuint p, GLint l, GLint a) { vk_uniform(vt_prog.get(p), l, &a, 4, 1, true); }
static void __stdcall v_glProgramUniform1f(GLuint p, GLint l, GLfloat a) { vk_uniform(vt_prog.get(p), l, &a, 4, 1, false); }

static void __stdcall v_glTransformFeedbackVaryings(GLuint i, GLsizei n, const GLchar* const* s, GLenum) { VkProg* p = vt_prog.get(i); if (p) { p->cap.clear(); for (int k = 0; k < n; k++) p->cap.push_back(s[k]); } }
static void vk_uniform_get(GLuint i, GLint l, void* o, bool integer) {
    VkProg* p = vt_prog.get(i); if (!p || l < 0 || (size_t)l >= p->loc.size()) return;
    int u = p->loc[l].first, e = p->loc[l].second;
    if (u < 0) { if (integer) *(GLint*)o = p->unit[p->r.samplers[-1 - u].first + e]; return; }
    const SpvUniform& q = p->r.uniforms[u];
    int n = q.type == GL_FLOAT || q.type == 0x1404 || q.type == 0x8B56 ? 1 : q.type == 0x8B50 ? 2 : q.type == 0x8B51 ? 3 : 4;
    memcpy(o, p->block.data() + q.offset + (size_t)e * q.stride, (size_t)n * 4);
}
static void __stdcall v_glGetUniformfv(GLuint p, GLint l, GLfloat* o) { vk_uniform_get(p, l, o, false); }
static void __stdcall v_glGetUniformiv(GLuint p, GLint l, GLint* o) { vk_uniform_get(p, l, o, true); }

// ---- GPU times
static void __stdcall v_glGenQueries(GLsizei n, GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) o[i] = vt_q.add(); }
static void vk_mark(GLuint id, int part) {
    VkQuery* q = vt_q.get(id); if (!q) return;
    if (!part || !q->span) q->left = 0;
    q->left++;
    VkCommandBuffer cmd = vk_cmd(); VkSlot* s = vc->cur;
    if (!s->qp) {
        VkQueryPoolCreateInfo i{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; i.queryType = VK_QUERY_TYPE_TIMESTAMP; i.queryCount = VK_MARKS;
        if (vkCreateQueryPool(vk_dev, &i, nullptr, &s->qp) != VK_SUCCESS) { s->qp = VK_NULL_HANDLE; return; }
        cmd = vk_xfer(); vkCmdResetQueryPool(cmd, s->qp, 0, VK_MARKS);
    }
    if (s->marks.size() >= VK_MARKS) return;
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s->qp, (uint32_t)s->marks.size());
    s->marks.push_back({id, part}); q->in = s;
}
static void __stdcall v_glQueryCounter(GLuint id, GLenum) { if (VkQuery* q = vt_q.get(id)) q->span = false; vk_mark(id, 0); }
static void __stdcall v_glBeginQuery(GLenum, GLuint id) { VkQuery* q = vt_q.get(id); if (!q) return; q->span = true; vc->query = id; vk_mark(id, 0); }
static void __stdcall v_glEndQuery(GLenum) { if (vc->query) vk_mark(vc->query, 1); vc->query = 0; }
static bool vk_query_done(VkQuery* q) {
    if (q->left && q->in && q->in->flying && vk_slot_done(q->in)) vk_marks_read(q->in);
    return !q->left;
}
static void __stdcall v_glGetQueryObjectiv(GLuint id, GLenum e, GLint* o) { VkQuery* q = vt_q.get(id); *o = !q ? 0 : e == 0x8867 ? vk_query_done(q) : (GLint)(q->span ? q->t[1] - q->t[0] : q->t[0]); }
static void __stdcall v_glGetQueryObjectui64v(GLuint id, GLenum, unsigned long long* o) { VkQuery* q = vt_q.get(id); if (!q) { *o = 0; return; } vk_query_done(q); *o = q->span ? (q->t[1] > q->t[0] ? q->t[1] - q->t[0] : 0) : q->t[0]; }

// ---- framebuffers
static void __stdcall v_glGenRenderbuffers(GLsizei n, GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) o[i] = vt_rb.add(); }
static void __stdcall v_glDeleteRenderbuffers(GLsizei n, const GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) { VkTex* t = vt_rb.take(o[i]); if (t) { vk_tex_drop(*t); vk_later([t] { delete t; }); } } }
static void __stdcall v_glBindRenderbuffer(GLenum, GLuint i) { vc->s.rb = i; }
static void vk_rb_make(int n, GLenum f, int w, int h) { VkTex* t = vt_rb.get(vc->s.rb); if (!t || w <= 0 || h <= 0) return; vk_tex_drop(*t); vk_tex_make(*t, vk_format((GLint)f), w, h, 1, n); t->made = 1; }
static void __stdcall v_glRenderbufferStorage(GLenum, GLenum f, GLsizei w, GLsizei h) { vk_rb_make(1, f, w, h); }
static void __stdcall v_glRenderbufferStorageMultisample(GLenum, GLsizei n, GLenum f, GLsizei w, GLsizei h) { vk_rb_make(vk_samples_for(n), f, w, h); }
static void __stdcall v_glGenFramebuffers(GLsizei n, GLuint* o) { std::lock_guard<std::recursive_mutex> g(vk_mx); for (int i = 0; i < n; i++) o[i] = vt_fbo.add(); }
static void vk_fbo_drop(VkFbo& f) { if (f.fb) { VkFramebuffer b = f.fb; vk_later([=] { vkDestroyFramebuffer(vk_dev, b, nullptr); }); f.fb = VK_NULL_HANDLE; } }
static void __stdcall v_glDeleteFramebuffers(GLsizei n, const GLuint* o) {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    for (int i = 0; i < n; i++) {
        if (!o[i]) continue;
        if (vc->pass && vc->pass_fbo == o[i]) vk_pass_end();
        if (vc->s.dfb == o[i]) vc->s.dfb = 0;
        if (vc->s.rfb == o[i]) vc->s.rfb = 0;
        VkFbo* f = vt_fbo.take(o[i]); if (f) { vk_fbo_drop(*f); delete f; }
    }
}
static void __stdcall v_glBindFramebuffer(GLenum t, GLuint i) { if (t != GL_READ_FRAMEBUFFER) vc->s.dfb = i; if (t != GL_DRAW_FRAMEBUFFER) vc->s.rfb = i; }
static GLuint vk_fb_id(GLuint i) { return i ? i : vc->view ? vc->view->fbo : 0; }
static VkFbo* vk_fb_of(GLenum t) { return vt_fbo.get(vk_fb_id(t == GL_READ_FRAMEBUFFER ? vc->s.rfb : vc->s.dfb)); }
static void vk_attach(GLenum t, GLenum at, GLuint i, bool rb) {
    VkFbo* f = vk_fb_of(t); if (!f) return;
    if (vc->pass) vk_pass_end();
    if (at == GL_COLOR_ATTACHMENT0) { f->col = i; f->col_rb = rb; } else { f->dep = i; f->dep_rb = rb; }
}
static void __stdcall v_glFramebufferTexture2D(GLenum t, GLenum at, GLenum, GLuint i, GLint) { vk_attach(t, at, i, false); }
static void __stdcall v_glFramebufferRenderbuffer(GLenum t, GLenum at, GLenum, GLuint i) { vk_attach(t, at, i, true); }
static VkTex* vk_col(const VkFbo& f) { VkTex* t = f.col_rb ? vt_rb.get(f.col) : vt_tex.get(f.col); return t && t->img ? t : nullptr; }
static VkTex* vk_dep(const VkFbo& f) { VkTex* t = f.dep_rb ? vt_rb.get(f.dep) : vt_tex.get(f.dep); return t && t->img ? t : nullptr; }
static GLenum __stdcall v_glCheckFramebufferStatus(GLenum t) {
    VkFbo* f = vk_fb_of(t); if (!f) return 0;
    VkTex *c = vk_col(*f), *d = vk_dep(*f);
    if ((!c && !d) || (f->col && !c) || (f->dep && !d) || (c && c->depth) || (d && !d->depth) || (c && d && c->samples != d->samples)) return 0x8CD6;
    return GL_FRAMEBUFFER_COMPLETE;
}
static VkRenderPass vk_pass_of(uint32_t k, VkFormat cf, int samples, bool dep) {
    std::lock_guard<std::recursive_mutex> g(vk_mx);
    VkRenderPass& r = vk_passes[k];
    if (r) return r;
    VkAttachmentDescription a[2]{}; int n = 0;
    VkAttachmentReference cr{0, VK_IMAGE_LAYOUT_GENERAL}, dr{0, VK_IMAGE_LAYOUT_GENERAL};
    for (int i = 0; i < 2; i++) {
        if (i == 0 ? cf == VK_FORMAT_UNDEFINED : !dep) continue;
        VkAttachmentDescription& d = a[n];
        d.format = i ? vk_depth_fmt : cf; d.samples = (VkSampleCountFlagBits)samples;
        d.loadOp = d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD; d.storeOp = d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        d.initialLayout = d.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
        (i ? dr : cr).attachment = n++;
    }
    VkSubpassDescription sp{}; sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    if (cf != VK_FORMAT_UNDEFINED) { sp.colorAttachmentCount = 1; sp.pColorAttachments = &cr; }
    if (dep) sp.pDepthStencilAttachment = &dr;
    VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; ri.attachmentCount = n; ri.pAttachments = a; ri.subpassCount = 1; ri.pSubpasses = &sp;
    vkCreateRenderPass(vk_dev, &ri, nullptr, &r);
    return r;
}
static VkRenderPass vk_pass_key(uint32_t k) { return vk_pass_of(k, k & 256 ? VK_FORMAT_R32_SFLOAT : (k & 3) == 1 ? VK_FORMAT_R8G8B8A8_UNORM : (k & 3) == 2 ? VK_FORMAT_R16G16B16A16_SFLOAT : (k & 3) == 3 ? VK_FORMAT_R8_UNORM : VK_FORMAT_UNDEFINED, (int)(k >> 3 & 31), (k & 4) != 0); }
static bool vk_pass_begin() {
    VCtx& c = *vc;
    GLuint id = vk_fb_id(c.s.dfb);
    if (c.pass && c.pass_fbo == id) return true;
    VkCount cn_(VP_PASS);
    VkFbo* f = vt_fbo.get(id); if (!f) return false;
    VkTex *co = vk_col(*f), *de = vk_dep(*f);
    if ((!co && !de) || (co && de && co->samples != de->samples)) return false;
    int samples = co ? co->samples : de->samples;
    uint32_t key = (co ? co->fmt == VK_FORMAT_R16G16B16A16_SFLOAT ? 2 : co->fmt == VK_FORMAT_R8_UNORM ? 3 : co->fmt == VK_FORMAT_R32_SFLOAT ? 257 : 1 : 0) | (de ? 4 : 0) | samples << 3;
    VkRenderPass rp = vk_pass_of(key, co ? co->fmt : VK_FORMAT_UNDEFINED, samples, de != nullptr);
    uint32_t gc = co ? co->gen : 0, gd = de ? de->gen : 0;
    if (!f->fb || f->gc != gc || f->gd != gd) {
        vk_fbo_drop(*f);
        VkImageView v[2]; int n = 0;
        if (co) v[n++] = co->att;
        if (de) v[n++] = de->att;
        f->w = co && de ? std::min(co->w, de->w) : co ? co->w : de->w; f->h = co && de ? std::min(co->h, de->h) : co ? co->h : de->h;
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass = rp; fi.attachmentCount = n; fi.pAttachments = v;
        fi.width = f->w; fi.height = f->h; fi.layers = 1;
        if (vkCreateFramebuffer(vk_dev, &fi, nullptr, &f->fb) != VK_SUCCESS) { f->fb = VK_NULL_HANDLE; return false; }
        f->gc = gc; f->gd = gd;
    }
    VkCommandBuffer cmd = vk_xfer();
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; bi.renderPass = rp; bi.framebuffer = f->fb; bi.renderArea.extent = {(uint32_t)f->w, (uint32_t)f->h};
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    c.pass = true; c.pass_fbo = id; c.fw = f->w; c.fh = f->h; c.dyn_ok = false;
    if (c.pass_key != key) { c.pass_key = key; c.key_ok = false; }
    return true;
}

// ---- drawing
static VkBlendFactor vk_bfac(GLenum f) {
    switch (f) {
    case GL_ZERO: return VK_BLEND_FACTOR_ZERO; case GL_ONE: return VK_BLEND_FACTOR_ONE;
    case GL_SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR; case GL_ONE_MINUS_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case GL_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA; case GL_ONE_MINUS_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return VK_BLEND_FACTOR_DST_ALPHA; case 0x0305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 0x0306: return VK_BLEND_FACTOR_DST_COLOR; case 0x0307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 0x0308: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case 0x8001: return VK_BLEND_FACTOR_CONSTANT_COLOR; case 0x8002: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case 0x8003: return VK_BLEND_FACTOR_CONSTANT_ALPHA; case 0x8004: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    case 0x88F9: return VK_BLEND_FACTOR_SRC1_COLOR; case 0x88FA: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;
    case 0x8589: return VK_BLEND_FACTOR_SRC1_ALPHA; case 0x88FB: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;   // second output of the shader
    }
    vk_unknown("factor de mezcla", f);
    return VK_BLEND_FACTOR_ONE;
}
static uint32_t vk_beq(GLenum e) { if (e != GL_FUNC_ADD && e != GL_FUNC_SUBTRACT && e != GL_FUNC_REVERSE_SUBTRACT && e != GL_MIN && e != GL_MAX) vk_unknown("operacion de mezcla", e); return e == GL_FUNC_SUBTRACT ? VK_BLEND_OP_SUBTRACT : e == GL_FUNC_REVERSE_SUBTRACT ? VK_BLEND_OP_REVERSE_SUBTRACT : e == GL_MIN ? VK_BLEND_OP_MIN : e == GL_MAX ? VK_BLEND_OP_MAX : VK_BLEND_OP_ADD; }
static uint32_t vk_cmp(GLenum f) { return f >= GL_NEVER && f <= GL_ALWAYS ? f - GL_NEVER : (uint32_t)VK_COMPARE_OP_ALWAYS; }
static uint32_t vk_sop(GLenum o) {
    switch (o) {
    case 0: return VK_STENCIL_OP_ZERO; case 0x1E01: return VK_STENCIL_OP_REPLACE; case 0x1E02: return VK_STENCIL_OP_INCREMENT_AND_CLAMP; case 0x1E03: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case 0x150A: return VK_STENCIL_OP_INVERT; case 0x8507: return VK_STENCIL_OP_INCREMENT_AND_WRAP; case 0x8508: return VK_STENCIL_OP_DECREMENT_AND_WRAP; case GL_KEEP: return VK_STENCIL_OP_KEEP;
    }
    vk_unknown("operacion de plantilla", o);
    return VK_STENCIL_OP_KEEP;
}
static VkFormat vk_vfmt(const VkAttr& a) {
    if (a.type == GL_FLOAT) return a.n == 1 ? VK_FORMAT_R32_SFLOAT : a.n == 2 ? VK_FORMAT_R32G32_SFLOAT : a.n == 3 ? VK_FORMAT_R32G32B32_SFLOAT : VK_FORMAT_R32G32B32A32_SFLOAT;
    if (a.type == GL_BYTE) return a.norm ? VK_FORMAT_R8G8B8A8_SNORM : VK_FORMAT_R8G8B8A8_SSCALED;
    return a.norm ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_USCALED;
}
static VkPipeline vk_pipe_make(const VkPipeKey& k, const VkProg& p) {
    const VkRenderPass rp = vk_pass_key(k.pass);
    VkPipelineShaderStageCreateInfo st[2]{};
    for (int i = 0; i < 2; i++) { st[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; st[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT; st[i].module = i ? p.fs : p.vs; st[i].pName = "main"; }
    VkVertexInputBindingDescription vb[17]; VkVertexInputAttributeDescription va[16];
    for (uint32_t i = 0; i < k.nb; i++) vb[i] = {i, k.bind[i], VK_VERTEX_INPUT_RATE_VERTEX};
    for (uint32_t i = 0; i < k.na; i++) va[i] = {k.attr[i] & 15, (k.attr[i] >> 4) & 31, (VkFormat)((k.attr[i] >> 9) & 255), k.attr[i] >> 17};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}; vi.vertexBindingDescriptionCount = k.nb; vi.pVertexBindingDescriptions = vb; vi.vertexAttributeDescriptionCount = k.na; vi.pVertexAttributeDescriptions = va;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vs.viewportCount = vs.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth = 1.0f; rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = (k.state >> 1) & 3; rs.frontFace = k.state & 8 ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE; rs.depthClampEnable = (k.state >> 4) & 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = (VkSampleCountFlagBits)(k.pass >> 3 & 31);
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = (k.state >> 5) & 1; ds.depthWriteEnable = (k.state >> 6) & 1; ds.depthCompareOp = (VkCompareOp)((k.state >> 7) & 7); ds.stencilTestEnable = (k.state >> 10) & 1;
    ds.front.compareOp = (VkCompareOp)(k.sten[0] & 7); ds.front.failOp = (VkStencilOp)(k.sten[0] >> 3 & 7); ds.front.depthFailOp = (VkStencilOp)(k.sten[0] >> 6 & 7); ds.front.passOp = (VkStencilOp)(k.sten[0] >> 9 & 7); ds.back = ds.front;
    VkPipelineColorBlendAttachmentState ba{}; ba.blendEnable = (k.state >> 11) & 1; ba.colorWriteMask = (k.state >> 12) & 15;
    ba.srcColorBlendFactor = (VkBlendFactor)(k.blend & 31); ba.dstColorBlendFactor = (VkBlendFactor)(k.blend >> 5 & 31); ba.srcAlphaBlendFactor = (VkBlendFactor)(k.blend >> 10 & 31); ba.dstAlphaBlendFactor = (VkBlendFactor)(k.blend >> 15 & 31);
    ba.colorBlendOp = ba.alphaBlendOp = (VkBlendOp)(k.blend >> 20 & 7);
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = k.pass & 3 ? 1 : 0; cb.pAttachments = &ba;
    static const VkDynamicState dy[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    VkPipelineDynamicStateCreateInfo di{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; di.dynamicStateCount = 6; di.pDynamicStates = dy;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vi; pi.pInputAssemblyState = &ia; pi.pViewportState = &vs; pi.pRasterizationState = &rs; pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds; pi.pColorBlendState = &cb; pi.pDynamicState = &di; pi.layout = p.pl; pi.renderPass = rp;
    VkPipeline r = VK_NULL_HANDLE;
    VkResult e = vkCreateGraphicsPipelines(vk_dev, vk_pcache, 1, &pi, nullptr, &r);
    if (e != VK_SUCCESS) printf("vk: no se pudo crear el estado de dibujo (%d)\n", (int)e);
    return r;
}

// ---- draw states seen in earlier sessions, prepared by helper threads as soon as their program exists (the driver needs 20 to 200 ms for each)
struct VkSeen { uint64_t h; VkPipeKey k; };
struct VkWarm {
    std::mutex mx; std::condition_variable cv; std::deque<std::pair<GLuint, VkPipeKey>> q; bool save = false; int run = 0;
    std::vector<VkSeen> seen; std::unordered_multimap<uint64_t, uint32_t> by; std::condition_variable_any idle;
};
static VkWarm& vk_warm = *new VkWarm;   // never destroyed: the threads may outlive the statics at exit
static std::atomic<bool> vk_warm_dirty{false}; static std::atomic<int> vk_warm_done{0}; static long vk_warm_us = 0; static int vk_warm_late = 0;
static const uint32_t VK_SEEN_MAGIC = 0x31534B56u, VK_BLOB_MAGIC = 0x31434B56u;
static uint64_t vk_fnv(const void* d, size_t n, uint64_t h = 1469598103934665603ull) { const uint8_t* p = (const uint8_t*)d; for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull; return h; }
static std::string vk_warm_file(const char* n) { const char* e = getenv("TTT_VK_CACHE"); return e && *e ? std::string(e) + "/" + n : n; }
static bool vk_file_read(const std::string& f, uint32_t magic, std::vector<uint8_t>& o) {
    FILE* q = fopen(f.c_str(), "rb"); if (!q) return false;
    uint32_t hd[4]; bool ok = fread(hd, 4, 4, q) == 4 && hd[0] == magic && hd[1] && hd[1] < (256u << 20);
    if (ok) { o.resize(hd[1]); ok = fread(o.data(), 1, o.size(), q) == o.size(); uint64_t h = vk_fnv(o.data(), o.size()); ok = ok && !memcmp(&h, hd + 2, 8); }
    fclose(q); return ok;
}
static void vk_file_write(const std::string& f, uint32_t magic, const void* d, size_t n) {
    std::string tmp = f + ".tmp"; FILE* q = fopen(tmp.c_str(), "wb"); if (!q) return;
    uint32_t hd[4] = {magic, (uint32_t)n, 0, 0}; uint64_t h = vk_fnv(d, n); memcpy(hd + 2, &h, 8);
    bool ok = fwrite(hd, 4, 4, q) == 4 && fwrite(d, 1, n, q) == n; ok = !fclose(q) && ok;
    if (ok) MoveFileExA(tmp.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING); else remove(tmp.c_str());
}
static void vk_warm_new(uint64_t h, VkPipeKey k) {   // under vk_mx
    k.prog = 0;
    std::lock_guard<std::mutex> g(vk_warm.mx);
    auto e = vk_warm.by.equal_range(h);
    for (auto i = e.first; i != e.second; ++i) if (vk_warm.seen[i->second].k == k) return;
    if (vk_warm.seen.size() >= 4096) return;
    vk_warm.by.emplace(h, (uint32_t)vk_warm.seen.size()); vk_warm.seen.push_back({h, k}); vk_warm_dirty = true;
}
static void vk_warm_save() {
    std::vector<VkSeen> s; { std::lock_guard<std::mutex> g(vk_warm.mx); s = vk_warm.seen; }
    if (!s.empty()) vk_file_write(vk_warm_file("vk_estados.bin"), VK_SEEN_MAGIC, s.data(), s.size() * sizeof(VkSeen));
    size_t n = 0; std::vector<uint8_t> d;
    if (vkGetPipelineCacheData(vk_dev, vk_pcache, &n, nullptr) == VK_SUCCESS && n) { d.resize(n); if (vkGetPipelineCacheData(vk_dev, vk_pcache, &n, d.data()) == VK_SUCCESS && n) vk_file_write(vk_warm_file("vk_cache.bin"), VK_BLOB_MAGIC, d.data(), n); }
    printf("vk: guardados %zu estados de dibujo y %zu KB del controlador\n", s.size(), n / 1024);
}
static void vk_warm_thread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        std::pair<GLuint, VkPipeKey> j; bool save = false;
        {
            std::unique_lock<std::mutex> l(vk_warm.mx);
            vk_warm.cv.wait(l, [] { return vk_warm.save || !vk_warm.q.empty(); });
            if (vk_warm.q.empty()) { save = true; vk_warm.save = false; } else { j = vk_warm.q.front(); vk_warm.q.pop_front(); vk_warm.run++; }
        }
        if (save) { vk_warm_save(); continue; }
        VkProg* p = nullptr;
        { std::lock_guard<std::recursive_mutex> g(vk_mx); p = vt_prog.get(j.first); if (p && (!p->ok || vk_pipes.count(j.second))) p = nullptr; if (p) p->busy++; }
        if (p) {
            VkPipeline r = vk_pipe_make(j.second, *p);
            { std::lock_guard<std::recursive_mutex> g(vk_mx); VkPipeline& q = vk_pipes[j.second]; if (!q) q = r; else if (r) vkDestroyPipeline(vk_dev, r, nullptr); p->busy--; vk_warm_done++; }
            vk_warm.idle.notify_all();
        }
        bool last; { std::lock_guard<std::mutex> l(vk_warm.mx); last = --vk_warm.run == 0 && vk_warm.q.empty(); }
        if (last && vk_warm_done) { printf("vk: %d estados de dibujo listos por adelantado\n", vk_warm_done.load()); fflush(stdout); }
    }
}
static void vk_warm_prog(GLuint i, uint64_t h) {   // a program was linked: its known states go to the helpers
    int n = 0;
    {
        std::lock_guard<std::mutex> g(vk_warm.mx);
        auto e = vk_warm.by.equal_range(h);
        for (auto q = e.first; q != e.second; ++q) { VkPipeKey k = vk_warm.seen[q->second].k; k.prog = i; vk_warm.q.push_back({i, k}); n++; }
    }
    if (n) vk_warm.cv.notify_all();
}
static void vk_warm_wait(GLuint i, VkProg* p) {   // under vk_mx: before a program goes away
    { std::lock_guard<std::mutex> g(vk_warm.mx); for (auto q = vk_warm.q.begin(); q != vk_warm.q.end();) if (q->first == i) q = vk_warm.q.erase(q); else ++q; }
    vk_warm.idle.wait(vk_mx, [p] { return p->busy == 0; });
}
#include "vk_states.h"
static void vk_warm_open() {
    std::vector<uint8_t> d;
    if (vk_file_read(vk_warm_file("vk_cache.bin"), VK_BLOB_MAGIC, d)) {   // the driver rejects data of another card or version by itself
        VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}; ci.initialDataSize = d.size(); ci.pInitialData = d.data();
        VkPipelineCache c; if (vkCreatePipelineCache(vk_dev, &ci, nullptr, &c) == VK_SUCCESS) { vkDestroyPipelineCache(vk_dev, vk_pcache, nullptr); vk_pcache = c; }
    }
    auto add = [](const uint8_t* q, size_t n) {
        for (size_t i = 0; i + sizeof(VkSeen) <= n; i += sizeof(VkSeen)) {
            VkSeen s; memcpy(&s, q + i, sizeof s); uint32_t m = s.k.pass >> 3 & 31;
            if (s.k.prog || s.k.nb > 17 || s.k.na > 16 || !(s.k.pass & 7) || (m != 1 && !(m & vk_samples)) || (m & (m - 1)) || ((s.k.state & 16) && !vk_clamp)) continue;
            auto e = vk_warm.by.equal_range(s.h); bool dup = false;
            for (auto j = e.first; j != e.second; ++j) dup |= vk_warm.seen[j->second].k == s.k;
            if (!dup) { vk_warm.by.emplace(s.h, (uint32_t)vk_warm.seen.size()); vk_warm.seen.push_back(s); }
        }
    };
    static_assert(sizeof(VkSeen) == 176, "tools/vk_states.py");
    if (vk_file_read(vk_warm_file("vk_estados.bin"), VK_SEEN_MAGIC, d) && d.size() % sizeof(VkSeen) == 0) add(d.data(), d.size());
    size_t own = vk_warm.seen.size();
    add((const uint8_t*)VK_STATES, sizeof VK_STATES);
    printf("vk: %zu estados de dibujo conocidos de otras partidas, %zu de la lista del port\n", own, vk_warm.seen.size() - own);
    int n = std::max(1, std::min(4, (int)std::thread::hardware_concurrency() / 4));
    for (int i = 0; i < n; i++) std::thread(vk_warm_thread).detach();
}
static void vk_warm_tick() {   // per presented frame: a while after the last new state, everything goes to disk
    static int calm = 0; static int late = 0;
    if (vk_warm_late != late) { static int l = 0; if (l++ < 60) printf("vk: %d estados de dibujo creados al momento, %ld ms en total\n", vk_warm_late, vk_warm_us / 1000); late = vk_warm_late; }
    if (vk_warm_dirty.exchange(false)) { calm = 1; return; }
    if (calm && ++calm > 240) { calm = 0; { std::lock_guard<std::mutex> g(vk_warm.mx); vk_warm.save = true; } vk_warm.cv.notify_one(); }
}
static VkTex vk_none, vk_none_ms;
static bool vk_bind_set(const VkProg& p, VkCommandBuffer cmd, const VkBuf* out = nullptr) { VkCount cn_(VP_SET);
    VCtx& c = *vc; VkSlot* s = c.cur;
    if (p.r.block_binding >= 0 && (c.u_slot != s || c.u_prog != c.s.prog || c.u_gen != p.gen)) {
        VkRoom r = vk_room(p.block.size(), vk_ubo_align);
        memcpy(r.p, p.block.data(), p.block.size()); if (vp_on) vp_ub += p.block.size();
        c.u_slot = s; c.u_prog = c.s.prog; c.u_gen = p.gen; c.u_off = (uint32_t)r.off; c.u_buf = r.b;
    }
    const bool keep = !out && !p.bufs;
    const uint32_t xg = vk_xgen.load(std::memory_order_acquire);
    if (keep && c.set && c.last.slot == s && c.last.prog == c.s.prog && c.last.tgen == c.tgen && c.last.ugen == p.ugen && c.last.xgen == xg && c.last.ubuf == c.u_buf) {
        if (p.r.block_binding >= 0 && c.set_off != c.u_off) { vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pl, 0, 1, &c.set, 1, &c.u_off); c.set_off = c.u_off; }
        return true;
    }
    if (keep) {
        const uint32_t vg = vk_vgen.load(std::memory_order_acquire);
        if (c.vgen != vg || c.sets.size() > 2048) {
            if (!c.dp.empty()) { auto old = std::move(c.dp); c.dp.clear(); vk_later([old] { for (VkDescriptorPool q : old) vkDestroyDescriptorPool(vk_dev, q, nullptr); }); }
            c.sets.clear(); c.vgen = vg; vp_flush++;
        }
    }
    size_t n = p.unit.size();
    VkDescriptorImageInfo ii[48]; VkDescriptorBufferInfo bb[49]; if (n > 48) return false;
    uint64_t h = (uint64_t)(uintptr_t)p.sl * 0x9E3779B97F4A7C15ull ^ (p.r.block_binding >= 0 ? (uint64_t)(uintptr_t)c.u_buf : 0);
    if (out) h = (h ^ (uint64_t)(uintptr_t)out->cur.b) * 0x100000001B3ull;
    for (size_t i = 0, q = 0; i < n; i++) {
        int u = p.unit[i]; if (u < 0 || u > 47) u = 0;
        while ((int)i >= p.r.samplers[q].first + p.r.samplers[q].count) q++;
        if (p.r.samplers[q].buf) {
            VkTex* x = vt_tex.get(c.s.texb[u]); VkBuf* b = x ? vt_buf.get(x->tbuf) : nullptr;
            if (b && b->cur.b) b->used = true;
            bb[i] = {b && b->cur.b ? b->cur.b : vk_zero.b, 0, b && b->cur.b ? std::min<VkDeviceSize>(std::max<VkDeviceSize>(b->size, 16), vk_max_sbuf) : 256};
            h = (h ^ (uint64_t)(uintptr_t)bb[i].buffer) * 0x100000001B3ull; h ^= h >> 31; h = (h ^ bb[i].range) * 0x9E3779B97F4A7C15ull; h ^= h >> 29;
            continue;
        }
        bool ms = p.r.samplers[q].ms;
        VkTex* t = vt_tex.get(ms ? c.s.texms[u] : c.s.tex[u]);
        if (!t || !t->img || (t->samples > 1) != ms) t = ms ? &vk_none_ms : &vk_none;
        ii[i] = {vk_sampler(*t), vk_tex_view(*t), VK_IMAGE_LAYOUT_GENERAL};
        h = (h ^ t->vser) * 0x100000001B3ull; h ^= h >> 31;
        h = (h ^ (uint64_t)(uintptr_t)ii[i].sampler) * 0x9E3779B97F4A7C15ull; h ^= h >> 29;
    }
    VkDescriptorSet& d = keep ? c.sets[h] : s->sets[h];
    if (!d) {
        std::vector<VkDescriptorPool>& dp = keep ? c.dp : s->dp; size_t last = dp.empty() ? 0 : dp.size() - 1; size_t& dpi = keep ? last : s->dpi;
        for (;;) {
            if (dpi >= dp.size()) {
                VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 512}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1024}};
                VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; pi.maxSets = 512; pi.poolSizeCount = 3; pi.pPoolSizes = ps;
                VkDescriptorPool q; if (vkCreateDescriptorPool(vk_dev, &pi, nullptr, &q) != VK_SUCCESS) return false;
                dp.push_back(q);
            }
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; ai.descriptorPool = dp[dpi]; ai.descriptorSetCount = 1; ai.pSetLayouts = &p.sl;
            if (vkAllocateDescriptorSets(vk_dev, &ai, &d) == VK_SUCCESS) break;
            d = VK_NULL_HANDLE; dpi++;
        }
        VkWriteDescriptorSet w[50]; uint32_t k = 0;
        VkDescriptorBufferInfo bi{c.u_buf, 0, p.block.size()};
        if (p.r.block_binding >= 0) { w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[k].dstSet = d; w[k].dstBinding = p.r.block_binding; w[k].descriptorCount = 1; w[k].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w[k++].pBufferInfo = &bi; }
        for (size_t i = 0; i < p.r.samplers.size(); i++) { w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[k].dstSet = d; w[k].dstBinding = p.r.samplers[i].binding; w[k].descriptorCount = (uint32_t)p.r.samplers[i].count; w[k].descriptorType = p.r.samplers[i].buf ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[k].pBufferInfo = &bb[p.r.samplers[i].first]; w[k++].pImageInfo = &ii[p.r.samplers[i].first]; }
        if (out) { bb[48] = {out->cur.b, 0, std::min<VkDeviceSize>(out->size, vk_max_sbuf)}; w[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[k].dstSet = d; w[k].dstBinding = SPV_OUT_BINDING; w[k].descriptorCount = 1; w[k].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[k++].pBufferInfo = &bb[48]; }
        vkUpdateDescriptorSets(vk_dev, k, w, 0, nullptr); vp_sets++;
    }
    if (out) { vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.pl, 0, 1, &d, p.r.block_binding >= 0 ? 1 : 0, &c.u_off); return true; }
    if (c.set != d || c.set_pl != p.pl || (p.r.block_binding >= 0 && c.set_off != c.u_off)) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pl, 0, 1, &d, p.r.block_binding >= 0 ? 1 : 0, &c.u_off);
        c.set = d; c.set_pl = p.pl; c.set_off = c.u_off;
    }
    c.last = {keep ? s : nullptr, c.s.prog, c.tgen, p.ugen, xg, c.u_buf};
    return true;
}
static bool vk_ready(bool indexed) { VkCount cn_(VP_DRAW);
    VCtx& c = *vc; const VkState& s = c.s;
    VkProg* p = vt_prog.get(s.prog); VkVao* v = vt_vao.get(s.vao);
    if (!p || !p->ok || !v || s.discard || s.vp[2] <= 0 || s.vp[3] <= 0) return false;
    if (!vk_pass_begin()) return false;
    VkRect2D rc{{0, 0}, {(uint32_t)c.fw, (uint32_t)c.fh}};
    if (s.scissor) {
        int x0 = std::max(0, s.sc[0]), y0 = std::max(0, s.sc[1]), x1 = std::min(c.fw, s.sc[0] + s.sc[2]), y1 = std::min(c.fh, s.sc[1] + s.sc[3]);
        if (x1 <= x0 || y1 <= y0) return false;
        rc = {{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
    }
    VkPipeKey k;
    k.prog = s.prog; k.pass = c.pass_key;
    bool sten = s.stencil && (c.pass_key & 4), dep = s.depth && (c.pass_key & 4);
    k.state = (s.cull ? (s.cf == GL_FRONT ? 1u : s.cf == 0x0408 ? 3u : 2u) : 0u) << 1 | (s.ff == GL_CCW ? 0u : 8u) | (s.clamp && vk_clamp ? 16u : 0u) |
              (dep ? 32u | (s.dm ? 64u : 0u) | vk_cmp(s.df) << 7 : 0u) | (sten ? 1024u : 0u) | (s.blend ? 2048u : 0u) |
              ((uint32_t)s.cm[0] | (uint32_t)s.cm[1] << 1 | (uint32_t)s.cm[2] << 2 | (uint32_t)s.cm[3] << 3) << 12;
    if (s.blend) k.blend = (uint32_t)vk_bfac(s.bf[0]) | (uint32_t)vk_bfac(s.bf[1]) << 5 | (uint32_t)vk_bfac(s.bf[2]) << 10 | (uint32_t)vk_bfac(s.bf[3]) << 15 | vk_beq(s.be) << 20;
    if (sten) k.sten[0] = vk_cmp(s.sf) | vk_sop(s.so[0]) << 3 | vk_sop(s.so[1]) << 6 | vk_sop(s.so[2]) << 9;
    VkBuffer bb[17]; VkDeviceSize bo[17]; GLuint bid[17];
    for (int l : p->r.inputs) {
        if (l >= 16) continue;
        const VkAttr& a = v->a[l]; VkBuf* b = a.on ? vt_buf.get(a.buf) : nullptr;
        bool ok = b && b->cur.b;
        uint32_t g = 0, st = ok ? (uint32_t)a.stride : 0; GLuint id = ok ? a.buf : 0;
        while (g < k.nb && !(bid[g] == id && k.bind[g] == st)) g++;
        if (g == k.nb) { k.bind[g] = st; bid[g] = id; bb[g] = ok ? b->cur.b : vk_zero.b; bo[g] = 0; k.nb++; if (ok) b->used = true; }
        k.attr[k.na++] = (uint32_t)l | g << 4 | (uint32_t)(ok ? vk_vfmt(a) : VK_FORMAT_R32G32B32A32_SFLOAT) << 9 | (ok ? a.off : 0) << 17;
    }
    VkCommandBuffer cmd = c.cur->cmd;
    if (!c.key_ok || !(k == c.key)) {
        VkPipeline q; VkCount t_(VP_PIPE);
        { std::lock_guard<std::recursive_mutex> g(vk_mx); VkPipeline& r = vk_pipes[k]; if (!r) { auto t0 = std::chrono::steady_clock::now(); r = vk_pipe_make(k, *p); vk_warm_new(p->hash, k); vk_warm_us += (long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count(); vk_warm_late++; } q = r; }
        if (!q) return false;
        if (q != c.pipe) { vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, q); c.pipe = q; }
        c.key = k; c.key_ok = true;
    }
    if (k.nb) vkCmdBindVertexBuffers(cmd, 0, k.nb, bb, bo);
    if (indexed) { VkBuf* i = vt_buf.get(v->ibo); if (!i || !i->cur.b) return false; i->used = true; vkCmdBindIndexBuffer(cmd, i->cur.b, 0, VK_INDEX_TYPE_UINT32); }
    VkViewport vp{(float)s.vp[0] + s.jt[0], (float)s.vp[1] + s.jt[1], (float)s.vp[2], (float)s.vp[3], 0.0f, 1.0f};
    if (!c.dyn_ok || memcmp(&vp, &c.vp, sizeof(vp))) { vkCmdSetViewport(cmd, 0, 1, &vp); c.vp = vp; }
    if (!c.dyn_ok || memcmp(&rc, &c.rc, sizeof(rc))) { vkCmdSetScissor(cmd, 0, 1, &rc); c.rc = rc; }
    if (!c.dyn_ok || memcmp(s.bc, c.bc, sizeof(s.bc))) { vkCmdSetBlendConstants(cmd, s.bc); memcpy(c.bc, s.bc, sizeof(s.bc)); }
    if (!c.dyn_ok || c.sm != s.smask) { vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, s.smask & 255); c.sm = s.smask; }
    if (!c.dyn_ok || c.sw != s.swm) { vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, s.swm & 255); c.sw = s.swm; }
    if (!c.dyn_ok || c.sr != (uint32_t)s.sref) { vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, (uint32_t)s.sref & 255); c.sr = (uint32_t)s.sref; }
    c.dyn_ok = true;
    return vk_bind_set(*p, cmd);
}
static void vk_capture(GLint first, GLsizei n) {
    const VkState& s = vc->s; VkProg* p = vt_prog.get(s.prog); VkBuf* b = vt_buf.get(s.fbuf);
    if (!p || !p->cs || !b || !b->cur.b || (VkDeviceSize)s.foff + (VkDeviceSize)n * p->r.cs_words * 4 > b->size) return;
    VkCommandBuffer cmd = vk_xfer();
    if (!vk_bind_set(*p, cmd, b)) return;
    int pc[3] = {first, n, (int)(s.foff / 4)};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p->cs);
    vkCmdPushConstants(cmd, p->pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 12, pc);
    vkCmdDispatch(cmd, (uint32_t)(n + 63) / 64, 1, 1);
    b->used = true; vc->wrote = true;
}
static void __stdcall v_glBeginTransformFeedback(GLenum) { vc->s.fon = true; }
static void __stdcall v_glEndTransformFeedback() { vc->s.fon = false; }
static bool vk_mode(GLenum m) { if (m == GL_TRIANGLES) return true; static int n = 0; if (n++ < 5) printf("vk: tipo de dibujo 0x%X sin soporte\n", m); return false; }
static void __stdcall v_glDrawArrays(GLenum m, GLint f, GLsizei n) { if (n > 0 && vc->s.fon) { vk_capture(f, n); return; } if (n > 0 && vk_mode(m) && vk_ready(false)) vkCmdDraw(vc->cur->cmd, (uint32_t)n, 1, (uint32_t)f, 0); }
static void __stdcall v_glDrawElements(GLenum m, GLsizei n, GLenum t, const void* o) { if (n > 0 && t == GL_UNSIGNED_INT && vk_mode(m) && vk_ready(true)) vkCmdDrawIndexed(vc->cur->cmd, (uint32_t)n, 1, (uint32_t)((size_t)o / 4), 0, 0); }

static GLuint vk_clr_prog = 0, vk_clr_vao = 0; static GLint vk_clr_c = -1, vk_clr_z = -1;
static void vk_clear_quad(bool col, bool sten) {
    VkState was = vc->s; VkState& s = vc->s;
    s.vp[0] = s.vp[1] = 0; s.vp[2] = vc->fw; s.vp[3] = vc->fh;
    s.blend = s.cull = s.clamp = s.depth = false; s.dm = false;
    if (!col) s.cm[0] = s.cm[1] = s.cm[2] = s.cm[3] = false;
    s.stencil = sten; s.sf = GL_ALWAYS; s.sref = s.cs; s.smask = 255; s.so[0] = s.so[1] = s.so[2] = 0x1E01;
    s.prog = vk_clr_prog; s.vao = vk_clr_vao;
    v_glUniform4f(vk_clr_c, s.cc[0], s.cc[1], s.cc[2], s.cc[3]);
    v_glDrawArrays(GL_TRIANGLES, 0, 3);
    vc->s = was;
}
static void __stdcall v_glClear(GLbitfield m) {
    if (!vk_pass_begin()) return;
    VCtx& c = *vc; const VkState& s = c.s;
    VkClearRect r{{{0, 0}, {(uint32_t)c.fw, (uint32_t)c.fh}}, 0, 1};
    if (s.scissor) {
        int x0 = std::max(0, s.sc[0]), y0 = std::max(0, s.sc[1]), x1 = std::min(c.fw, s.sc[0] + s.sc[2]), y1 = std::min(c.fh, s.sc[1] + s.sc[3]);
        if (x1 <= x0 || y1 <= y0) return;
        r.rect = {{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
    }
    int cn = s.cm[0] + s.cm[1] + s.cm[2] + s.cm[3];
    bool col = (m & GL_COLOR_BUFFER_BIT) && (c.pass_key & 3) && cn, dep = (m & GL_DEPTH_BUFFER_BIT) && (c.pass_key & 4) && s.dm, st = (m & GL_STENCIL_BUFFER_BIT) && (c.pass_key & 4) && (s.swm & 255);
    VkClearAttachment a[2]{}; int n = 0;
    if (col && cn == 4) { a[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; memcpy(a[n].clearValue.color.float32, s.cc, 16); n++; }
    if (dep || (st && (s.swm & 255) == 255)) {
        a[n].aspectMask = (dep ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | (st && (s.swm & 255) == 255 ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
        a[n].clearValue.depthStencil = {std::max(0.0f, std::min(1.0f, s.cd)), (uint32_t)s.cs & 255}; n++;
    }
    if (n) vkCmdClearAttachments(c.cur->cmd, n, a, 1, &r);
    bool qc = col && cn != 4, qs = st && (s.swm & 255) != 255;
    if (qc || qs) vk_clear_quad(qc, qs);
}

// ---- plain state
static void __stdcall v_glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { float v[4] = {r, g, b, a}; memcpy(vc->s.cc, v, 16); }
static void __stdcall v_glClearDepth(double d) { vc->s.cd = (float)d; }
static void __stdcall v_glClearStencil(GLint s) { vc->s.cs = s; }
static void __stdcall v_glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { int v[4] = {x, y, w, h}; memcpy(vc->s.vp, v, 16); }
static void __stdcall v_glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { int v[4] = {x, y, w, h}; memcpy(vc->s.sc, v, 16); }
static bool* vk_cap(GLenum c) {
    VkState& s = vc->s;
    switch (c) {
    case GL_SCISSOR_TEST: return &s.scissor; case GL_DEPTH_TEST: return &s.depth; case GL_BLEND: return &s.blend; case GL_STENCIL_TEST: return &s.stencil;
    case GL_CULL_FACE: return &s.cull; case 0x864F: return &s.clamp; case 0x8C89: return &s.discard;
    }
    if (c != 0x809D && c != 0x0BD0) vk_unknown("opcion", c);   // antialiasing and dither: always as OpenGL has them
    return nullptr;
}
static void __stdcall v_glEnable(GLenum c) { bool* b = vk_cap(c); if (b) *b = true; }
static void __stdcall v_glDisable(GLenum c) { bool* b = vk_cap(c); if (b) *b = false; }
static GLboolean __stdcall v_glIsEnabled(GLenum c) { bool* b = vk_cap(c); return b && *b; }
static void __stdcall v_glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { GLenum v[4] = {a, b, c, d}; memcpy(vc->s.bf, v, 16); }
static void __stdcall v_glBlendFunc(GLenum a, GLenum b) { v_glBlendFuncSeparate(a, b, a, b); }
static void __stdcall v_glBlendEquation(GLenum e) { vc->s.be = e; }
static void __stdcall v_glBlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { float v[4] = {r, g, b, a}; memcpy(vc->s.bc, v, 16); }
static void __stdcall v_glDepthFunc(GLenum f) { vc->s.df = f; }
static void __stdcall v_glDepthMask(GLboolean m) { vc->s.dm = m != 0; }
static void __stdcall v_glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { bool v[4] = {r != 0, g != 0, b != 0, a != 0}; memcpy(vc->s.cm, v, 4); }
static void __stdcall v_glCullFace(GLenum f) { vc->s.cf = f; }
static void __stdcall v_glFrontFace(GLenum f) { vc->s.ff = f; }
static void __stdcall v_glStencilFunc(GLenum f, GLint r, GLuint m) { vc->s.sf = f; vc->s.sref = r; vc->s.smask = m; }
static void __stdcall v_glStencilOp(GLenum a, GLenum b, GLenum c) { vc->s.so[0] = a; vc->s.so[1] = b; vc->s.so[2] = c; }
static void __stdcall v_glStencilMask(GLuint m) { vc->s.swm = m; }
static void __stdcall v_glDrawBuffer(GLenum) {}
static void __stdcall v_glReadBuffer(GLenum) {}
static GLenum __stdcall v_glGetError() { return 0; }
static const GLubyte* __stdcall v_glGetString(GLenum n) { return (const GLubyte*)(n == GL_VENDOR ? vk_vendor.c_str() : n == GL_RENDERER ? vk_name.c_str() : n == GL_VERSION ? vk_version.c_str() : ""); }
static void __stdcall v_glGetIntegerv(GLenum p, GLint* o) {
    const VkState& s = vc->s;
    switch (p) {
    case GL_VIEWPORT: memcpy(o, s.vp, 16); return;
    case 0x0C10: memcpy(o, s.sc, 16); return;
    case GL_CURRENT_PROGRAM: *o = (GLint)s.prog; return;
    case GL_VERTEX_ARRAY_BINDING: *o = (GLint)s.vao; return;
    case GL_ACTIVE_TEXTURE: *o = GL_TEXTURE0 + s.at; return;
    case 0x8069: *o = (GLint)s.tex[s.at]; return;
    case 0x8894: *o = (GLint)s.abuf; return;
    case 0x8CA6: *o = (GLint)s.dfb; return;
    case 0x8CAA: *o = (GLint)s.rfb; return;
    case GL_DEPTH_FUNC: *o = (GLint)s.df; return;
    case GL_STENCIL_WRITEMASK: *o = (GLint)s.swm; return;
    case 0x80C9: *o = (GLint)s.bf[0]; return;
    case 0x80C8: *o = (GLint)s.bf[1]; return;
    case 0x80CB: *o = (GLint)s.bf[2]; return;
    case 0x80CA: *o = (GLint)s.bf[3]; return;
    case 0x8009: case 0x883D: *o = (GLint)s.be; return;
    case 0x8872: *o = 32; return;
    case 0x8C2B: *o = (GLint)std::min<uint32_t>(vk_max_sbuf / 16, 1u << 27); return;
    case 0x0D33: *o = vk_max_tex; return;
    case 0x8D57: *o = vk_samples & 8 ? 8 : vk_samples & 4 ? 4 : vk_samples & 2 ? 2 : 1; return;
    }
    vk_unknown("consulta", p);
    *o = 0;
}
static void __stdcall v_glGetFloatv(GLenum p, GLfloat* o) {
    if (p == 0x84FF) { *o = vk_max_aniso; return; }
    if (p == 0x0B73) { *o = vc->s.cd; return; }
    if (p == 0x0C22) { memcpy(o, vc->s.cc, 16); return; }
    *o = 0.0f;
}
static void __stdcall v_glGetBooleanv(GLenum p, GLboolean* o) {
    if (p == GL_COLOR_WRITEMASK) for (int i = 0; i < 4; i++) o[i] = vc->s.cm[i]; else if (p == GL_DEPTH_WRITEMASK) *o = vc->s.dm; else *o = 0;
}

// ---- copies, reads and order
static void __stdcall v_glFlush() { vk_submit(); }
static void __stdcall v_glFinish() { vk_submit_wait(); }
static GLsync __stdcall v_glFenceSync(GLenum, GLbitfield) { vk_submit(); return (GLsync)(uintptr_t)1; }
static void __stdcall v_glWaitSync(GLsync, GLbitfield, GLuint64) {}
static GLenum __stdcall v_glClientWaitSync(GLsync, GLbitfield, GLuint64) { return 0x911A; }
static void __stdcall v_glDeleteSync(GLsync) {}

static void __stdcall v_glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, void* out) {
    VkFbo* f = vk_fb_of(GL_READ_FRAMEBUFFER);
    bool z = fmt == GL_DEPTH_COMPONENT; int n = z ? 1 : 4, ob = type == GL_FLOAT ? 4 : 1;
    size_t row = ((size_t)w * n * ob + vc->s.pa - 1) / vc->s.pa * vc->s.pa;
    if (w <= 0 || h <= 0 || !out) return;
    memset(out, 0, row * h);
    VkTex* t = f ? z ? vk_dep(*f) : vk_col(*f) : nullptr;
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = t ? std::min(t->w, x + w) : 0, y1 = t ? std::min(t->h, y + h) : 0;
    if (!t || t->samples > 1 || x1 <= x0 || y1 <= y0) return;
    int rw = x1 - x0, rh = y1 - y0, bpp = z ? 4 : vk_px(t->fmt);
    const size_t br = ((size_t)rw * bpp + vk_row_align - 1) / vk_row_align * vk_row_align;
    VkBufMem b; vk_buffer_make((VkDeviceSize)br * rh, VK_BUFFER_USAGE_TRANSFER_DST_BIT, false, &b.b, &b.mem, &b.map);
    if (!b.map) return;
    VkCommandBuffer cmd = vk_xfer();
    VkBufferImageCopy k{}; k.bufferRowLength = (uint32_t)(br / bpp); k.imageSubresource = {z ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; k.imageOffset = {x0, y0, 0}; k.imageExtent = {(uint32_t)rw, (uint32_t)rh, 1};
    vkCmdCopyImageToBuffer(cmd, t->img, VK_IMAGE_LAYOUT_GENERAL, b.b, 1, &k);
    vk_barrier(cmd);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER}; mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    vk_submit_wait();
    vmaInvalidateAllocation(vk_vma, b.mem, 0, VK_WHOLE_SIZE);
    for (int j = 0; j < rh; j++) for (int i = 0; i < rw; i++) {
        const uint8_t* a = b.map + (size_t)j * br + (size_t)i * bpp; uint8_t* o = (uint8_t*)out + row * (j + y0 - y) + (size_t)(i + x0 - x) * n * ob;
        float v[4] = {0, 0, 0, 1};
        if (!z && t->fmt == VK_FORMAT_R8G8B8A8_UNORM && ob == 1) { memcpy(o, a, 4); if (fmt == GL_BGRA) std::swap(o[0], o[2]); continue; }
        if (z) { if (vk_depth_fmt == VK_FORMAT_D24_UNORM_S8_UINT) { uint32_t q; memcpy(&q, a, 4); v[0] = (float)((q & 0xFFFFFF) / 16777215.0); } else memcpy(v, a, 4); }
        else if (t->fmt == VK_FORMAT_R16G16B16A16_SFLOAT) { uint16_t q[4]; memcpy(q, a, 8); for (int e = 0; e < 4; e++) v[e] = vk_unhalf(q[e]); }
        else if (t->fmt == VK_FORMAT_R32_SFLOAT) memcpy(v, a, 4);
        else for (int e = 0; e < bpp; e++) v[e] = a[e] / 255.0f;
        for (int e = 0; e < n; e++) if (ob == 4) memcpy(o + 4 * e, &v[e], 4); else o[e] = (uint8_t)(std::max(0.0f, std::min(1.0f, v[e])) * 255.0f + 0.5f);
    }
    vmaDestroyBuffer(vk_vma, b.b, b.mem);
}
// antialiased depth and stencil to a plain target: sample 0, as the drivers do in OpenGL
#ifdef TTT_DX12
static bool vk_depth_resolve(VkTex& a, VkTex& b, int x, int y, int w, int h) {
    int x1 = std::min({x + w, a.w, b.w}), y1 = std::min({y + h, a.h, b.h}); x = std::max(0, x); y = std::max(0, y);
    if (x1 > x && y1 > y) { dx_depth_draw(*dx(vk_xfer()), dx(a.img), dx(b.img), x, y, x, y, x1 - x, y1 - y, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT); vc->wrote = true; }
    return true;
}
#else
static bool vk_depth_resolve(VkTex& a, VkTex& b, int x, int y, int w, int h) {
    if (!vk_pass2) return false;
    static VkRenderPass rp[4] = {}; int ri = a.samples >= 8 ? 3 : a.samples >= 4 ? 2 : 1;
    {
        std::lock_guard<std::recursive_mutex> g(vk_mx);
        if (!rp[ri]) {
            VkAttachmentDescription2KHR d[2]; VkAttachmentReference2KHR r[2];
            for (int i = 0; i < 2; i++) {
                d[i] = {VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2_KHR}; d[i].format = vk_depth_fmt; d[i].samples = i ? VK_SAMPLE_COUNT_1_BIT : (VkSampleCountFlagBits)a.samples;
                d[i].loadOp = d[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD; d[i].storeOp = d[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE; d[i].initialLayout = d[i].finalLayout = VK_IMAGE_LAYOUT_GENERAL;
                r[i] = {VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR}; r[i].attachment = (uint32_t)i; r[i].layout = VK_IMAGE_LAYOUT_GENERAL; r[i].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
            }
            VkSubpassDescriptionDepthStencilResolveKHR z{VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE_KHR}; z.depthResolveMode = z.stencilResolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT_KHR; z.pDepthStencilResolveAttachment = &r[1];
            VkSubpassDescription2KHR sp{VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2_KHR}; sp.pNext = &z; sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.pDepthStencilAttachment = &r[0];
            VkRenderPassCreateInfo2KHR ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2_KHR}; ci.attachmentCount = 2; ci.pAttachments = d; ci.subpassCount = 1; ci.pSubpasses = &sp;
            if (vk_pass2(vk_dev, &ci, nullptr, &rp[ri]) != VK_SUCCESS) { rp[ri] = VK_NULL_HANDLE; return false; }
        }
    }
    int x1 = std::min({x + w, a.w, b.w}), y1 = std::min({y + h, a.h, b.h}); x = std::max(0, x); y = std::max(0, y);
    if (x1 <= x || y1 <= y) return true;
    VkImageView v[2] = {a.att, b.att}; VkFramebuffer fb;
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass = rp[ri]; fi.attachmentCount = 2; fi.pAttachments = v; fi.width = (uint32_t)std::min(a.w, b.w); fi.height = (uint32_t)std::min(a.h, b.h); fi.layers = 1;
    if (vkCreateFramebuffer(vk_dev, &fi, nullptr, &fb) != VK_SUCCESS) return false;
    VkCommandBuffer cmd = vk_xfer();
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; bi.renderPass = rp[ri]; bi.framebuffer = fb; bi.renderArea = {{x, y}, {(uint32_t)(x1 - x), (uint32_t)(y1 - y)}};
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE); vkCmdEndRenderPass(cmd);
    vc->wrote = true;
    vk_later([=] { vkDestroyFramebuffer(vk_dev, fb, nullptr); });
    return true;
}
#endif
static void vk_copy(VkTex& a, VkTex& b, int sl, int dl, int sx, int sy, int dx, int dy, int w, int h, VkImageAspectFlags as) {
    int bw = std::max(1, b.w >> dl), bh = std::max(1, b.h >> dl);
    int cx = std::max({0, -sx, -dx}), cy = std::max({0, -sy, -dy});
    sx += cx; dx += cx; w -= cx; sy += cy; dy += cy; h -= cy;
    w = std::min({w, a.w - sx, bw - dx}); h = std::min({h, a.h - sy, bh - dy});
    if (w <= 0 || h <= 0) return;
    VkCommandBuffer cmd = vk_xfer();
    if (a.fmt == b.fmt && a.samples == b.samples) {
        VkImageCopy k{}; k.srcSubresource = {as, (uint32_t)sl, 0, 1}; k.dstSubresource = {as, (uint32_t)dl, 0, 1};
        k.srcOffset = {sx, sy, 0}; k.dstOffset = {dx, dy, 0}; k.extent = {(uint32_t)w, (uint32_t)h, 1};
        vkCmdCopyImage(cmd, a.img, VK_IMAGE_LAYOUT_GENERAL, b.img, VK_IMAGE_LAYOUT_GENERAL, 1, &k);
    } else if (a.samples > 1 && b.samples == 1 && a.fmt == b.fmt && !a.depth) {
        VkImageResolve k{}; k.srcSubresource = k.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        k.srcOffset = {sx, sy, 0}; k.dstOffset = {dx, dy, 0}; k.extent = {(uint32_t)w, (uint32_t)h, 1};
        vkCmdResolveImage(cmd, a.img, VK_IMAGE_LAYOUT_GENERAL, b.img, VK_IMAGE_LAYOUT_GENERAL, 1, &k);
    } else if (a.samples == 1 && b.samples == 1 && !a.depth && !b.depth) {
        VkImageBlit k{}; k.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)sl, 0, 1}; k.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)dl, 0, 1};
        k.srcOffsets[0] = {sx, sy, 0}; k.srcOffsets[1] = {sx + w, sy + h, 1}; k.dstOffsets[0] = {dx, dy, 0}; k.dstOffsets[1] = {dx + w, dy + h, 1};
        vkCmdBlitImage(cmd, a.img, VK_IMAGE_LAYOUT_GENERAL, b.img, VK_IMAGE_LAYOUT_GENERAL, 1, &k, VK_FILTER_NEAREST);
    } else { static int n = 0; if (n++ < 5) printf("vk: copia sin soporte (muestras %d a %d, profundidad %d a %d)\n", a.samples, b.samples, a.depth, b.depth); return; }
    vc->wrote = true;
}
static void __stdcall v_glCopyTexSubImage2D(GLenum tg, GLint l, GLint dx, GLint dy, GLint x, GLint y, GLsizei w, GLsizei h) { VkCount cn_(VP_COPY);
    VkTex* t = vk_bound(tg); VkFbo* f = vk_fb_of(GL_READ_FRAMEBUFFER);
    if (!t || !t->img || !f || l >= t->levels) return;
    VkTex* a = t->depth ? vk_dep(*f) : vk_col(*f);
    if (a) vk_copy(*a, *t, 0, l, x, y, dx, dy, w, h, vk_aspect(*t));
}
static void __stdcall v_glBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield m, GLenum filt) { VkCount cn_(VP_COPY);
    VkFbo *rf = vk_fb_of(GL_READ_FRAMEBUFFER), *df = vk_fb_of(GL_DRAW_FRAMEBUFFER);
    if (!rf || !df) return;
    bool same = sx1 - sx0 == dx1 - dx0 && sy1 - sy0 == dy1 - dy0 && sx1 > sx0 && sy1 > sy0;
    for (int i = 0; i < 2; i++) {
        if (!(m & (i ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT : GL_COLOR_BUFFER_BIT))) continue;
        VkTex *a = i ? vk_dep(*rf) : vk_col(*rf), *b = i ? vk_dep(*df) : vk_col(*df);
        if (!a || !b) continue;
        if (same && i && a->samples > 1 && b->samples == 1 && sx0 == dx0 && sy0 == dy0 && vk_depth_resolve(*a, *b, sx0, sy0, sx1 - sx0, sy1 - sy0)) continue;
        if (same) { vk_copy(*a, *b, 0, 0, sx0, sy0, dx0, dy0, sx1 - sx0, sy1 - sy0, i ? ((m & GL_DEPTH_BUFFER_BIT) ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | ((m & GL_STENCIL_BUFFER_BIT) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0) : VK_IMAGE_ASPECT_COLOR_BIT); continue; }
        if (a->samples > 1 || b->samples > 1 || a->depth) { static int n = 0; if (n++ < 5) printf("vk: copia con escala sin soporte (muestras %d a %d, profundidad %d)\n", a->samples, b->samples, a->depth); continue; }
        auto cl = [](int v, int hi) { return std::max(0, std::min(v, hi)); };
        VkCommandBuffer cmd = vk_xfer();
        VkImageBlit k{}; k.srcSubresource = k.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        k.srcOffsets[0] = {cl(sx0, a->w), cl(sy0, a->h), 0}; k.srcOffsets[1] = {cl(sx1, a->w), cl(sy1, a->h), 1};
        k.dstOffsets[0] = {cl(dx0, b->w), cl(dy0, b->h), 0}; k.dstOffsets[1] = {cl(dx1, b->w), cl(dy1, b->h), 1};
        vkCmdBlitImage(cmd, a->img, VK_IMAGE_LAYOUT_GENERAL, b->img, VK_IMAGE_LAYOUT_GENERAL, 1, &k, filt == GL_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
        vc->wrote = true;
    }
}

// ---- window
static void vk_view_size(VkView& v) {
    RECT r; GetClientRect(v.h, &r);
    int w = r.right > 0 ? r.right : 1, h = r.bottom > 0 ? r.bottom : 1;
    if (!v.fbo) { std::lock_guard<std::recursive_mutex> g(vk_mx); v.fbo = vt_fbo.add(); v.tex = vt_tex.add(); vt_fbo.get(v.fbo)->col = v.tex; }
    VkTex* t = vt_tex.get(v.tex);
    if (t->img && t->w == w && t->h == h) return;
    vk_pass_end();
    vk_tex_drop(*t); vk_tex_make(*t, VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1); t->made = 1;
}
static bool vk_chain_make(VkView& v) {
    VkSurfaceCapabilitiesKHR cp;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk_gpu, v.surf, &cp) != VK_SUCCESS || !cp.currentExtent.width || !cp.currentExtent.height) return false;
    int want = vk_vs.load();
    uint32_t n = 0; vkGetPhysicalDeviceSurfacePresentModesKHR(vk_gpu, v.surf, &n, nullptr);
    std::vector<VkPresentModeKHR> pm(n); vkGetPhysicalDeviceSurfacePresentModesKHR(vk_gpu, v.surf, &n, pm.data());
    auto has = [&](VkPresentModeKHR m) { return std::find(pm.begin(), pm.end(), m) != pm.end(); };
    const char* tv = getenv("TTT_VSYNC_TEAR"); bool tear = !tv || !*tv || atoi(tv) != 0;
    VkPresentModeKHR m = VK_PRESENT_MODE_FIFO_KHR;
    if (want > 0) { if (tear && has(VK_PRESENT_MODE_FIFO_RELAXED_KHR)) m = VK_PRESENT_MODE_FIFO_RELAXED_KHR; }
    else if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) m = VK_PRESENT_MODE_IMMEDIATE_KHR;
    else if (has(VK_PRESENT_MODE_MAILBOX_KHR)) m = VK_PRESENT_MODE_MAILBOX_KHR;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk_gpu, v.surf, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> sf(n); vkGetPhysicalDeviceSurfaceFormatsKHR(vk_gpu, v.surf, &n, sf.data());
    if (sf.empty()) return false;
    VkSurfaceFormatKHR fm = sf[0];
    for (auto& q : sf) if (q.format == VK_FORMAT_B8G8R8A8_UNORM || q.format == VK_FORMAT_R8G8B8A8_UNORM) { fm = q; break; }
    VkSwapchainCreateInfoKHR si{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    si.surface = v.surf; si.minImageCount = std::max(cp.minImageCount, 3u); if (cp.maxImageCount) si.minImageCount = std::min(si.minImageCount, cp.maxImageCount);
    si.imageFormat = fm.format; si.imageColorSpace = fm.colorSpace; si.imageExtent = cp.currentExtent; si.imageArrayLayers = 1; si.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    si.preTransform = cp.currentTransform; si.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; si.presentMode = m; si.clipped = VK_TRUE; si.oldSwapchain = v.sc;
    vk_idle();
    VkSwapchainKHR sc = VK_NULL_HANDLE; VkResult r = vkCreateSwapchainKHR(vk_dev, &si, nullptr, &sc);
    if (v.sc) vkDestroySwapchainKHR(vk_dev, v.sc, nullptr);
    v.sc = sc;
    if (r != VK_SUCCESS) { static int bad = 0; if (bad++ < 5) printf("vk: no se pudo crear la imagen de la ventana (%d)\n", (int)r); if (bad == 60 || r == VK_ERROR_DEVICE_LOST) gfx_device_lost("imagen de la ventana"); v.sc = VK_NULL_HANDLE; return false; }
    vkGetSwapchainImagesKHR(vk_dev, sc, &n, nullptr); v.img.resize(n); vkGetSwapchainImagesKHR(vk_dev, sc, &n, v.img.data());
    while (v.done.size() < n) { VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VkSemaphore s; vkCreateSemaphore(vk_dev, &ci, nullptr, &s); v.done.push_back(s); }
    v.w = (int)cp.currentExtent.width; v.h_ = (int)cp.currentExtent.height;
    if (v.mode != want) printf("vk: sincronia vertical %d (modo %d, %u imagenes)\n", want, (int)m, n);
    v.mode = want;
    return true;
}
// ---- generated pictures: a thread shows them, so the game never waits for the time of each one
struct VkPace { std::mutex mx; std::condition_variable cv, done; struct It { int i, kind; double per; }; std::deque<It> q; bool on = false, busy = false; VkTex ring[6]; int at = 0; long n[3] = {0, 0, 0}; double sum = 0, worst = 0; };
static VkPace& vk_pace = *new VkPace;
static double vk_clock() { static LARGE_INTEGER f = {}; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER t; QueryPerformanceCounter(&t); return (double)t.QuadPart / (double)f.QuadPart; }
static void vk_pace_until(size_t left) {   // the window keeps answering: showing a picture may need it
    std::unique_lock<std::mutex> l(vk_pace.mx);
    while (vk_pace.q.size() + (vk_pace.busy ? 1 : 0) > left && !gfx_lost()) { if (vk_pace.done.wait_for(l, std::chrono::milliseconds(4)) == std::cv_status::timeout) { l.unlock(); MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE); l.lock(); } }
}
static void vk_present(VkView& v, VkTex* pic = nullptr, double due = 0, double* shown = nullptr) {
    double tm[7]; tm[0] = vk_clock();   // a slow picture tells which step waited
    if (!pic && vk_pace.on && &v == &vk_main) vk_pace_until(0);
    static std::vector<VkSemaphore> acq; static size_t ai = 0;
    if (acq.empty()) for (int i = 0; i < 32; i++) { VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VkSemaphore s; vkCreateSemaphore(vk_dev, &ci, nullptr, &s); acq.push_back(s); }
    vk_submit();
    RECT rc; GetClientRect(v.h, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    if (!v.sc || v.mode != vk_vs || v.w != rc.right || v.h_ != rc.bottom) if (!vk_chain_make(v)) return;
    int busy = 0; VkSlot* old = nullptr;   // at most 2 frames of this window waiting in the GPU
    for (VkSlot* s : vc->slots) if (s->flying && s->begun && !vk_slot_done(s)) { busy++; if (!old || s->begun < old->begun) old = s; }
    if (busy > 4) vk_slot_wait(old);
    tm[1] = vk_clock();
    uint32_t i = 0; VkSemaphore a = acq[ai++ % acq.size()];
    VkResult r = vkAcquireNextImageKHR(vk_dev, v.sc, UINT64_MAX, a, VK_NULL_HANDLE, &i);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { if (!vk_chain_make(v)) return; r = vkAcquireNextImageKHR(vk_dev, v.sc, UINT64_MAX, a, VK_NULL_HANDLE, &i); }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return;
    tm[2] = vk_clock();
    VkTex* t = pic ? pic : vt_tex.get(v.tex);
    VkCommandBuffer cmd = vk_xfer();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image = v.img[i]; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    VkImageBlit k{}; k.srcSubresource = k.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    k.srcOffsets[0] = {0, t->h, 0}; k.srcOffsets[1] = {t->w, 0, 1}; k.dstOffsets[1] = {v.w, v.h_, 1};
    vkCmdBlitImage(cmd, t->img, VK_IMAGE_LAYOUT_GENERAL, v.img[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &k, VK_FILTER_NEAREST);
    b.oldLayout = b.newLayout; b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b.dstAccessMask = 0;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    VkSlot* own = vc->cur; vk_submit(a, v.done[i]); { VkCount t(VP_WAIT); vk_sent(own->ticket); }
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR}; pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &v.done[i]; pi.swapchainCount = 1; pi.pSwapchains = &v.sc; pi.pImageIndices = &i;
    tm[3] = tm[4] = tm[5] = vk_clock();
    if (pic) {   // the time counts from the moment the card has the picture
        vk_slot_wait(own); tm[4] = vk_clock();
        for (double d; (d = due - vk_clock()) > 0;) { if (d > 0.002) Sleep((DWORD)((d - 0.001) * 1000)); else SwitchToThread(); }
        *shown = tm[5] = vk_clock();
    }
    { std::lock_guard<std::mutex> g(vk_qmx); r = vkQueuePresentKHR(vk_queue, &pi); }
    tm[6] = vk_clock();
    if (double tot = (tm[6] - tm[0] - (tm[5] - tm[4])) * 1000; tot >= 25.0) {
        static std::atomic<int> n{0}; static const double born = tm[0];
        if (n++ < 80) { printf("vk: imagen lenta %.0f ms a los %.1f s (%s): cola %.0f, turno %.0f, envio %.0f, tarjeta %.0f, mostrar %.0f | al frente %d\n", tot, tm[6] - born, pic ? "generados" : "juego", (tm[1] - tm[0]) * 1000, (tm[2] - tm[1]) * 1000, (tm[3] - tm[2]) * 1000, (tm[4] - tm[3]) * 1000, (tm[6] - tm[5]) * 1000, (int)(GetForegroundWindow() == v.h)); fflush(stdout); }
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR) v.w = 0; else if (r == VK_ERROR_DEVICE_LOST) gfx_device_lost("ventana");
    if (!pic) vk_view_size(v);
}
static void vk_pace_thread() {
    vk_tls_set(vk_ctx_new()); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    double last = 0; std::unique_lock<std::mutex> l(vk_pace.mx);
    for (;;) {
        while (vk_pace.q.empty()) vk_pace.cv.wait(l);
        VkPace::It it = vk_pace.q.front(); vk_pace.q.pop_front(); vk_pace.busy = true; l.unlock();
        double now = 0; if (!gfx_lost()) vk_present(vk_main, &vk_pace.ring[it.i], last + it.per * (it.kind ? 0.5 : 0.35), &now);
        l.lock(); vk_pace.busy = false;
        if (now > 0) { vk_pace.n[it.kind]++; if (it.kind && last > 0) { double e = std::fabs(now - last - it.per * 0.5) * 1000; vk_pace.sum += e; vk_pace.worst = std::max(vk_pace.worst, e); } last = now; }
        if (vk_pace.n[1] >= 600) { printf("cuadros: %ld del juego y %ld generados, desvio %.2f ms (peor %.1f), %ld descartados\n", vk_pace.n[1], vk_pace.n[0], vk_pace.sum / vk_pace.n[1], vk_pace.worst, vk_pace.n[2]); fflush(stdout); vk_pace.n[0] = vk_pace.n[1] = vk_pace.n[2] = 0; vk_pace.sum = vk_pace.worst = 0; }
        vk_pace.done.notify_all();
    }
}
static void vk_present_at(int kind, double per) {
    VkView& v = vk_main;
    if (!vk_pace.on) { vk_pace.on = true; std::thread(vk_pace_thread).detach(); }
    { std::lock_guard<std::mutex> l(vk_pace.mx); if (!kind && vk_pace.q.size() >= 2) { vk_pace.n[2]++; return; } }   // late: only the real one
    vk_pace_until(4);
    VkTex *t = vt_tex.get(v.tex), &o = vk_pace.ring[vk_pace.at];
    if (!o.img || o.w != t->w || o.h != t->h) { vk_pace_until(0); vk_tex_drop(o); if (!vk_tex_make(o, VK_FORMAT_R8G8B8A8_UNORM, t->w, t->h, 1, 1)) return; o.made = 1; }
    vk_copy(*t, o, 0, 0, 0, 0, 0, 0, t->w, t->h, VK_IMAGE_ASPECT_COLOR_BIT);
    VkSlot* own = vc->cur; vk_submit(); vk_sent(own->ticket);
    { std::lock_guard<std::mutex> l(vk_pace.mx); vk_pace.q.push_back({vk_pace.at, kind, per}); } vk_pace.cv.notify_one();
    vk_pace.at = (vk_pace.at + 1) % 6;
    vk_view_size(v);
}
static bool vk_surface(VkView& v, HWND h) {
    VkWin32SurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR}; si.hinstance = GetModuleHandle(nullptr); si.hwnd = h;
    if (vkCreateWin32SurfaceKHR(vk_inst, &si, nullptr, &v.surf) != VK_SUCCESS) return false;
    VkBool32 ok = VK_FALSE; vkGetPhysicalDeviceSurfaceSupportKHR(vk_gpu, vk_family, v.surf, &ok);
    v.h = h;
    return ok;
}
#include "gpu/dlss.h"
#include "gpu/upscale.h"
static void* vkb_proc(const char* n) {
#define X(ret, nombre, args) {#nombre, (void*)(ret (__stdcall*) args)v_##nombre},
    static const struct { const char* n; void* p; } all[] = {TTT_GL_FUNCS {"glProgramUniform1i", (void*)v_glProgramUniform1i}, {"glProgramUniform1f", (void*)v_glProgramUniform1f},
        {"glTransformFeedbackVaryings", (void*)v_glTransformFeedbackVaryings}, {"glBeginTransformFeedback", (void*)v_glBeginTransformFeedback}, {"glEndTransformFeedback", (void*)v_glEndTransformFeedback},
        {"glBindBufferRange", (void*)v_glBindBufferRange}, {"glTexBuffer", (void*)v_glTexBuffer}, {"glVertexAttribIPointer", (void*)v_glVertexAttribIPointer}, {"glCopyBufferSubData", (void*)v_glCopyBufferSubData},
        {"glGetBufferSubData", (void*)v_glGetBufferSubData}, {"glGenQueries", (void*)v_glGenQueries}, {"glQueryCounter", (void*)v_glQueryCounter}, {"glBeginQuery", (void*)v_glBeginQuery}, {"glEndQuery", (void*)v_glEndQuery},
        {"glGetQueryObjectiv", (void*)v_glGetQueryObjectiv}, {"glGetQueryObjectui64v", (void*)v_glGetQueryObjectui64v}, {"glGetUniformfv", (void*)v_glGetUniformfv}, {"glGetUniformiv", (void*)v_glGetUniformiv},
        {"tttUpscale", (void*)v_tttUpscale}, {"tttFrameGen", (void*)v_tttFrameGen}, {"tttJitter", (void*)v_tttJitter}};
#undef X
    for (auto& e : all) if (!strcmp(e.n, n)) return e.p;
    return nullptr;
}
static void vkb_vsync(int v) { vk_vs = v; }
static bool vkb_init(HWND h) {
    if (!vk_open(h)) return false;
    vk_tls_set(vk_ctx_new());
    vc->view = &vk_main;
    if (!vk_surface(vk_main, h)) { printf("vk: la tarjeta no puede mostrar en esta ventana\n"); vk_close(); return false; }
    const char* e = getenv("TTT_VSYNC"); vk_vs = e ? atoi(e) : 0;
    vk_view_size(vk_main);
    RECT r; GetClientRect(h, &r); vc->s.vp[2] = r.right; vc->s.vp[3] = r.bottom;
    vk_buffer_make(256, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, &vk_zero.b, &vk_zero.mem, &vk_zero.map);
    if (!vk_zero.map) { vk_close(); return false; }
    memset(vk_zero.map, 0, 256); { float one = 1.0f; memcpy(vk_zero.map + 12, &one, 4); }
    vk_tex_make(vk_none, VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, 1); vk_none.made = 1;
    { VkClearColorValue k{}; k.float32[3] = 1.0f; VkImageSubresourceRange q{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; vkCmdClearColorImage(vk_xfer(), vk_none.img, VK_IMAGE_LAYOUT_GENERAL, &k, 1, &q); vc->wrote = true; }
    vk_tex_make(vk_none_ms, VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, vk_samples_for(4)); vk_none_ms.made = 1;
    if (!gfx_load(vkb_proc)) { vk_close(); return false; }
    vk_warm_open();
    vk_clr_prog = gl_program("#version 330 core\nvoid main(){ vec2 p = vec2((gl_VertexID & 1) * 4.0 - 1.0, (gl_VertexID >> 1) * 4.0 - 1.0); gl_Position = vec4(p, 0.0, 1.0); }\n",
                             "#version 330 core\nuniform vec4 c; out vec4 o; void main(){ o = c; }\n");
    if (!vk_clr_prog) { vk_close(); return false; }
    vk_clr_c = v_glGetUniformLocation(vk_clr_prog, "c");
    v_glGenVertexArrays(1, &vk_clr_vao);
    vk_submit();
    return true;
}
static bool vkb_here() { if (!vk_tls_get()) { vk_tls_set(vk_ctx_new()); printf("vk: grabacion propia para el hilo %lu\n", (unsigned long)GetCurrentThreadId()); } return true; }
static void vkb_tick() {
    vk_warm_tick();
    static int vf = 0;
    if (vp_on && ++vf == 300) {
        std::string o; char b[96];
        for (int k = 0; k < VP_N; k++) { snprintf(b, sizeof b, "%s %.3f M (%.1f), ", VP_NAME[k], vp_t[k].exchange(0) / 300e6, vp_n[k].exchange(0) / 300.0); o += b; }
        printf("vk: por cuadro, millones de ciclos (veces): %sgrupos de texturas nuevos %.1f, vaciados %.2f, ajustes %.1f KB\n", o.c_str(), vp_sets.exchange(0) / 300.0, vp_flush.exchange(0) / 300.0, vp_ub.exchange(0) / 300.0 / 1024); vf = 0;
    }
    static int n = 0, logs = 0;
    if (++n == 600) { n = 0; if (logs++ < 30) { std::lock_guard<std::recursive_mutex> g(vk_mx); size_t k = 0; for (VCtx* c : vk_ctxs) k += c->slots.size(); printf("vk: %zu estados de dibujo, %zu listas de comandos, %zu por liberar\n", vk_pipes.size(), k, vk_trash.size()); } }
}
static void vkb_swap() { if (vk_tls_get() && vk_tls_get()->view) vk_present(vk_main); vkb_tick(); }
static void vkb_swap_at(int kind, double per) { if (vk_tls_get() && vk_tls_get()->view) vk_present_at(kind, per); if (kind) vkb_tick(); }
static bool vkb_second_open(HWND h) {
    if (!vk_surface(vk_second, h)) { printf("vk: la segunda ventana no se puede usar\n"); return false; }
    vk_view_size(vk_second);
    return true;
}
static bool vkb_second_begin() { if (!vk_second.h) return false; vk_pass_end(); vk_view_size(vk_second); vc->view = &vk_second; return true; }
static void vkb_second_present() { vk_present(vk_second); vc->view = &vk_main; }
static void vkb_second_close() {
    if (!vk_second.surf) return;
    vk_submit();
    vk_idle();
    if (vk_second.sc) vkDestroySwapchainKHR(vk_dev, vk_second.sc, nullptr);
    vkDestroySurfaceKHR(vk_inst, vk_second.surf, nullptr);
    vk_second.sc = VK_NULL_HANDLE; vk_second.surf = VK_NULL_HANDLE; vk_second.h = nullptr; vk_second.mode = -1;
}
}
#ifdef TTT_DX12
extern const GfxBackend GFX_DX12 = {"dx12", vkb_init, vkb_here, vkb_swap, vkb_vsync, vkb_proc, vkb_second_open, vkb_second_begin, vkb_second_present, vkb_second_close, vkb_swap_at};
#else
extern const GfxBackend GFX_VULKAN = {"vulkan", vkb_init, vkb_here, vkb_swap, vkb_vsync, vkb_proc, vkb_second_open, vkb_second_begin, vkb_second_present, vkb_second_close, vkb_swap_at};
#endif
#endif
