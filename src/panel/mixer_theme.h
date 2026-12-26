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
    bool highContrast = false;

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
            {"Carbon Dark", {"#000000", "#151515", "#8f8f8f", "#303030", "#080808", "#292929"},
             "#969696", "#bdbdbd", "#303030", "#a0a0a0", "#e9a346", "#ff594d", "#bfbfbf", "#bf5956",
             "#101010", "#020202", "#646464", QColor(0, 0, 0, 65), true}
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
        const double lowDb = highContrast ? -60. : -30.;
        const double midDb = highContrast ? -10. : -14.;
        const double highDb = highContrast ? -3. : -7.;
        if (db <= lowDb)
            return low;
        if (db <= midDb)
            return mix(low, mid, (db - lowDb) / (midDb - lowDb));
        if (db <= highDb)
            return mix(mid, high, (db - midDb) / (highDb - midDb));
        return mix(high, hot, std::min(1., (db - highDb) / -highDb));
    }

  private:
    inline static const MixerTheme *selected = nullptr;
};

inline const MixerTheme &mixerTheme() {
    return MixerTheme::current();
}
