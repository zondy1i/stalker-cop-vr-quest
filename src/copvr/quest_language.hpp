#pragma once
#include <cstring>
#include <string>

namespace copvr::language {
inline const char* requested(const char* args) {
    if (std::strstr(args, "-copvr_lang_rus")) return "rus";
    if (std::strstr(args, "-copvr_lang_eng")) return "eng";
    return nullptr;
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

// Mount just one of the two overlapping CoP voice packs when both exist.
template<class Readable>
inline bool skipVoice(const char* preferred, const std::string& path, Readable readable) {
    if (!preferred) return false;
    const bool russian = std::strcmp(preferred, "rus") == 0;
    const char* alternate = russian ? "localization/xenglish.db" : "localization/xrussian.db";
    const auto offset = path.rfind(alternate);
    if (offset == std::string::npos || (offset && path[offset - 1] != '/') ||
        offset + std::strlen(alternate) != path.size()) return false;
    return readable(path.substr(0, offset) + (russian ? "localization/xrussian.db" : "localization/xenglish.db"));
}
}
