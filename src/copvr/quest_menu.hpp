#pragma once
#include <cstring>

namespace copvr::menu
{
struct Labels
{
    const char* locale;
    const char* exitGame;
    const char* mainMenu;
};

// CoP bitmap fonts take single-byte text: CP1251 (rus/ukr), CP1250
// (cze/pol) and CP1252 (western). Keep these in the APK even when
// the game directory still contains a desktop menu or an older script.
inline Labels labels(const char* locale)
{
    static constexpr Labels translations[] = {
        {"rus", "\302\373\365\356\344 \350\347 \350\343\360\373", "\302 \343\353\340\342\355\356\345 \354\345\355\376"}, // Выход из игры / В главное меню
        {"ukr", "\302\350\365\263\344 \263\347 \343\360\350", "\304\356 \343\356\353\356\342\355\356\343\356 \354\345\355\376"}, // Вихід із гри / До головного меню
        {"eng", "Exit Game", "Main Menu"},
        {"cze", "Ukon\350it hru", "Hlavn\355 menu"}, // Ukončit hru / Hlavní menu
        {"fra", "Quitter le jeu", "Menu principal"},
        {"ger", "Spiel beenden", "Hauptmen\374"}, // Spiel beenden / Hauptmenü
        {"ita", "Esci dal gioco", "Menu principale"},
        {"pol", "Wyjd\237 z gry", "Menu g\263\363wne"}, // Wyjdź z gry / Menu główne
        {"spa", "Salir del juego", "Men\372 principal"}, // Salir del juego / Menú principal
    };
    if (locale)
        for (const auto& entry : translations)
            if (std::strcmp(locale, entry.locale) == 0)
                return entry;
    return {"eng", "Exit Game", "Main Menu"};
}

inline bool exitButton(const char* name)
{
    return name && std::strcmp(name, "btn_quit") == 0;
}

inline const char* caption(const char* name, const char* id, const char* locale)
{
    if (exitButton(name))
        return labels(locale).exitGame;
    // The single-player disconnect action only returns to the main menu.
    // Multiplayer uses the same button name with its own disconnect label.
    if (name && id && std::strcmp(name, "btn_quit_to_mm") == 0 && std::strcmp(id, "ui_mm_quit_game") == 0)
        return labels(locale).mainMenu;
    return nullptr;
}
}
