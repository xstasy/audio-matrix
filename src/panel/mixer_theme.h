#pragma once
#include <QColor>
#include <algorithm>
#include <iterator>

// Shared by the painted widgets and Wayland lights. Colors here are sRGB.
struct MixerTheme {
    const char *name;
    struct {
        QColor background, control, slider, checked, field, hover;
    } window;
    QColor accent, icon, low, mid, high, hot, peak, muted;
    QColor panelTop{"#151719"}, panelBase{"#0b0d0e"}, edge{"#535659"};
    QColor capTint{Qt::transparent};

    static const auto &all() {
        // Keep the order stable. The display preferences store the theme index.
        static const MixerTheme themes[] = {
            {"Original", {"#15161a", "#2c2d34", "#817afa", "#504888", "#202128", "#534ccb"},
             "#ffbf21", "#f1f0eb", "#15ff00", "#ddff00", "#ff9a00", "#ff3000", "#ff354c", "#ff4853"},
            {"Tokyo Night", {"#171b2d", "#293554", "#7aa2f7", "#405a90", "#1d243b", "#455589"},
             "#7abaff", "#c0d6ff", "#39daca", "#7aa2f7", "#bb9af7", "#ff8d79", "#ff79a1", "#f7768e"},
            {"Gruvbox", {"#282828", "#504438", "#fabd2f", "#855721", "#3c3836", "#935728"},
             "#fabd2f", "#ebdbb2", "#b8bb26", "#fabd2f", "#fe8019", "#fb4934", "#ff714f", "#fb4934"},
            {"Midnight Violet", {"#100c19", "#2c2041", "#ad7aff", "#553481", "#1e162e", "#66409a"},
             "#c095ff", "#e2d6ff", "#8350ff", "#bd72ff", "#f07add", "#ff557b", "#ffa0dc", "#ff537e",
             "#1c1628", "#0d0a13", "#67557b"},
            {"Carbon Dark", {"#080a0c", "#24292e", "#53d8bb", "#15463f", "#14191d", "#24564f"},
             "#83efd1", "#e1eeeb", "#1abda9", "#8ceba0", "#ffbf53", "#ff6048", "#f0fffa", "#ff5267",
             "#181d20", "#0b0e11", "#454e54", QColor(12, 25, 34, 112)}
        };
        return themes;
    }

    static const MixerTheme &at(int index) {
        return all()[index >= 0 && index < int(std::size(all())) ? index : 0];
    }

    static void select(int index) { selected = &at(index); }
    static const MixerTheme &current() { return selected ? *selected : at(0); }

    QColor meter(double db) const {
        auto mix = [](QColor from, QColor to, double t) {
            auto channel = [t](int a, int b) { return qRound(a + (b - a) * t); };
            return QColor(channel(from.red(), to.red()), channel(from.green(), to.green()),
                          channel(from.blue(), to.blue()));
        };
        if (db <= -30)
            return low;
        if (db <= -14)
            return mix(low, mid, (db + 30) / 16);
        if (db <= -7)
            return mix(mid, high, (db + 14) / 7);
        return mix(high, hot, std::min(1., (db + 7) / 7));
    }

  private:
    inline static const MixerTheme *selected = nullptr;
};

inline const MixerTheme &mixerTheme() {
    return MixerTheme::current();
}
