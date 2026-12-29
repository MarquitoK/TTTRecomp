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
static std::string spv_link(const std::string& s, const char* dir, std::map<std::string, int>& at, int& next) {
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
            if (f == at.end()) { f = at.emplace(n, next).first; next += len; }
            o += "layout(location=" + std::to_string(f->second) + ") " + pre + dir + " " + type + " " + d + "; ";
            k = c + 1;
        }
        i = e + 1;
    }
    return o;
}

bool spv_build(const char* vs, const char* fs, SpvProgram& out, std::string& log) {
    static std::once_flag once;
    std::call_once(once, [] { glslang::InitializeProcess(); });
    std::map<std::string, int> at; int next = 0;
    std::string src[2];
    src[0] = spv_link(spv_depth(vs), "out", at, next); src[1] = spv_link(fs, "in", at, next);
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
    if (!pr.buildReflection(EShReflectionDefault | EShReflectionAllBlockVariables)) { log = "reflection"; return false; }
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
