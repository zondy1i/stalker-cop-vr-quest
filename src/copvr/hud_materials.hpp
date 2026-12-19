#pragma once

// Keep exactly one owning handle per shader/texture pair, including the
// normal on-demand path when there was no precache or a resource was reset.
// The two screens share a program, but never a texture handle.
namespace copvr {
template<class Shader>
struct HudMaterials {
    static Shader& watch() {
        static Shader s;
        if (!s->inited()) s->create("copvr_watch", "$null");
        return s;
    }
    static Shader& glass() {
        static Shader s;
        if (!s->inited()) s->create("copvr_watch_ui", "$null");
        return s;
    }
    static Shader& oled() {
        static Shader s;
        if (!s->inited()) s->create("copvr_wrist", "$user$copvr_watch_oled");
        return s;
    }
    static Shader& pda() {
        static Shader s;
        if (!s->inited()) s->create("copvr_wrist", "$user$copvr_wrist1");
        return s;
    }
    static Shader& zones() {
        static Shader s;
        if (!s->inited()) s->create("copvr_zones", "$null");
        return s;
    }
};
}
