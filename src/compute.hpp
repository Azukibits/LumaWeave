#pragma once
#include <vector>
#include <cstdint>
std::vector<uint32_t> compute(const char* shader, unsigned w, unsigned h, const float* input=nullptr, bool scene=false, bool once=false);
