#include "copvr/cable_aa.hpp"
#include <cassert>

int main()
{
    using namespace copvr::cable;
    assert(material("prop\\prop_provod_01"));
    assert(material("prop/prop_provod_02"));
    assert(material("prop/prop_provod_03"));
    assert(!material("prop/prop_provod_04"));
    assert(!material("prop/prop_provod_01_bump"));
    assert(!material("other/prop_provod_03"));
    assert(!material(""));

    const std::string input =
        "uniform float4 pos_decompression_params2;\n"
        "I.Nh = v_static_Nh;\n"
        "gl_Position = O.hpos;\n";
    auto shader = input;
    assert(specialize(shader));
    assert(shader.find("gl_Position.xy +=") > shader.find("gl_Position = O.hpos;"));
    assert(shader.find("gl_Position.xy +=") != std::string::npos);
    assert(shader.find("pos_decompression_params2.zw") != std::string::npos);
    const auto once = shader;
    assert(!specialize(shader) && shader == once);
    for (auto unsupported : {input + input, input.substr(input.find("I.Nh")), std::string("gl_Position = O.hpos;")})
    {
        const auto original = unsupported;
        assert(!specialize(unsupported) && unsupported == original);
    }
}
