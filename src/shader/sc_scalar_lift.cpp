#include "shader/sc_scalar_lift.h"
#include <array>

namespace sc {
sc_scalar_lift sc_lift_scalar_compute(const void* code, size_t size) {
    sc_scalar_lift out;
    if (!code || size > 65536 || size == 0 || size % 4) {
        out.error = "invalid scalar fragment size";
        return out;
    }
    const auto walk = sc_isa_walk_stream(code, size);
    if (!walk.synced) {
        out.stop_offset = walk.stop_offset;
        out.error = sc_isa_stop_name(walk.stop);
        return out;
    }
    std::array<bool, 102> initialized{};
    std::string body;
    auto fail = [&](const char* reason, uint32_t offset) {
        out.stop_offset = offset;
        out.error = reason;
        return out;
    };
    for (const auto& inst : walk.instructions) {
        const uint32_t word = inst.dwords[0];
        if (inst.terminator == sc_isa_terminator::s_endpgm && (word & 0xffffu) == 0)
            break;
        // s_nop 0 has no observable effect in this isolated ABI.
        if (word == 0xbf800000u) continue;
        const bool mov = inst.format == sc_isa_format::sop1 &&
                         inst.opcode_known && inst.opcode == 3;
        const bool add = inst.format == sc_isa_format::sop2 &&
                         inst.opcode_known && inst.opcode == 0;
        if (!mov && !add) return fail("unsupported scalar opcode", inst.offset);
        const uint32_t dst = (word >> 16) & 0x7f;
        if (dst >= initialized.size()) return fail("special register destination", inst.offset);
        auto source = [&](uint32_t selector, std::string& value) {
            if (selector < initialized.size() && initialized[selector]) {
                value = "s" + std::to_string(selector);
                return true;
            }
            if (selector >= 128 && selector <= 192) {
                value = std::to_string(selector - 128) + "u";
                return true;
            }
            if (selector >= 193 && selector <= 208) {
                value = std::to_string(uint32_t(0) - (selector - 192)) + "u";
                return true;
            }
            if (selector == 255 && inst.extra == sc_isa_extra::literal) {
                value = std::to_string(inst.literal_value) + "u";
                return true;
            }
            return false;
        };
        std::string a, b;
        if (!source(word & 0xff, a) || (add && !source((word >> 8) & 0xff, b)))
            return fail("unsupported or undefined scalar source", inst.offset);
        body += (initialized[dst] ? "" : "uint ");
        body += "s" + std::to_string(dst) + " = " + a;
        if (add) body += " + " + b;
        body += ";\n";
        initialized[dst] = true;
        // SCC from s_add_u32 is intentionally unobservable: all supported
        // instructions ignore it; branches and carry consumers are rejected.
    }
    if (!initialized[0]) return fail("s0 never defined", static_cast<uint32_t>(size));
    out.hlsl = "RWStructuredBuffer<uint> result : register(u0);\n"
               "[numthreads(1,1,1)] void main() {\n" + body + "result[0] = s0;\n}\n";
    out.ok = true;
    return out;
}
}
