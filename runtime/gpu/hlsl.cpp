#include "gpu/hlsl.h"
#include "third_party/spirv_cross/spirv_hlsl.hpp"

bool spv_to_hlsl(const std::vector<uint32_t>& code, std::string& out, std::string& log) {
    try {
        spirv_cross::CompilerHLSL c(code);
        spirv_cross::CompilerGLSL::Options g; g.vertex.flip_vert_y = true;   // row 0 of the image stays where OpenGL and Vulkan write it
        c.set_common_options(g);
        spirv_cross::CompilerHLSL::Options h; h.shader_model = 51;
        c.set_hlsl_options(h);
        const spv::ExecutionModel st = c.get_execution_model();
        for (uint32_t b = 0; b < 64; b++) {
            spirv_cross::HLSLResourceBinding r; r.stage = st; r.desc_set = 0; r.binding = b;
            r.cbv = r.uav = r.srv = r.sampler = {b + 1, 0};
            c.add_hlsl_resource_binding(r);
        }
        spirv_cross::RootConstants k; k.start = 0; k.end = 12; k.binding = 0; k.space = 100;
        c.set_root_constant_layouts({k});
        out = c.compile();
        return true;
    } catch (const std::exception& e) { log = e.what(); return false; }
}
