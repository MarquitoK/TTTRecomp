#pragma once
#include <cstdint>
#include <string>
#include <vector>

// SPIR-V -> HLSL 5.1 for DirectX 12. Every binding b goes to register 0 of space b + 1; push constants to b0 of space 100
bool spv_to_hlsl(const std::vector<uint32_t>& code, std::string& out, std::string& log);
