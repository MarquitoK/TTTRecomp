#pragma once
#include <cstdint>
#include <string>
#include <vector>

// GLSL 3.30 of the port -> SPIR-V, with the place of every uniform, texture and vertex input
struct SpvUniform { std::string name; int type, count, offset, stride; };   // type: GL enum
struct SpvSampler { std::string name; int binding, count, first; bool ms; };   // first: place of its first texture among all
struct SpvProgram {
    std::vector<uint32_t> vs, fs;
    std::vector<SpvUniform> uniforms;
    std::vector<SpvSampler> samplers;
    std::vector<int> inputs;
    int block_size = 0, block_binding = -1;
};
bool spv_build(const char* vs, const char* fs, SpvProgram& out, std::string& log);
