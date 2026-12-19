#pragma once
#include <cstring>
#include <string>

namespace copvr::language {
inline const char* choice(const char* args, const char* prefix) {
    if (!args) return nullptr;
    auto p = std::strstr(args, prefix);
    if (!p) return nullptr;
    p += std::strlen(prefix);
    for (auto code : {"rus","eng","ukr","pol","ger","fra","spa","ita","cze"})
        if (!std::strncmp(p, code, 3) && (!p[3] || p[3]==' ')) return code;
    return nullptr;
}

inline const char* requested(const char* args) { return choice(args, "-copvr_lang_"); }

inline const char* voice(const char* args) {
    const auto selected = choice(args, "-copvr_voice_");
    return selected ? selected : requested(args);
}

// The patch archive can provide text independently of the voice packs.
// The two loose OpenXRay/VR option files alone do not constitute a translation.
template<class Exists>
inline const char* text(const char* preferred, Exists exists) {
    if (!preferred) return nullptr;
    auto installed = [&](const char* locale) {
        const std::string base = std::string("text/") + locale + "/";
        return exists(base + "ui_st_mm.xml") && exists(base + "ui_st_inventory.xml") &&
               exists(base + "st_dialogs.xml");
    };
    if (installed(preferred)) return preferred;
    const char* other = std::strcmp(preferred, "rus") == 0 ? "eng" : "rus";
    return installed(other) ? other : nullptr;
}

// Only suppress an archive when a complete replacement is readable.
// Ukrainian overlays Russian, and Polish has separate narration and base files.
template<class Readable>
inline bool skipVoice(const char* preferred, const std::string& path, Readable readable) {
    const auto pos = path.rfind("localization/");
    if (!preferred || pos == std::string::npos || (pos && path[pos-1] != '/')) return false;
    const auto name = path.substr(pos + 13);
    const auto dir = path.substr(0, pos + 13);
    const std::string lang(preferred);
    if (name == "xefis_movies.db") return lang=="ger" && readable(dir+"xger_movies.db");
    if (name == "xger_movies.db") return lang!="ger" && readable(dir+"xefis_movies.db");
    struct Track { const char* code; const char* file; };
    static constexpr Track tracks[] = {
        {"rus","xrussian.db"}, {"eng","xenglish.db"}, {"fra","xfrench.db"},
        {"ger","xgerman.db"}, {"ita","xitalian.db"}, {"spa","xspanish.db"},
        {"ukr","xukrainian.db"}, {"pol","xrus_sounds.db"}, {"pol","xxpolish_sounds.db"}
    };
    bool recognized = false, available = false;
    for (const auto& track : tracks) {
        const bool needed = lang == track.code || (lang == "ukr" && !std::strcmp(track.code,"rus"));
        if (name == track.file) {
            if (needed) return false;
            recognized = true;
        }
        if (needed) {
            if (!readable(dir+track.file)) return false;
            available = true;
        }
    }
    return recognized && available;
}
}
