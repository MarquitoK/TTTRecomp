#include "gpu/spirv.h"
#include "third_party/glslang/glslang.h"
#include <map>
#include <mutex>

// clip z of OpenGL (-w..w) to the one of Vulkan (0..w)
static std::string spv_depth(std::string s) {
    size_t p = s.rfind("void main()");
    if (p == std::string::npos) return s;
    s.replace(p, 11, "void vs_main_()");
    return s + "\nvoid main(){ vs_main_(); gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5; }\n";
}

// OpenGL pairs the outputs of the vertex stage with the inputs of the pixel stage by name, Vulkan by number
static std::string spv_link(const std::string& s, const char* dir, std::map<std::string, int>& at, int& next, bool only) {
    auto word = [](char c) { return isalnum((unsigned char)c) || c == '_'; };
    std::string o; int depth = 0; size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/') { while (i < s.size() && s[i] != '\n') o += s[i++]; continue; }
        if (s[i] == '#' && depth == 0) { while (i < s.size() && s[i] != '\n') o += s[i++]; continue; }
        if (s[i] == '{') depth++; else if (s[i] == '}') depth--;
        if (depth || !word(s[i]) || (i && word(s[i - 1]))) { o += s[i++]; continue; }
        size_t e = s.find_first_of(";{", i);
        if (e == std::string::npos || s[e] == '{') { size_t k = e == std::string::npos ? s.size() : e; o.append(s, i, k - i); i = k; continue; }
        std::vector<std::string> w; std::string st = s.substr(i, e - i);
        for (size_t k = 0; k < st.size();) { if (word(st[k])) { size_t b = k; while (k < st.size() && word(st[k])) k++; w.push_back(st.substr(b, k - b)); } else k++; }
        size_t q = 0; std::string pre;
        while (q < w.size() && (w[q] == "flat" || w[q] == "smooth" || w[q] == "noperspective" || w[q] == "centroid")) pre += w[q++] + " ";
        if (q + 2 >= w.size() || w[q] != dir) { o += st; o += ';'; i = e + 1; continue; }
        std::string type = w[q + 1]; size_t k = st.find(type, st.find(dir) + 1) + type.size();
        while (k < st.size()) {
            size_t c = std::min(st.find(',', k), st.size()); std::string d = st.substr(k, c - k), n;
            for (char ch : d) { if (ch == '[') break; if (word(ch)) n += ch; }
            size_t b = d.find('['); int len = b == std::string::npos ? 1 : std::max(1, atoi(d.c_str() + b + 1));
            auto f = at.find(n);
            if (f == at.end() && only) { o += type + " " + d + "; "; k = c + 1; continue; }   // nobody reads it: a plain variable
            if (f == at.end()) { f = at.emplace(n, next).first; next += len; }
            o += "layout(location=" + std::to_string(f->second) + ") " + pre + dir + " " + type + " " + d + "; ";
            k = c + 1;
        }
        i = e + 1;
    }
    return o;
}

static void spv_swap(std::string& s, const std::string& a, const std::string& b) { for (size_t p = 0; (p = s.find(a, p)) != std::string::npos; p += b.size()) s.replace(p, a.size(), b); }
// buffer textures are read as plain storage buffers
static std::string spv_bufs(std::string s, std::vector<SpvSampler>& bufs) {
    for (size_t p; (p = s.find("uniform samplerBuffer ")) != std::string::npos;) {
        size_t e = s.find(';', p); if (e == std::string::npos) break;
        std::string n = s.substr(p + 22, e - p - 22); while (!n.empty() && n.back() == ' ') n.pop_back();
        int b = -1;
        for (auto& q : bufs) if (q.name == n) b = q.binding;
        if (b < 0) { b = SPV_BUF_BINDING + (int)bufs.size(); bufs.push_back({n, b, 1, 0, false, true}); }
        s.replace(p, e - p + 1, "layout(std430, binding=" + std::to_string(b) + ") readonly buffer B_" + n + " { vec4 d_" + n + "[]; }; vec4 F_" + n + "(int i){ return d_" + n + "[i]; }");
        spv_swap(s, "texelFetch(" + n + ",", "F_" + n + "(");
    }
    if (s.find("readonly buffer B_") != std::string::npos) spv_swap(s, "#version 330 core", "#version 450 core");
    return s;
}
static void spv_add_bufs(SpvProgram& out, const std::vector<SpvSampler>& bufs) {
    for (auto b : bufs) { b.first = out.samplers.empty() ? 0 : out.samplers.back().first + out.samplers.back().count; out.samplers.push_back(b); }
}

bool spv_build(const char* vs, const char* fs, SpvProgram& out, std::string& log) {
    static std::once_flag once;
    std::call_once(once, [] { glslang::InitializeProcess(); });
    std::map<std::string, int> at; int next = 0;
    std::string src[2];
    std::vector<SpvSampler> bufs;
    src[1] = spv_link(spv_bufs(fs, bufs), "in", at, next, false); src[0] = spv_link(spv_depth(spv_bufs(vs, bufs)), "out", at, next, true);
    EShLanguage st[2] = {EShLangVertex, EShLangFragment};
    glslang::TShader sv(st[0]), sf(st[1]);
    glslang::TShader* sh[2] = {&sv, &sf};
    EShMessages msg = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
    for (int i = 0; i < 2; i++) {
        const char* p = src[i].c_str();
        sh[i]->setStrings(&p, 1);
        sh[i]->setEnvInput(glslang::EShSourceGlsl, st[i], glslang::EShClientVulkan, 100);
        sh[i]->setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
        sh[i]->setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
        sh[i]->setEnvInputVulkanRulesRelaxed();
        sh[i]->setShiftBinding(glslang::EResUbo, 40);   // the uniform block apart from the textures, the same place in both stages
        sh[i]->setAutoMapBindings(true);
        sh[i]->setAutoMapLocations(true);
        if (!sh[i]->parse(GetDefaultResources(), 330, false, msg)) { log = sh[i]->getInfoLog(); return false; }
    }
    glslang::TProgram pr;
    pr.addShader(&sv); pr.addShader(&sf);
    if (!pr.link(msg) || !pr.mapIO()) { log = pr.getInfoLog(); return false; }
    if (!pr.buildReflection(EShReflectionDefault | EShReflectionAllBlockVariables | EShReflectionSeparateBuffers)) { log = "reflection"; return false; }
    for (int i = 0; i < pr.getNumUniformBlocks(); i++) {
        const auto& b = pr.getUniformBlock(i);
        if (out.block_binding >= 0 && b.getBinding() != out.block_binding) { log = "more than one uniform block: " + b.name; return false; }
        out.block_binding = b.getBinding(); out.block_size = b.size;
    }
    for (int i = 0; i < pr.getNumUniformVariables(); i++) {
        const auto& u = pr.getUniform(i);
        const glslang::TType* t = u.getType();
        std::string n = u.name;
        if (n.size() > 3 && n.compare(n.size() - 3, 3, "[0]") == 0) n.resize(n.size() - 3);
        if (t->getBasicType() == glslang::EbtSampler) {
            int c = t->isArray() ? t->getCumulativeArraySize() : 1, f = out.samplers.empty() ? 0 : out.samplers.back().first + out.samplers.back().count;
            out.samplers.push_back({n, u.getBinding(), c, f, t->getSampler().isMultiSample()});
        }
        else out.uniforms.push_back({n, u.glDefineType, u.size > 0 ? u.size : 1, u.offset, u.arrayStride});
    }
    spv_add_bufs(out, bufs);
    for (int i = 0; i < pr.getNumPipeInputs(); i++) {
        const auto& in = pr.getPipeInput(i);
        int l = in.layoutLocation();
        if (l >= 0 && l < 32) out.inputs.push_back(l);
    }
    glslang::SpvOptions op;
    op.disableOptimizer = true;
    glslang::GlslangToSpv(*pr.getIntermediate(st[0]), out.vs, &op);
    glslang::GlslangToSpv(*pr.getIntermediate(st[1]), out.fs, &op);
    if (out.vs.empty() || out.fs.empty()) { log = "no code"; return false; }
    return true;
}

// OpenGL captures the outputs of a vertex shader into a buffer (transform feedback): here the same code runs as a compute shader
bool spv_build_cs(const char* vs, const std::vector<std::string>& outs, SpvProgram& out, std::string& log) {
    static std::once_flag once;
    std::call_once(once, [] { glslang::InitializeProcess(); });
    std::vector<SpvSampler> bufs;
    std::string s = spv_bufs(vs, bufs), w;
    std::map<std::string, std::string> types;
    std::string o; int depth = 0;
    for (size_t i = 0; i < s.size();) {   // global "out" declarations become plain variables
        if (s[i] == '{') depth++; else if (s[i] == '}') depth--;
        bool st = depth == 0 && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\n' || s[i - 1] == ';');
        if (st && s.compare(i, 5, "flat ") == 0) { i += 5; continue; }
        if (st && s.compare(i, 4, "out ") == 0) {
            size_t e = s.find(';', i), a = s.find_first_not_of(' ', i + 4), b = s.find(' ', a);
            std::string n = s.substr(b + 1, e - b - 1);
            types[n] = s.substr(a, b - a); o.append(s, i + 4, e - i - 3); i = e + 1; continue;
        }
        o += s[i++];
    }
    s = o;
    if (s.compare(0, 17, "#version 330 core") == 0) s.replace(0, 17, "#version 450 core");
    spv_swap(s, "#version 450 core", "#version 450\nlayout(local_size_x = 64) in;\nlayout(push_constant) uniform PC_ { int c_first, c_count, c_dst; };\nlayout(std430, binding=" + std::to_string(SPV_OUT_BINDING) + ") writeonly buffer O_ { uint o_d[]; };");
    spv_swap(s, "gl_VertexID", "(c_first + int(gl_GlobalInvocationID.x))");
    size_t m = s.rfind("void main()"); if (m == std::string::npos) { log = "no main"; return false; }
    s.replace(m, 11, "void vs_main_()");
    int k = 0;
    for (auto& n : outs) {
        auto t = types.find(n); if (t == types.end()) { log = "no output " + n; return false; }
        int c = t->second.compare(0, 3, "vec") == 0 ? t->second[3] - '0' : 1; bool u = t->second == "uint";
        for (int i = 0; i < c; i++) { std::string v = c > 1 ? n + "[" + std::to_string(i) + "]" : n; w += " o_d[b_ + " + std::to_string(k++) + "] = " + (u ? v : "floatBitsToUint(" + v + ")") + ";"; }
    }
    s += "\nvoid main(){ int i_ = int(gl_GlobalInvocationID.x); if (i_ >= c_count) return; vs_main_(); int b_ = c_dst + i_ * " + std::to_string(k) + ";" + w + " }\n";
    glslang::TShader sc(EShLangCompute); const char* p = s.c_str(); sc.setStrings(&p, 1);
    EShMessages msg = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
    sc.setEnvInput(glslang::EShSourceGlsl, EShLangCompute, glslang::EShClientVulkan, 100); sc.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1); sc.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
    sc.setEnvInputVulkanRulesRelaxed(); sc.setShiftBinding(glslang::EResUbo, 40); sc.setAutoMapBindings(true); sc.setAutoMapLocations(true);
    if (!sc.parse(GetDefaultResources(), 450, false, msg)) { log = sc.getInfoLog(); return false; }
    glslang::TProgram pr; pr.addShader(&sc);
    if (!pr.link(msg) || !pr.mapIO() || !pr.buildReflection(EShReflectionDefault | EShReflectionAllBlockVariables | EShReflectionSeparateBuffers)) { log = pr.getInfoLog(); return false; }
    for (int i = 0; i < pr.getNumUniformBlocks(); i++) { const auto& b = pr.getUniformBlock(i); if (b.name.find("PC_") != std::string::npos) continue; out.block_binding = b.getBinding(); out.block_size = b.size; }
    for (int i = 0; i < pr.getNumUniformVariables(); i++) {
        const auto& u = pr.getUniform(i); std::string n = u.name;
        if (n.compare(0, 2, "c_") == 0 || n.find("PC_") != std::string::npos) continue;
        if (n.size() > 3 && n.compare(n.size() - 3, 3, "[0]") == 0) n.resize(n.size() - 3);
        out.uniforms.push_back({n, u.glDefineType, u.size > 0 ? u.size : 1, u.offset, u.arrayStride});
    }
    spv_add_bufs(out, bufs);
    glslang::SpvOptions op; op.disableOptimizer = true;
    glslang::GlslangToSpv(*pr.getIntermediate(EShLangCompute), out.cs, &op);
    out.cs_words = k;
    if (out.cs.empty()) { log = "no code"; return false; }
    return true;
}
