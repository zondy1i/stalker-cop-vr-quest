// Run from the repository root or pass a shaders/gl directory from the headset.
#include "../src/copvr/relief_shader.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace r = copvr::relief;

int main(int argc, char** argv)
{
    const std::filesystem::path shaders(argc > 1 ? argv[1] : "res/gamedata/shaders/gl");
    const auto read = [&](const char* name)
    {
        std::ifstream input(shaders / name);
        assert(input);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };

    for (const char* name : {"deffer_detail_s_flat.vs", "deffer_detail_w_flat.vs"})
    {
        auto grass = read(name);
        const auto before = grass.substr(0, grass.find("return O;"));
        assert(r::roots(grass));
        assert(grass.compare(0, before.size(), before) == 0);
        const auto saved = grass;
        assert(!r::roots(grass) && grass == saved);
    }

    auto combine = read("combine_1.ps");
    const auto original = combine;
    assert(r::contacts(combine));
    assert(!r::contacts(combine));
    const auto start = combine.find(r::contactTerm);
    assert(start < combine.find("hspecular *= occ;"));
    combine.erase(start, sizeof(r::contactTerm) - 1);
    assert(combine == original);

    // Repeated guarded includes must not produce two different definitions.
    auto sample = read("sload.h");
    auto repeated = sample + sample;
    assert(r::model(sample));
    assert(r::model(repeated) && repeated == sample + sample);
    const auto saved = sample;
    assert(!r::model(sample) && sample == saved);

    std::string custom = "float4 tbase( float2 tc ) { return 2.0 * tex2D( s_base, tc ); }\n"
                         "float4 unrelated( float2 tc ) { return tex2D( s_base, tc ); }";
    const auto unchanged = custom;
    assert(!r::model(custom) && !r::contacts(custom) && !r::roots(custom));
    assert(custom == unchanged);
    std::cout << "PASS CoPVR relief shader selection and fallback\n";
}
