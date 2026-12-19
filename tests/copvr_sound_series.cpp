#include "../src/copvr/common_theme.hpp"
#include "../src/copvr/sound_series.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <string>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "failed %d: %s\n", __LINE__, #x); std::abort(); } } while (false)

namespace
{
struct Actor
{
    std::string voice = "private\\";
    unsigned switches{}, normal{}, combat{};
    bool fail{};
    const char* sound_prefix() const { return voice.c_str(); }
    void sound_prefix(const char* v) { voice = v; ++switches; }
    unsigned add_sound(const char* clip, unsigned n, unsigned type, unsigned priority, unsigned mask, unsigned id)
    {
        CHECK(voice == "characters_voice\\" && std::string(clip) == "sound");
        CHECK(n == 64 && type == 3 && priority == 2 && mask == 1 && id == 7);
        ++normal;
        if (fail)
            throw 7;
        return 12;
    }
    unsigned add_combat_sound(const char* clip, unsigned n, unsigned type, unsigned p, unsigned mask, unsigned id, const char* bone)
    {
        CHECK(std::string(bone) == "bip01_head");
        ++combat;
        return add_sound(clip, n, type, p, mask, id);
    }
};
}

int main()
{
    using namespace copvr::npc_audio;
    std::set<std::string> files;
    const auto scan = [&](SoundSeries& result) {
        return result.collect("bank", files.lower_bound("bank"), files.end(),
            [](const std::string& path) { return path.c_str(); });
    };
    SoundSeries result;
    std::mt19937 random(6524);
    for (unsigned trial = 0; trial != 256; ++trial)
    {
        files = { "ban", "bank", "bank001.ogg", "bank.OGG", "bank11.ogg.bak", "bank127",
            "bank2.OGG", "bank-1.ogg", "bank_1.ogg", "bank.wav", "bank999999999999999999.ogg", "banner" };
        if (trial % 2)
            files.insert("bank.ogg");
        for (unsigned i = 0; i != 135; ++i)
            if (trial % 7 == 0 || random() % 3 == 0)
                files.insert("bank" + std::to_string(i) + ".ogg");
        CHECK(scan(result));
        CHECK(result.plain == (files.count("bank.ogg") != 0));
        for (unsigned i = 0; i != 135; ++i)
            CHECK(result.has(i) == (i < result.limit && files.count("bank" + std::to_string(i) + ".ogg") != 0));
    }
    files = { "bank1.ogg" };
    CHECK(scan(result) && !result.plain && result.has(1) && !result.has(2));
    files.clear();
    for (unsigned i = 0; i != 301; ++i)
        files.insert("bank" + std::to_string(i) + ".ogg");
    CHECK(!scan(result) && result.has(1) && !result.has(2));
    files.clear();
    CHECK(scan(result) && !result.has(1));

    Actor actor;
    for (bool combat : {false, true})
    {
        actor.fail = false;
        CHECK(addCommon<std::string>(&actor, "sound", 64, 3u, 7, combat) == 12);
        CHECK(actor.voice == "private\\");
        actor.fail = true;
        try
        {
            addCommon<std::string>(&actor, "sound", 64, 3u, 7, combat);
            CHECK(false);
        }
        catch (int value)
        {
            CHECK(value == 7 && actor.voice == "private\\");
        }
    }
    CHECK(actor.switches == 8 && actor.normal == 4 && actor.combat == 2);
    std::puts("Sound series and common bank registration passed.");
}
