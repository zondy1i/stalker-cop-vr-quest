#pragma once
#include "alpha_reject_source.hpp"
#include <atomic>

namespace copvr::local {
// The two draws must project the same volume and neither fragment program
// may write depth. Enable only the known stock programs in this process.
enum ProgramBit : unsigned {
    maskVS=1, volumeVS=2, maskPS=4, pointPS=8, spotPS=16, shadowPS=32, fullPS=64
};
struct ProgramCheck {
    unsigned bit;
    std::uint64_t digest;
};
inline ProgramCheck identify(std::string_view name,char stage)
{
    if (stage=='v')
    {
        if (name=="accum_mask") return {maskVS,0xdcae6a2fbb33e8f8ull};
        if (name=="accum_volume") return {volumeVS,0x2103c2040d30e998ull};
    }
    if (stage=='p')
    {
        if (name=="dumb") return {maskPS,0x1ca45b403130a90aull};
        if (name=="accum_omni_unshadowed_nomsaa") return {pointPS,0xd2e2f39ff60db779ull};
        if (name=="accum_spot_unshadowed_nomsaa") return {spotPS,0xdf01fb258708bfdaull};
        if (name=="accum_spot_normal_nomsaa") return {shadowPS,0xcaff516090b6a13eull};
        if (name=="accum_spot_fullsize_nomsaa") return {fullPS,0x1161bf0364c19982ull};
    }
    return {};
}
inline bool stock(ProgramCheck program,const std::string& source)
{
    using namespace alphareject::detail;
    if (!program.bit) return false;
    const auto t=lex(source);
    const auto at=program.bit<=maskPS ?
        find(t,{"#","ifndef","COMMON_H"},0,t.size()) :
        find(t,{"#","undef","MSAA_OPTIMIZATION"},0,t.size());
    if (at==t.size() || hash(t,at,t.size())!=program.digest) return false;
    if (find(t,{"#","define","USE_MSAA"},0,at)!=t.size()) return false;
    return program.bit<=maskPS || find(t,{"#","define","GBUFFER_OPTIMIZATION"},0,at)!=t.size();
}
struct ProgramRegistry {
    // A replacement or failed compilation vetoes that stage until restart.
    std::atomic<unsigned> bits{};
    void note(ProgramCheck program,bool ok)
    {
        if (program.bit) bits.fetch_or(ok ? program.bit : program.bit<<8);
    }
    bool ready(unsigned material) const
    {
        const unsigned needed=maskVS|volumeVS|maskPS|material;
        return material && (bits.load() & (needed | (needed<<8)))==needed;
    }
};
inline ProgramRegistry programs;
} // namespace copvr::local
