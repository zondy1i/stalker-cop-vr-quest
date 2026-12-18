#pragma once
#include <sstream>
#include <string>
namespace copvr::multiview
{
inline std::string maskedViewShader(const std::string& source)
{
    std::istringstream input(source);
    std::string line, result;
    while (std::getline(input, line))
    {
        result += line + "\n";
        if (line.rfind("#version", 0) == 0)
            result += "#extension GL_OVR_multiview2 : require\nlayout(num_views=2) in;\n#define main copvr_original_main\n";
    }
    result += "\n#undef main\nuniform int copvr_eye_mask;\nvoid main(){"
        "if((uint(copvr_eye_mask)&(1u<<gl_ViewID_OVR))==0u){gl_Position=vec4(0.,0.,2.,1.);return;}"
        "copvr_original_main();}\n";
    return result;
}
inline bool numericType(const std::string& type)
{
    return type == "float" || type == "float2" || type == "float3" || type == "float4" ||
        type == "float3x4" || type == "float4x4" || type == "vec2" || type == "vec3" ||
        type == "vec4" || type == "mat4" || type == "mat4x3";
}

inline bool treeScalarUniform(const std::string& name)
{
    return name == "m_xform" || name == "consts" || name == "wave" || name == "wind" ||
        name == "c_scale" || name == "c_bias" || name == "c_sun";
}
// In a joint static pass the material, detail scaler and world lighting
// belong to the same pass/frame. View-space lighting, projection, fog plane,
// eye position and decompression remain per-eye.
inline bool gbufferCommonUniform(const std::string& name)
{
    return name == "L_material" || name == "dt_params" || name == "parallax" ||
        name == "L_sun_dir_w" || name == "L_sun_color" ||
        name == "L_ambient" || name == "L_hemi_color";
}
inline std::string viewShader(const std::string& source, bool vertex, bool tree = false, bool common = false)
{
    std::istringstream input(source);
    std::string line, result;
    while (std::getline(input, line))
    {
        if (line.rfind("#version", 0) == 0)
        {
            result += line + "\n#extension GL_OVR_multiview2 : require\n";
            if (vertex) result += "layout(num_views=2) in;\n#define main copvr_original_main\n";
            continue;
        }
        std::istringstream tokens(line);
        std::string qualifier, type, name;
        tokens >> qualifier >> type;
        if (qualifier == "uniform" && (type == "highp" || type == "mediump" || type == "lowp"))
        {
            qualifier += " " + type;
            tokens >> type;
        }
        if (qualifier.rfind("uniform", 0) == 0 && numericType(type))
        {
            tokens >> name;
            const auto semicolon = name.find(';');
            if (semicolon != std::string::npos) name.resize(semicolon);
            std::string following;
            tokens >> following;
            const auto terminator = line.find(';');
            const auto tail = terminator == std::string::npos ? std::string::npos : line.find_first_not_of(" \t\r", terminator + 1);
            const bool singleDeclaration = tail == std::string::npos || line.compare(tail, 2, "//") == 0;
            if (!name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos &&
                singleDeclaration && (semicolon != std::string::npos || (!following.empty() && following[0] == ';')) &&
                !(tree && treeScalarUniform(name)) && !(common && gbufferCommonUniform(name)))
            {
                result += qualifier + " " + type + " copvr_mv_" + name + "[2];\n#define " + name +
                    " copvr_mv_" + name + "[gl_ViewID_OVR]\n";
                continue;
            }
        }
        result += line + "\n";
    }
    if(vertex)result+="\n#undef main\nuniform int copvr_eye_mask;\nvoid main(){if((uint(copvr_eye_mask)&(1u<<gl_ViewID_OVR))==0u){gl_Position=vec4(0.,0.,2.,1.);return;}copvr_original_main();}\n";
    return result;
}

}
