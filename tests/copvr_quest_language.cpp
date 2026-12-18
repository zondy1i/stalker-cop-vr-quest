#include "../src/copvr/quest_language.hpp"
#include <cassert>
#include <string>

int main() {
    using namespace copvr::language;
    auto all = [](const std::string&) { return true; };
    auto none = [](const std::string&) { return false; };
    auto russianOnly = [](const std::string& path) { return path.find("text/rus/") == 0; };
    auto englishOnly = [](const std::string& path) { return path.find("text/eng/") == 0; };
    assert(!requested("-copvr"));
    assert(!text(nullptr, all));
    assert(!text("eng", none));
    assert(std::string(text(requested("-copvr -copvr_lang_eng"), all)) == "eng");
    assert(std::string(text(requested("-copvr -copvr_lang_rus"), all)) == "rus");
    assert(std::string(text("rus", englishOnly)) == "eng");
    assert(std::string(text("eng", russianOnly)) == "rus");

    std::string root = "/sdcard/Call of Pripyat/localization/";
    assert(!skipVoice(nullptr, root + "xrussian.db", all));
    assert(!skipVoice("eng", root + "xrussian.db", none));
    assert(!skipVoice("eng", root + "xenglish.db", all));
    assert(!skipVoice("eng", root + "base_sounds.db", all));
    assert(!skipVoice("rus", root + "xrussian.db", all));
    assert(skipVoice("rus", root + "xenglish.db", all));
    assert(skipVoice("eng", root + "xrussian.db", [&](const std::string& path) {
        return path == root + "xenglish.db";
    }));
}
