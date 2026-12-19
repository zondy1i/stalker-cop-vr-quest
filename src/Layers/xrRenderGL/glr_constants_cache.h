#pragma once
#include <cstdint>
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
#include "copvr/tree_upload.hpp"
#endif

namespace xray::render::RENDER_NAMESPACE
{
#ifdef XR_RENDER_GLES
class UniformShadow
{
public:
    struct BulkStatistics
    {
        std::uint64_t attempts{};
        std::uint64_t uploads{};
        std::uint64_t skipped{};
        std::uint64_t submittedRows{};
        std::uint64_t uploadedRows{};
    };

    struct SamplerStatistics
    {
        std::uint64_t attempts{}, uploads{}, skipped{};
    };

    void EnableBulkStatistics(bool enabled) { bulkStatisticsEnabled = enabled; }
    bool BulkStatisticsEnabled() const { return bulkStatisticsEnabled; }
    void EnableBulkDedup(bool enabled) { bulkDedupEnabled = enabled; }
    bool BulkDedupEnabled() const { return bulkDedupEnabled; }
    void EnableBulkRowUpdate(bool enabled) { bulkRowUpdateEnabled = enabled; }
    bool BulkRowUpdateEnabled() const { return bulkRowUpdateEnabled; }
    SamplerStatistics GetSamplerStatistics() const { return samplerStatistics; }

    bool UpdateSampler(GLuint program, GLuint location, int index, bool deduplicate)
    {
        // Samplers use the same per-program/location shadow as integer setters.
        // Forget(program) after linking invalidates both kinds of writes.
        const bool changed = Update(program, location, &index, sizeof(index));
        const bool upload = changed || !deduplicate;
        if (bulkStatisticsEnabled)
        {
            ++samplerStatistics.attempts;
            if (upload) ++samplerStatistics.uploads;
            else ++samplerStatistics.skipped;
        }
        return upload;
    }

    bool UpdateRows(GLuint program, GLuint location, const Fvector4* values, u32 count)
    {
        if (!count) return false;
        if (program >= programs.size())
            programs.resize(program + 1);
        auto& slots = programs[program];
        const size_t end = size_t(location) + count;
        if (end > slots.size())
            slots.resize(end);
        bool changed = false;
        for (u32 i = 0; i < count; ++i)
        {
            Slot& slot = slots[size_t(location) + i];
            if (slot.size == sizeof(Fvector4) && memcmp(slot.data, &values[i], sizeof(Fvector4)) == 0)
                continue;
            slot.size = sizeof(Fvector4);
            memcpy(slot.data, &values[i], sizeof(Fvector4));
            changed = true;
        }
        return changed;
    }
    std::uint64_t BulkUploadCount() const { return actualBulkUploads; }
    BulkStatistics GetBulkStatistics() const { return bulkStatistics; }
    void RecordBulk(u32 count, bool changed)
    {
        // Monotonic actual API-call count also covers grass drawn outside the
        // diagnostic Render scope (for example during light preparation).
        if (changed)
            ++actualBulkUploads;
        if (!bulkStatisticsEnabled)
            return;
        ++bulkStatistics.attempts;
        bulkStatistics.submittedRows += count;
        if (changed)
        {
            ++bulkStatistics.uploads;
            bulkStatistics.uploadedRows += count;
        }
        else
            ++bulkStatistics.skipped;
    }

    // A linked GL program starts with fresh uniform values, even when the
    // driver recycles a name that belonged to a previously deleted program.
    void Forget(GLuint program)
    {
        if (program < programs.size())
            programs[program].clear();
    }

    // Producer-only invalidation after an owned native command changes this
    // exact object uniform. Preserve independent frame/sampler cache entries.
    void Invalidate(GLuint program, GLint location)
    {
        if (location < 0 || program >= programs.size()) return;
        auto& slots = programs[program];
        if (size_t(location) < slots.size()) slots[size_t(location)].size = 0;
    }

    bool Update(GLuint program, GLuint location, const void* data, u32 size)
    {
        if (program >= programs.size())
            programs.resize(program + 1);
        auto& slots = programs[program];
        if (location >= slots.size())
            slots.resize(location + 1);
        Slot& slot = slots[location];
        if (slot.size == size && memcmp(slot.data, data, size) == 0)
            return false;
        slot.size = size;
        memcpy(slot.data, data, size);
        return true;
    }

private:
    struct Slot
    {
        u32 size{};
        u8 data[sizeof(Fmatrix)];
    };
    xr_vector<xr_vector<Slot>> programs;
    BulkStatistics bulkStatistics;
    SamplerStatistics samplerStatistics;
    bool bulkStatisticsEnabled{};
    bool bulkDedupEnabled{true};
    bool bulkRowUpdateEnabled{true};
    std::uint64_t actualBulkUploads{};
};

inline UniformShadow g_uniformShadow;
#endif

class ECORE_API R_constants
{
private:
    // fp, non-array versions
    ICF void set(R_constant* C, R_constant_load& L, const Fmatrix& A)
    {
        VERIFY(RC_float == C->type);
#ifdef XR_RENDER_GLES
        if (!g_uniformShadow.Update(L.program, L.location, &A, sizeof(A)))
            return;
#endif
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
        // X-Ray rows already have GL column order. Pack only the used
        // components instead of transposing here and again in the driver.
        if (!GLAD_GL_ARB_separate_shader_objects)
        {
            float packed[12];
            switch (L.cls)
            {
            case RC_2x4:
                copvr::treeupload::columns<2>(packed,A.m);
                CHK_GL(glUniformMatrix4x2fv(L.location,1,GL_FALSE,packed));
                return;
            case RC_3x4:
                copvr::treeupload::columns<3>(packed,A.m);
                CHK_GL(glUniformMatrix4x3fv(L.location,1,GL_FALSE,packed));
                return;
            case RC_4x4:
                CHK_GL(glUniformMatrix4fv(L.location,1,GL_FALSE,&A.m[0][0]));
                return;
            }
        }
#endif
        Fvector4 it[4];
        switch (L.cls)
        {
        case RC_2x4:
            it[0].set(A._11, A._21, A._31, A._41);
            it[1].set(A._12, A._22, A._32, A._42);
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniformMatrix4x2fv(L.program, L.location, 1, GL_TRUE, (float*)&it));
            else
                CHK_GL(glUniformMatrix4x2fv(L.location, 1, GL_TRUE, (float*)&it));
            break;

        case RC_3x4:
            it[0].set(A._11, A._21, A._31, A._41);
            it[1].set(A._12, A._22, A._32, A._42);
            it[2].set(A._13, A._23, A._33, A._43);
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniformMatrix4x3fv(L.program, L.location, 1, GL_TRUE, (float*)&it));
            else
                CHK_GL(glUniformMatrix4x3fv(L.location, 1, GL_TRUE, (float*)&it));
            break;

        case RC_4x4:
            it[0].set(A._11, A._21, A._31, A._41);
            it[1].set(A._12, A._22, A._32, A._42);
            it[2].set(A._13, A._23, A._33, A._43);
            it[3].set(A._14, A._24, A._34, A._44);
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniformMatrix4fv(L.program, L.location, 1, GL_TRUE, (float*)&it));
            else
                CHK_GL(glUniformMatrix4fv(L.location, 1, GL_TRUE, (float*)&it));
            break;

        default:
#ifdef DEBUG
			xrDebug::Fatal(DEBUG_INFO, "Invalid constant run-time-type for '%s'", C->name.c_str());
#else
            NODEFAULT;
#endif
        }
    }

    ICF void set(R_constant* C, R_constant_load& L, const Fvector4& A)
    {
        VERIFY(RC_float == C->type);
#ifdef XR_RENDER_GLES
        if (!g_uniformShadow.Update(L.program, L.location, &A, sizeof(A)))
            return;
#endif
        switch (L.cls)
        {
        case RC_1x2:
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniform2fv(L.program, L.location, 1, (float*)&A));
            else
                CHK_GL(glUniform2fv(L.location, 1, (float*)&A));
            break;

        case RC_1x3:
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniform3fv(L.program, L.location, 1, (float*)&A));
            else
                CHK_GL(glUniform3fv(L.location, 1, (float*)&A));
            break;

        case RC_1x4:
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniform4fv(L.program, L.location, 1, (float*)&A));
            else
                CHK_GL(glUniform4fv(L.location, 1, (float*)&A));
            break;

        default:
#ifdef DEBUG
			xrDebug::Fatal(DEBUG_INFO, "Invalid constant run-time-type for '%s'", C->name.c_str());
#else
            NODEFAULT;
#endif
        }
    }

    ICF void set(R_constant* C, R_constant_load& L, float x, float y, float z, float w)
    {
        VERIFY(RC_float == C->type);
#ifdef XR_RENDER_GLES
        const Fvector4 value{ x, y, z, w };
        if (!g_uniformShadow.Update(L.program, L.location, &value, sizeof(value)))
            return;
#endif
        switch (L.cls)
        {
        case RC_1x2:
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniform2f(L.program, L.location, x, y));
            else
                CHK_GL(glUniform2f(L.location, x, y));
            break;

        case RC_1x3:
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniform3f(L.program, L.location, x, y, z));
            else
                CHK_GL(glUniform3f(L.location, x, y, z));
            break;

        case RC_1x4:
            if (GLAD_GL_ARB_separate_shader_objects)
                CHK_GL(glProgramUniform4f(L.program, L.location, x, y, z, w));
            else
                CHK_GL(glUniform4f(L.location, x, y, z, w));
            break;

        default:
#ifdef DEBUG
			xrDebug::Fatal(DEBUG_INFO, "Invalid constant run-time-type for '%s'", C->name.c_str());
#else
            NODEFAULT;
#endif
        }
    }

    // scalars, non-array versions
    ICF void set(R_constant* C, R_constant_load& L, float A)
    {
        VERIFY(RC_float == C->type);
        VERIFY(RC_1x1 == L.cls);
#ifdef XR_RENDER_GLES
        if (!g_uniformShadow.Update(L.program, L.location, &A, sizeof(A)))
            return;
#endif
        if (GLAD_GL_ARB_separate_shader_objects)
            CHK_GL(glProgramUniform1f(L.program, L.location, A));
        else
            CHK_GL(glUniform1f(L.location, A));
    }

    ICF void set(R_constant* C, R_constant_load& L, int A)
    {
        VERIFY(RC_int == C->type);
        VERIFY(RC_1x1 == L.cls);
#ifdef XR_RENDER_GLES
        if (!g_uniformShadow.Update(L.program, L.location, &A, sizeof(A)))
            return;
#endif
        if (GLAD_GL_ARB_separate_shader_objects)
            CHK_GL(glProgramUniform1i(L.program, L.location, A));
        else
            CHK_GL(glUniform1i(L.location, A));
    }

public:
    // fp, non-array versions
    ICF void set(R_constant* C, const Fmatrix& A)
    {
        if (C->destination & RC_dest_pixel) { set(C, C->ps, A); }
        if (C->destination & RC_dest_vertex) { set(C, C->vs, A); }
        if (C->destination & RC_dest_geometry) { set(C, C->gs, A); }
        if (C->destination & RC_dest_all) { set(C, C->pp, A); }
    }

    ICF void set(R_constant* C, const Fvector4& A)
    {
        if (C->destination & RC_dest_pixel) { set(C, C->ps, A); }
        if (C->destination & RC_dest_vertex) { set(C, C->vs, A); }
        if (C->destination & RC_dest_geometry) { set(C, C->gs, A); }
        if (C->destination & RC_dest_all) { set(C, C->pp, A); }
    }

    ICF void set(R_constant* C, float x, float y, float z, float w)
    {
        if (C->destination & RC_dest_pixel) { set(C, C->ps, x, y, z, w); }
        if (C->destination & RC_dest_vertex) { set(C, C->vs, x, y, z, w); }
        if (C->destination & RC_dest_geometry) { set(C, C->gs, x, y, z, w); }
        if (C->destination & RC_dest_all) { set(C, C->pp, x, y, z, w); }
    }

    // scalars, non-array versions
    ICF void set(R_constant* C, float A)
    {
        if (C->destination & RC_dest_pixel) { set(C, C->ps, A); }
        if (C->destination & RC_dest_vertex) { set(C, C->vs, A); }
        if (C->destination & RC_dest_geometry) { set(C, C->gs, A); }
        if (C->destination & RC_dest_all) { set(C, C->pp, A); }
    }

    ICF void set(R_constant* C, int A)
    {
        if (C->destination & RC_dest_pixel) { set(C, C->ps, A); }
        if (C->destination & RC_dest_vertex) { set(C, C->vs, A); }
        if (C->destination & RC_dest_geometry) { set(C, C->gs, A); }
        if (C->destination & RC_dest_all) { set(C, C->pp, A); }
    }

    // fp, array versions
    ICF void seta(R_constant* C, u32 e, const Fmatrix& A)
    {
        R_constant_load L;
        if (C->destination & RC_dest_pixel) { L = C->ps; }
        if (C->destination & RC_dest_vertex) { L = C->vs; }
        if (C->destination & RC_dest_geometry) { L = C->gs; }
        if (C->destination & RC_dest_all) { L = C->pp; }
        L.location += e;
        set(C, L, A);
    }

    ICF void seta(R_constant* C, u32 e, const Fvector4& A)
    {
        R_constant_load L;
        if (C->destination & RC_dest_pixel) { L = C->ps; }
        if (C->destination & RC_dest_vertex) { L = C->vs; }
        if (C->destination & RC_dest_geometry) { L = C->gs; }
        if (C->destination & RC_dest_all) { L = C->pp; }
        L.location += e;
        set(C, L, A);
    }

    ICF void seta(R_constant* C, u32 e, float x, float y, float z, float w)
    {
        R_constant_load L;
        if (C->destination & RC_dest_pixel) { L = C->ps; }
        if (C->destination & RC_dest_vertex) { L = C->vs; }
        if (C->destination & RC_dest_geometry) { L = C->gs; }
        if (C->destination & RC_dest_all) { L = C->pp; }
        L.location += e;
        set(C, L, x, y, z, w);
    }

#ifdef XR_RENDER_GLES
    ICF void seta(R_constant* C, u32 e, const Fvector4* values, u32 count)
    {
        VERIFY(RC_float == C->type);
        R_constant_load L;
        if (C->destination & RC_dest_pixel) { L = C->ps; }
        if (C->destination & RC_dest_vertex) { L = C->vs; }
        if (C->destination & RC_dest_geometry) { L = C->gs; }
        if (C->destination & RC_dest_all) { L = C->pp; }
        L.location += e;
        bool changed = false;
        if (g_uniformShadow.BulkRowUpdateEnabled())
            changed = g_uniformShadow.UpdateRows(L.program, L.location, values, count);
        else
            for (u32 i = 0; i < count; ++i)
                changed |= g_uniformShadow.Update(L.program, L.location + i, &values[i], sizeof(Fvector4));
        // Update EVERY row, including those after the first changed row. The
        // scalar setters share this cache, and a partial upload leaves its tail
        // untouched. Only an entirely identical GPU payload can skip the call.
        const bool upload = changed || !g_uniformShadow.BulkDedupEnabled();
        g_uniformShadow.RecordBulk(count, upload);
        if (!upload)
            return;
        CHK_GL(glUniform4fv(L.location, count, reinterpret_cast<const float*>(values)));
    }
#endif

    // TODO: OGL: Implement constant caching through UBOs
    ICF void flush() { }
};
} // namespace xray::render::RENDER_NAMESPACE
