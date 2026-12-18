#pragma once
#include "tree_stream_source.hpp"

namespace copvr::treerows {
// One ES 3.0 vector array, constant indices and no per-vertex buffer lookup.
// The original shader's main, eye mask and fragment stage remain unchanged.
inline std::string patch(const std::string& stereoVertex)
{
    using namespace treestream;
    static_assert(rowsPerRecord==15 && floatsPerRecord==60);
    if (!safe(stereoVertex) || stereoVertex.find("copvr_tree_words")!=std::string::npos ||
        stereoVertex.find("copvr_mv_m_xform_v[2]")==std::string::npos ||
        stereoVertex.find("uniform int copvr_eye_mask;")==std::string::npos)
        return {};
    const auto at=treeMainInsertion(stereoVertex);
    if(at==std::string::npos)return {};
    // Same 4 columns of 3 floats as glUniformMatrix4x3fv with GL_TRUE.
    const std::string helper=R"GLSL(
uniform highp vec4 copvr_tree_words[15];
highp mat4x3 copvrRowsWorld(){
    return mat4x3(copvr_tree_words[0].xyz,copvr_tree_words[1].xyz,
                  copvr_tree_words[2].xyz,copvr_tree_words[3].xyz);
}
highp mat4x3 copvrRowsView(){
    if(gl_ViewID_OVR==0u)
        return mat4x3(copvr_tree_words[4].xyz,copvr_tree_words[5].xyz,
                      copvr_tree_words[6].xyz,copvr_tree_words[7].xyz);
    return mat4x3(copvr_tree_words[8].xyz,copvr_tree_words[9].xyz,
                  copvr_tree_words[10].xyz,copvr_tree_words[11].xyz);
}
#undef m_xform
#define m_xform copvrRowsWorld()
#undef m_xform_v
#define m_xform_v copvrRowsView()
#undef c_scale
#define c_scale copvr_tree_words[12]
#undef c_bias
#define c_bias copvr_tree_words[13]
#undef c_sun
#define c_sun copvr_tree_words[14].xy
)GLSL";
    return stereoVertex.substr(0,at)+helper+stereoVertex.substr(at);
}
}
