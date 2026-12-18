#pragma once
#if defined(COPVR_PGO_CAPTURE) && defined(__ANDROID__)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
extern "C" void __llvm_profile_set_filename(const char*);
extern "C" int __llvm_profile_write_file(void);
namespace copvr {
inline void dumpCompilerProfile(std::uint64_t frame)
{
    if (!frame || frame % 1200) return;
    const char* directory = std::getenv("COPVR_PROFILE_DIR");
    // Training only on an isolated benchmark profile. Never write into saves.
    if (!directory || !std::strstr(directory, "/_copvr_benchmarks/")) return;
    char filename[1024];
    const int size = std::snprintf(filename, sizeof(filename), "%s/compiler_%llu.profraw",
        directory, static_cast<unsigned long long>(frame));
    if (size <= 0 || size >= int(sizeof(filename))) return;
    // Independent cumulative snapshots: merge only the LAST one per run.
    // Do not reset counters while audio/worker threads are instrumented.
    __llvm_profile_set_filename(filename);
    const int result = __llvm_profile_write_file();
    std::fprintf(stderr, "CoPVR PGO snapshot frame=%llu result=%d\n",
        static_cast<unsigned long long>(frame), result);
}
}
#else
namespace copvr { inline void dumpCompilerProfile(unsigned long long) {} }
#endif
