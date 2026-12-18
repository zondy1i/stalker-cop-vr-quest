#pragma once
#include "tree_stream_source.hpp"
#include <limits>
#include <vector>

namespace copvr::packedtree
{
using Record = treestream::Record;
inline constexpr unsigned rowsPerRecord = treestream::rowsPerRecord;
inline constexpr unsigned maxRecords = treestream::maxRecords;
inline constexpr unsigned invalidAttribute = std::numeric_limits<unsigned>::max();
inline constexpr const char* objectIdAttribute = "copvr_packed_object_id";
// Keep the existing tree-stream record layout and uniform handlers. The ID is
// local to a batch; copvr_tree_base is the first global record of that batch.
inline constexpr const char* recordBaseUniform = "copvr_tree_base";

// Each active reflected attribute occupies one or more consecutive locations.
// Matrices/arrays must include their complete reflected span, not just column 0.
struct AttributeSpan { unsigned location{}, count{1}; };
inline bool locationAvailable(unsigned location, unsigned maxAttributes,
    const std::vector<AttributeSpan>& active)
{
    if (location >= maxAttributes) return false;
    for (const auto& span : active)
    {
        if (!span.count || span.location >= maxAttributes ||
            span.count > maxAttributes - span.location) return false;
        if (location >= span.location && location - span.location < span.count) return false;
    }
    return true;
}
inline unsigned chooseObjectIdLocation(unsigned maxAttributes,
    const std::vector<AttributeSpan>& active)
{
    if (locationAvailable(15, maxAttributes, active)) return 15;
    // Engine declarations/cache use the baseline sixteen attribute slots.
    // Prefer those before optional higher driver slots (Adreno exposes 32).
    for (unsigned next = maxAttributes < 16 ? maxAttributes : 16; next; --next)
        if (locationAvailable(next - 1, maxAttributes, active)) return next - 1;
    for (unsigned next = maxAttributes; next > 16; --next)
        if (locationAvailable(next - 1, maxAttributes, active)) return next - 1;
    return invalidAttribute;
}

// Input is the ordinary multiview::viewShader(originalVS, true, true) result.
// Native packed attributes and the complete original _main arithmetic survive.
// Unlike material packets this adapter does not replace samplers or fragment
// inputs and requires one original SPass/texture list for the entire batch.
inline std::string vertex(const std::string& viewVertex, unsigned objectLocation)
{
    if (objectLocation == invalidAttribute || objectLocation > 65535 ||
        viewVertex.find(objectIdAttribute) != std::string::npos) return {};
    // Concatenation/rebasing changes gl_VertexID even though native vertex
    // bytes are identical. Reject shaders which observe that semantic ID.
    // treestream::safe below already rejects Instance/Draw/BaseVertex/
    // BaseInstance/Primitive IDs and their extension suffixes.
    const auto code = treestream::uncomment(viewVertex);
    const std::string vertexId = "gl_VertexID";
    for (size_t at = 0; (at = code.find(vertexId, at)) != std::string::npos; at += vertexId.size())
        if ((!at || !treestream::identifier(code[at - 1])) &&
            (at + vertexId.size() == code.size() || !treestream::identifier(code[at + vertexId.size()]))) return {};
    auto result = treestream::patch(viewVertex, true);
    if (result.empty()) return {};
    const std::string oldIndex = "(copvr_tree_base+gl_InstanceID)";
    const std::string newIndex = "(copvr_tree_base+int(copvr_packed_object_id))";
    unsigned replacements = 0;
    for (size_t at = 0; (at = result.find(oldIndex, at)) != std::string::npos;)
    {
        result.replace(at, oldIndex.size(), newIndex);
        at += newIndex.size();
        ++replacements;
    }
    // Fail closed if the upstream adapter's six record accessors change.
    if (replacements != 6 || result.find("gl_InstanceID") != std::string::npos) return {};
    const auto at = result.find("layout(std430,binding=0) readonly buffer CopvrTreeRecords");
    if (at == std::string::npos) return {};
    result.insert(at, "layout(location=" + std::to_string(objectLocation) +
        ") in highp uint copvr_packed_object_id;\n");
    return result;
}
// SSBO VS requires the same GLSL ES version at link. No fragment shader body,
// sampler, precision, material constant or evaluation order is rewritten.
inline std::string fragment(const std::string& viewFragment)
{
    return treestream::version310(viewFragment);
}
struct Sources
{
    std::string vertex, fragment;
    unsigned objectIdLocation{invalidAttribute};
    explicit operator bool() const { return !vertex.empty() && !fragment.empty(); }
};
inline Sources adapt(const std::string& viewVertex, const std::string& viewFragment,
    unsigned maxAttributes, const std::vector<AttributeSpan>& active)
{
    Sources result;
    result.objectIdLocation = chooseObjectIdLocation(maxAttributes, active);
    if (result.objectIdLocation == invalidAttribute) return result;
    result.vertex = vertex(viewVertex, result.objectIdLocation);
    result.fragment = fragment(viewFragment);
    if (result.vertex.empty() || result.fragment.empty())
    {
        result.vertex.clear(); result.fragment.clear();
        result.objectIdLocation = invalidAttribute;
    }
    return result;
}
}
