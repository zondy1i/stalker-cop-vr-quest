#include "../src/copvr/npc_sound_catalog.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "failed %d: %s\n", __LINE__, #x); std::abort(); } } while (false)

namespace
{
using copvr::npc_audio::SoundCatalog;
using copvr::npc_audio::SoundSeries;

struct Vfs
{
    SoundCatalog catalog;
    std::set<std::string> files;
    unsigned scans{};

    void reload(std::set<std::string> next)
    {
        auto guard = SoundCatalog::guard(&catalog, true);
        files.swap(next);
    }
    void add(const std::string& path)
    {
        auto guard = SoundCatalog::guard(&catalog);
        if (files.emplace(path).second)
            catalog.invalidateLocked();
    }
    bool read(const std::string& path, SoundSeries& value)
    {
        auto guard = SoundCatalog::guard(&catalog);
        return catalog.queryLocked(path, value, [&](SoundSeries& item)
        {
            ++scans;
            return item.collect(path.c_str(), files.lower_bound(path), files.end(),
                [](const std::string& file) { return file.c_str(); });
        });
    }
    SoundSeries query(const std::string& path)
    {
        SoundSeries value;
        CHECK(read(path, value));
        return value;
    }
};

void changes()
{
    CHECK(!SoundCatalog::guard(nullptr, true).owns_lock());
    Vfs fs;
    CHECK(!fs.query("a/clip").plain && !fs.query("a/clip").plain && fs.scans == 1);
    fs.add("a/clip.ogg");
    fs.add("a/clip2.ogg");
    fs.add("a/clip127.ogg");
    fs.add("b/clip1.ogg");
    auto a = fs.query("a/clip");
    CHECK(a.plain && a.has(2) && a.has(127) && !a.has(1));
    CHECK(fs.query("a/clip2").plain);
    auto b = fs.query("b/clip");
    CHECK(!b.plain && b.has(1) && !b.has(2));
    unsigned before = fs.scans;
    fs.add("a/clip.ogg"); // In-place content refresh, unchanged names.
    CHECK(fs.query("a/clip").plain && before == fs.scans);
    {
        auto guard = SoundCatalog::guard(&fs.catalog, true);
        fs.files.erase("a/clip2.ogg");
        fs.add("a/clip3.ogg"); // Register can recurse through a directory rescan.
    }
    CHECK(!fs.query("a/clip2").plain && !fs.query("a/clip").has(2) && fs.query("a/clip").has(3));
    fs.reload({"a/clip8.ogg","b/clip.ogg","a/clip4.ogg","a/clip9.ogg"});
    CHECK(!fs.query("a/clip").plain && fs.query("a/clip").has(8) && !fs.query("a/clip").has(3));
    CHECK(fs.query("b/clip").plain && !fs.query("b/clip").has(1));
    fs.reload({});
    CHECK(!fs.query("b/clip").plain && !fs.query("a/clip").has(8));
    for (unsigned i = 0; i < 300; ++i)
        fs.add("clip" + std::to_string(i) + ".ogg");
    before = fs.scans;
    SoundSeries untouched;
    untouched.plain = true;
    CHECK(!fs.read("clip", untouched) && !fs.read("clip", untouched) && untouched.plain && fs.scans == before + 2);
    fs.reload({"clip1.ogg"});
    CHECK(fs.query("clip").has(1));
}

void bounds()
{
    Vfs fs;
    // Force a real hash-bucket collision with different masks.
    std::string keys[2048];
    for (unsigned i = 0; i <= 2048; ++i)
    {
        auto path = "bank_" + std::to_string(i) + "/clip";
        auto& peer = keys[std::hash<std::string_view>{}(path) % 2048];
        if (!peer.empty())
        {
            fs.reload({peer + "1.ogg", path + "2.ogg"});
            CHECK(fs.query(peer).has(1) && fs.query(path).has(2));
            CHECK(!fs.query(peer).has(2) && !fs.query(path).has(1) && fs.scans == 2);
            break;
        }
        peer = path;
    }
    CHECK(fs.scans == 2);
    for (const unsigned length : {0u, 220u})
    {
        const std::string prefix(length, 'p');
        fs.reload({prefix + "1499/clip1.ogg"});
        for (unsigned i = 0; i < 1500; ++i)
            CHECK(fs.query(prefix + std::to_string(i) + "/clip").has(1) == (i == 1499));
        const auto n = fs.scans;
        CHECK(fs.query(prefix + "1499/clip").has(1) && fs.scans == n + 1);
        CHECK(!fs.query(prefix + "0/clip").has(1) && fs.scans == n + 1);
    }
    const std::string oversized(65536, 'q');
    fs.reload({oversized + ".ogg"});
    const auto n = fs.scans;
    CHECK(fs.query(oversized).plain && fs.query(oversized).plain && fs.scans == n + 2);
}

void concurrentReload()
{
    Vfs fs;
    fs.reload({"voice1.ogg"});
    std::atomic<bool> start{false};
    auto reader = [&]
    {
        while (!start.load())
            std::this_thread::yield();
        for (int i = 0; i < 3000; ++i)
        {
            const auto v = fs.query("voice");
            CHECK(v.has(1) != v.has(2));
            CHECK(v.has(2) == v.plain);
        }
    };
    std::thread a(reader), b(reader);
    start = true;
    for (int i = 0; i < 1000; ++i)
        if (i & 1)
            fs.reload({"voice1.ogg"});
        else
            fs.reload({"voice2.ogg", "voice.ogg"});
    a.join();
    b.join();
    CHECK(fs.query("voice").has(1) && !fs.query("voice").plain);
}
}

int main()
{
    changes();
    bounds();
    concurrentReload();
    std::printf("PASS sound catalogue, bound %zu bytes\n", SoundCatalog::capacityBytes);
}
