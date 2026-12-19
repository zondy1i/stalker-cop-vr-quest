#pragma once

// Optional, CPU-only runtime telemetry. The SDK supplies XR_META_performance_metrics
// spec 2; no GL timing queries, graphics-state changes or rendering dependencies.
#include <openxr/openxr.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace copvr {

struct RuntimeMetrics {
    using Log = void (*)(const std::string&);
    using Clock = std::chrono::steady_clock;
    struct Counter { XrPath path; std::string name; };
    bool requested{}, supported{}, available{}, active{}, changedState{}, paceOnly{};
    Log log{};
    PFN_xrEnumeratePerformanceMetricsCounterPathsMETA enumerate{};
    PFN_xrSetPerformanceMetricsStateMETA setState{};
    PFN_xrGetPerformanceMetricsStateMETA getState{};
    PFN_xrQueryPerformanceMetricsCounterMETA query{};
    PFN_xrPathToString pathToString{};
    std::vector<Counter> counters;
    Clock::time_point nextSample{};
    uint64_t sampleNumber{};

    bool request(Log logger) {
        log = logger;
        const char* value = std::getenv("COPVR_XR_PERF_METRICS");
        paceOnly = value && std::strcmp(value, "pace") == 0;
        requested = paceOnly || (value && std::strcmp(value, "1") == 0);
        return requested;
    }
    void reportSupport() const {
        if (log) log("XR_METRICS capability requested=" + std::to_string(requested) +
            " supported=" + std::to_string(supported) +
            " extension_enabled=" + std::to_string(requested && supported));
    }
    template<class T> bool resolve(PFN_xrGetInstanceProcAddr get, XrInstance instance,
                                   const char* name, T& out) {
        PFN_xrVoidFunction function{};
        const auto result = get(instance, name, &function);
        if (XR_FAILED(result) || !function) {
            log(std::string("XR_METRICS unavailable function=") + name + " result=" + std::to_string(result));
            return false;
        }
        out = reinterpret_cast<T>(function);
        return true;
    }
    void initialize(PFN_xrGetInstanceProcAddr get, XrInstance instance) {
        if (!requested || !supported) return;
        if (!resolve(get, instance, "xrEnumeratePerformanceMetricsCounterPathsMETA", enumerate) ||
            !resolve(get, instance, "xrSetPerformanceMetricsStateMETA", setState) ||
            !resolve(get, instance, "xrGetPerformanceMetricsStateMETA", getState) ||
            !resolve(get, instance, "xrQueryPerformanceMetricsCounterMETA", query) ||
            !resolve(get, instance, "xrPathToString", pathToString)) return;
        uint32_t count{};
        auto result = enumerate(instance, 0, &count, nullptr);
        // Bound diagnostic allocation and API work even on an unexpected runtime.
        if (XR_FAILED(result) || count > 256) {
            log("XR_METRICS unavailable enumerate_result=" + std::to_string(result) + " count=" + std::to_string(count));
            return;
        }
        std::vector<XrPath> paths(count);
        if (count) {
            const uint32_t capacity = count;
            result = enumerate(instance, capacity, &count, paths.data());
            if (XR_FAILED(result) || count > capacity) {
                log("XR_METRICS unavailable enumerate_result=" + std::to_string(result));
                return;
            }
            paths.resize(count);
        }
        for (XrPath path : paths) {
            char name[XR_MAX_PATH_LENGTH]{};
            uint32_t length{};
            const auto pathResult = pathToString(instance, path, sizeof(name), &length, name);
            if (XR_FAILED(pathResult) || !length || length > sizeof(name)) {
                log("XR_METRICS path_unavailable result=" + std::to_string(pathResult));
                continue;
            }
            const std::string text(name);
            // Discover rather than assume runtime-specific names. Preserve app and
            // compositor counters, plus device CPU/GPU clocks, levels and load.
            const bool select = text.find("/app/") != std::string::npos ||
                text.find("/compositor/") != std::string::npos ||
                text.find("/application/") != std::string::npos ||
                text.find("cpu") != std::string::npos || text.find("gpu") != std::string::npos;
            if (paceOnly && text!="/perfmetrics_meta/app/cpu_frametime" &&
                text!="/perfmetrics_meta/app/gpu_frametime" && text!="/perfmetrics_meta/device/gpu_utilization" &&
                text!="/perfmetrics_meta/compositor/dropped_frame_count" &&
                text!="/perfmetrics_meta/compositor/spacewarp_mode") continue;
            if (!paceOnly) log("XR_METRICS catalog path=" + text + " selected=" + std::to_string(select));
            if (select) counters.push_back({path, text});
        }
        available = !counters.empty();
        log("XR_METRICS ready counters=" + std::to_string(counters.size()));
    }
    void begin(XrSession session) {
        if (!available || active) return;
        XrPerformanceMetricsStateMETA state{XR_TYPE_PERFORMANCE_METRICS_STATE_META};
        const auto result = getState(session, &state);
        if (XR_FAILED(result)) {
            log("XR_METRICS state_get result=" + std::to_string(result));
            return;
        }
        if (!state.enabled) {
            XrPerformanceMetricsStateMETA enable{XR_TYPE_PERFORMANCE_METRICS_STATE_META};
            enable.enabled = XR_TRUE;
            const auto enableResult = setState(session, &enable);
            if (XR_FAILED(enableResult)) {
                log("XR_METRICS state_enable result=" + std::to_string(enableResult));
                return;
            }
            changedState = true;
        }
        active = true;
        nextSample = Clock::time_point{};
        log("XR_METRICS session enabled=1 changed_by_us=" + std::to_string(changedState));
    }
    static const char* unitName(XrPerformanceMetricsCounterUnitMETA unit) {
        switch (unit) {
        case XR_PERFORMANCE_METRICS_COUNTER_UNIT_GENERIC_META: return "generic";
        case XR_PERFORMANCE_METRICS_COUNTER_UNIT_PERCENTAGE_META: return "percentage";
        case XR_PERFORMANCE_METRICS_COUNTER_UNIT_MILLISECONDS_META: return "ms";
        case XR_PERFORMANCE_METRICS_COUNTER_UNIT_BYTES_META: return "bytes";
        case XR_PERFORMANCE_METRICS_COUNTER_UNIT_HERTZ_META: return "hz";
        default: return "unknown";
        }
    }
    // At most five counter reads at the end of a full pacing window.
    // A runtime sample is not an average over those 180 intervals. Keep
    // unsupported counters distinct from a legitimate zero.
    struct Snapshot {
        double cpuMs{-1.}, gpuMs{-1.}, gpuLoad{-1.}, dropped{-1.}, warpMode{-1.};
    };
    Snapshot snapshot(XrSession session) const {
        Snapshot out;
        if (!paceOnly || !active || !session || !query) return out;
        for (const auto& c : counters) {
            XrPerformanceMetricsCounterMETA v{XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
            if (XR_FAILED(query(session,c.path,&v)) ||
                !(v.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_ANY_VALUE_VALID_BIT_META)) continue;
            const bool validFloat = (v.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META)
                && std::isfinite(v.floatValue) && v.floatValue >= 0;
            const bool validInt = (v.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META)!=0;
            if (v.counterUnit == XR_PERFORMANCE_METRICS_COUNTER_UNIT_MILLISECONDS_META && validFloat) {
                if (c.name=="/perfmetrics_meta/app/cpu_frametime") out.cpuMs=v.floatValue;
                if (c.name=="/perfmetrics_meta/app/gpu_frametime") out.gpuMs=v.floatValue;
            } else if (v.counterUnit == XR_PERFORMANCE_METRICS_COUNTER_UNIT_PERCENTAGE_META && validFloat) {
                if (c.name=="/perfmetrics_meta/device/gpu_utilization") out.gpuLoad=v.floatValue;
            } else if (v.counterUnit == XR_PERFORMANCE_METRICS_COUNTER_UNIT_GENERIC_META && validInt) {
                if (c.name=="/perfmetrics_meta/compositor/dropped_frame_count") out.dropped=v.uintValue;
                if (c.name=="/perfmetrics_meta/compositor/spacewarp_mode") out.warpMode=v.uintValue;
            }
        }
        return out;
    }
    void sample(XrSession session, bool running, bool focused) {
        if (paceOnly || !active || !running || !focused) return;
        const auto now = Clock::now();
        if (now < nextSample) return;
        nextSample = now + std::chrono::seconds(1);
        const auto monotonicUs = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
        const auto sample = ++sampleNumber;
        log("XR_METRICS sample=" + std::to_string(sample) + " monotonic_us=" +
            std::to_string(monotonicUs) + " focused=1 running=1");
        for (const auto& counter : counters) {
            XrPerformanceMetricsCounterMETA value{XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
            const auto result = query(session, counter.path, &value);
            std::string line = "XR_METRICS sample=" + std::to_string(sample) + " path=" + counter.name +
                " result=" + std::to_string(result);
            if (XR_SUCCEEDED(result)) {
                const bool anyValid = (value.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_ANY_VALUE_VALID_BIT_META) != 0;
                const bool uintValid = (value.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META) != 0;
                const bool floatValid = (value.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META) != 0;
                line += " flags=" + std::to_string(value.counterFlags) + " unit=" + unitName(value.counterUnit) +
                    " unit_id=" + std::to_string(value.counterUnit) + " any_valid=" + std::to_string(anyValid) +
                    " uint_valid=" + std::to_string(uintValid) + " float_valid=" + std::to_string(floatValid);
                if (uintValid) line += " uint_value=" + std::to_string(value.uintValue);
                if (floatValid) line += " float_value=" + std::to_string(value.floatValue);
            }
            log(line);
        }
    }
    void end(XrSession session) {
        if (!session) return;
        if (changedState && setState) {
            XrPerformanceMetricsStateMETA restore{XR_TYPE_PERFORMANCE_METRICS_STATE_META};
            restore.enabled = XR_FALSE;
            const auto result = setState(session, &restore);
            log("XR_METRICS restore enabled=0 result=" + std::to_string(result));
            // A failed restore can be retried before session destruction.
            if (XR_SUCCEEDED(result)) changedState = false;
        }
        active = false;
    }
};

} // namespace copvr
