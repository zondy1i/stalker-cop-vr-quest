#include "../src/copvr/quest_menu.hpp"
#include <cassert>
#include <string_view>

int main()
{
    using namespace copvr::menu;
    using namespace std::literals;
    for (const auto* lang : {"eng", "rus", "ukr", "cze", "fra", "ger", "ita", "pol", "spa"})
    {
        const auto text = labels(lang);
        assert(std::string_view(text.locale) == lang);
        const std::string_view quit = caption("btn_quit", "ui_mm_quit2windows", lang);
        const std::string_view back = caption("btn_quit_to_mm", "ui_mm_quit_game", lang);
        assert(quit == text.exitGame && back == text.mainMenu);
        assert(!quit.empty() && !back.empty() && quit != back);
        assert(quit.find("Windows") == std::string_view::npos);
        assert(!caption("btn_quit_to_mm", "ui_mm_disconnect", lang));
        assert(!caption("btn_save", "ui_mm_save_game", lang));
    }
    assert(exitButton("btn_quit"));
    assert(!exitButton(nullptr));
    assert(!exitButton("btn_quit_to_mm"));
    assert(!exitButton("btn_ret"));
    assert(!exitButton("btn_quit_custom"));
    assert(labels("unknown").exitGame == "Exit Game"sv);
    assert(labels(nullptr).exitGame == "Exit Game"sv);
}
