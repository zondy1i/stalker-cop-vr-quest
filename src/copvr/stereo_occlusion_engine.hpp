#pragma once

// Included inside the renderer's private engine namespace, after HOM.h,
// conservative_occlusion.hpp and stereo_camera.hpp were included at file scope.
// This system never enables legacy HOM or changes Device, vis_data or RNG state.
class StereoOcclusionSystem
{
    using Raster = copvr::occlusion::Raster;
    using Triangle = copvr::occlusion::Triangle;
    struct CachedMask
    {
        const dxRender_Visual* visual{};
        uint64_t epoch{};
        unsigned mask{};
    };
    static constexpr size_t cacheCapacity = 16384;
    static constexpr size_t cacheProbes = 32;
    std::array<CachedMask, cacheCapacity> cache_{};
    std::vector<Triangle> triangles_;
    Raster raster_[2];
    copvr::stereo::Camera cameras_[2];
    uint64_t epoch_{}, generation_{1};
    u32 frame_{u32(-1)};
    unsigned readyMask_{};
    bool copied_{};

    bool currentCameras() const
    {
        if (frame_ != Device.dwFrame || !copvr::stereo::active || copvr::stereo::frame != frame_)
            return false;
        for (unsigned eye = 0; eye < 2; ++eye)
        {
            const auto& current = copvr::stereo::cameras[eye];
            const auto& saved = cameras_[eye];
            if (std::memcmp(&current.view, &saved.view, sizeof(Fmatrix)) ||
                std::memcmp(&current.project, &saved.project, sizeof(Fmatrix)) ||
                std::memcmp(&current.position, &saved.position, sizeof(Fvector)))
                return false;
        }
        return true;
    }
    CachedMask* cacheEntry(const dxRender_Visual* visual)
    {
        uintptr_t key = reinterpret_cast<uintptr_t>(visual) >> 4;
        key ^= key >> 17;
        key *= uintptr_t(0x9e3779b1);
        for (size_t probe = 0; probe < cacheProbes; ++probe)
        {
            auto& entry = cache_[(key + probe) & (cacheCapacity - 1)];
            if (entry.epoch != epoch_ || entry.visual == visual)
                return &entry;
        }
        return nullptr; // A saturated cache changes cost, never visibility.
    }
    static copvr::occlusion::Camera camera(const copvr::stereo::Camera& source)
    {
        copvr::occlusion::Camera result;
        Fmatrix full;
        full.mul(source.project, source.view);
        for (unsigned row = 0; row < 4; ++row)
            for (unsigned column = 0; column < 4; ++column)
                result.clip[row * 4 + column] = double(full.m[row][column]);
        result.position = {double(source.position.x), double(source.position.y), double(source.position.z)};
        // Device matrices retain the engine's D3D-style depth convention;
        // the GLES clip-space conversion happens later in the backend.
        result.nearNdc = 0.;
        return result;
    }

public:
    struct Counters
    {
        unsigned frame{}, readyMask{};
        size_t sourceTriangles{};
        uint64_t candidates{}, supported{}, unsupported{}, invalid{}, stale{}, cacheHits{};
        uint64_t queries{}, rejectedLeft{}, rejectedRight{}, drawsHidden{}, drawsTrimmed{};
        double copyMs{}, buildMs{}, buildEyeMs[2]{}, queryMs{};
    } counters;
    bool faulted{};

    unsigned readyMask() const { return readyMask_; }
    void reset()
    {
        for (auto& raster : raster_) raster.invalidate();
        triangles_.clear();
        copied_ = false;
        readyMask_ = 0;
        frame_ = u32(-1);
        ++generation_;
        faulted = false;
        counters = {};
        // Normal invalidation is O(1); clear stamps only on integer wrap.
        if (++epoch_ == 0) { cache_ = {}; ++epoch_; }
    }
    void begin(u32 frame, const copvr::stereo::Camera (&cameras)[2])
    {
        counters = {};
        counters.frame = frame;
        frame_ = frame;
        readyMask_ = 0;
        if (++epoch_ == 0) { cache_ = {}; ++epoch_; }
        for (unsigned eye = 0; eye < 2; ++eye)
        {
            raster_[eye].invalidate();
            cameras_[eye] = cameras[eye];
        }
        if (faulted || !currentCameras()) return;
        if (!copied_)
        {
            const double start = copvr::profileClockMs();
            copied_ = RImplementation.HOM.copyOccluders(triangles_);
            counters.copyMs = copvr::profileClockMs() - start;
        }
        counters.sourceTriangles = triangles_.size();
        if (!copied_) return;
        const double start = copvr::profileClockMs();
        for (unsigned eye = 0; eye < 2; ++eye)
        {
            const double eyeStart = copvr::profileClockMs();
            if (raster_[eye].build(triangles_, camera(cameras_[eye])) && raster_[eye].ready())
                readyMask_ |= 1u << eye;
            counters.buildEyeMs[eye] = copvr::profileClockMs() - eyeStart;
        }
        counters.buildMs = copvr::profileClockMs() - start;
        counters.readyMask = readyMask_;
    }
    unsigned mask(dxRender_Visual* visual, unsigned originalMask, bool boundedStatic)
    {
        ++counters.candidates;
        if (!originalMask) return originalMask;
        if (originalMask & ~3u) return originalMask;
        // The caller must additionally prove that this native pass does not
        // deform positions beyond the compiled world-space visual bounds.
        if (!boundedStatic || !visual ||
            (visual->getType() != MT_NORMAL && visual->getType() != MT_TREE_ST))
        {
            ++counters.unsupported;
            return originalMask;
        }
        if (faulted || !readyMask_ || !currentCameras())
        {
            ++counters.stale;
            return originalMask;
        }
        ++counters.supported;
        auto* entry = cacheEntry(visual);
        unsigned visibleMask = 3;
        if (entry && entry->epoch == epoch_ && entry->visual == visual)
        {
            ++counters.cacheHits;
            visibleMask = entry->mask;
        }
        else
        {
            const auto& bounds = visual->vis.box;
            if (!bounds.is_valid() || !_valid(bounds))
            {
                ++counters.invalid;
                return originalMask;
            }
            copvr::occlusion::Box box;
            const double magnitude = std::max({std::abs(double(bounds.vMin.x)), std::abs(double(bounds.vMin.y)),
                std::abs(double(bounds.vMin.z)), std::abs(double(bounds.vMax.x)),
                std::abs(double(bounds.vMax.y)), std::abs(double(bounds.vMax.z))});
            const double padding = .02 + 32. * std::numeric_limits<float>::epsilon() * magnitude;
            // Compiled bounds are already in world space. Inflate them for
            // native vertex/metadata quantization and float rounding; this can
            // only weaken culling. Never apply the tree transform a second time.
            box.minimum = {double(bounds.vMin.x) - padding, double(bounds.vMin.y) - padding, double(bounds.vMin.z) - padding};
            box.maximum = {double(bounds.vMax.x) + padding, double(bounds.vMax.y) + padding, double(bounds.vMax.z) + padding};
            const double start = copvr::profileClockMs();
            for (unsigned eye = 0; eye < 2; ++eye)
            {
                if (!(readyMask_ & (1u << eye))) continue;
                ++counters.queries;
                if (!raster_[eye].visible(box)) visibleMask &= ~(1u << eye);
            }
            counters.queryMs += copvr::profileClockMs() - start;
            if (entry) *entry = {visual, epoch_, visibleMask};
        }
        const unsigned result = originalMask & visibleMask;
        if ((originalMask & 1u) && !(result & 1u)) ++counters.rejectedLeft;
        if ((originalMask & 2u) && !(result & 2u)) ++counters.rejectedRight;
        if (result != originalMask)
        {
            if (!result) ++counters.drawsHidden;
            else ++counters.drawsTrimmed;
        }
        return result;
    }
    void end()
    {
        if (!copvr::profileDetailedFrame(frame_)) return;
        char text[2048];
        const auto& left = raster_[0].stats;
        const auto& right = raster_[1].stats;
        std::snprintf(text, sizeof(text),
            "frame=%u generation=%llu ready=%u triangles=%zu candidates=%llu supported=%llu unsupported=%llu invalid=%llu stale=%llu cache_hits=%llu queries=%llu rejected_left=%llu rejected_right=%llu hidden=%llu trimmed=%llu copy_ms=%.6f build_ms=%.6f build0_ms=%.6f build1_ms=%.6f query_ms=%.6f tested0=%llu tested1=%llu accepted0=%llu accepted1=%llu cells0=%llu cells1=%llu covered0=%llu covered1=%llu exhausted0=%u exhausted1=%u pos_x=%.6f pos_y=%.6f pos_z=%.6f dir_x=%.6f dir_y=%.6f dir_z=%.6f",
            frame_, static_cast<unsigned long long>(generation_), readyMask_, counters.sourceTriangles,
            static_cast<unsigned long long>(counters.candidates), static_cast<unsigned long long>(counters.supported),
            static_cast<unsigned long long>(counters.unsupported), static_cast<unsigned long long>(counters.invalid),
            static_cast<unsigned long long>(counters.stale), static_cast<unsigned long long>(counters.cacheHits),
            static_cast<unsigned long long>(counters.queries), static_cast<unsigned long long>(counters.rejectedLeft),
            static_cast<unsigned long long>(counters.rejectedRight), static_cast<unsigned long long>(counters.drawsHidden),
            static_cast<unsigned long long>(counters.drawsTrimmed), counters.copyMs, counters.buildMs,
            counters.buildEyeMs[0], counters.buildEyeMs[1], counters.queryMs,
            static_cast<unsigned long long>(left.testedTriangles), static_cast<unsigned long long>(right.testedTriangles),
            static_cast<unsigned long long>(left.acceptedTriangles), static_cast<unsigned long long>(right.acceptedTriangles),
            static_cast<unsigned long long>(left.cellTests), static_cast<unsigned long long>(right.cellTests),
            static_cast<unsigned long long>(left.coveredCells), static_cast<unsigned long long>(right.coveredCells),
            unsigned(left.budgetExhausted), unsigned(right.budgetExhausted),
            cameras_[0].position.x, cameras_[0].position.y, cameras_[0].position.z,
            cameras_[0].direction.x, cameras_[0].direction.y, cameras_[0].direction.z);
        copvr::profileEvent("optimization", "stereo_occlusion", text);
    }
} stereoOcclusion;
