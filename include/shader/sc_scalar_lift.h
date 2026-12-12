#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include "shader/sc_isa.h"

namespace sc {
// Deliberately narrow compute ABI: a self-contained scalar fragment returns
// s0 to a single uint UAV. No guest resource ABI or implicit live-ins.
struct sc_scalar_lift {
    bool ok = false;
    uint32_t stop_offset = 0;
    std::string error;
    std::string hlsl;
};
sc_scalar_lift sc_lift_scalar_compute(const void* code, size_t size);
}
