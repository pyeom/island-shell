#include "core/configdata.h"

#include <QTest>

using namespace island;

class TestConfigData : public QObject {
    Q_OBJECT

private slots:
    void emptyGivesDefaults() {
        std::vector<std::string> errors;
        const auto cfg = parseConfig("", errors);
        QVERIFY(errors.empty());
        QCOMPARE(cfg.island.compactWidth, 190);
        QCOMPARE(cfg.island.exclusiveZone, 44);
        QVERIFY(cfg.animations == AnimationMode::Full);
        QCOMPARE(cfg.theme.style, std::string("black"));
    }

    void readsValues() {
        std::vector<std::string> errors;
        const auto cfg = parseConfig(R"(
[island]
compact_width = 220
exclusive_zone = 50

[animations]
mode = "reduced"

[theme]
source = "pywal"
style = "blur"
blur_opacity = 0.4

[clock]
format = "hh:mm AP"
)",
                                     errors);
        QVERIFY2(errors.empty(), errors.empty() ? "" : errors.front().c_str());
        QCOMPARE(cfg.island.compactWidth, 220);
        QCOMPARE(cfg.island.exclusiveZone, 50);
        QVERIFY(cfg.animations == AnimationMode::Reduced);
        QCOMPARE(cfg.theme.source, std::string("pywal"));
        QCOMPARE(cfg.theme.style, std::string("blur"));
        QCOMPARE(cfg.theme.blurOpacity, 0.4);
        QCOMPARE(cfg.clock.format, std::string("hh:mm AP"));
    }

    void gameMode() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QVERIFY(cfg.gameMode.automatic);
        QCOMPARE(cfg.gameMode.classes.size(), size_t(3));
        cfg = parseConfig(R"(
[game_mode]
auto = false
classes = ["wow*"]
)", errors);
        QVERIFY(errors.empty());
        QVERIFY(!cfg.gameMode.automatic);
        QCOMPARE(cfg.gameMode.classes, std::vector<std::string>{"wow*"});
    }

    void syntaxErrorKeepsDefaults() {
        std::vector<std::string> errors;
        const auto cfg = parseConfig("[island\ncompact_width = 3", errors);
        QCOMPARE(errors.size(), size_t(1));
        QVERIFY(errors.front().starts_with("line 1"));
        QCOMPARE(cfg.island.compactWidth, 190);
    }

    void invalidValuesAreReported() {
        std::vector<std::string> errors;
        const auto cfg = parseConfig(R"(
[island]
compact_width = "wide"
compact_height = 5000
[animations]
mode = "bouncy"
)",
                                     errors);
        QCOMPARE(errors.size(), size_t(3));
        QCOMPARE(cfg.island.compactWidth, 190);
        QCOMPARE(cfg.island.compactHeight, 36);
        QVERIFY(cfg.animations == AnimationMode::Full);
    }

    // The surface never resizes during animation, so it must hold the
    // largest island state.
    void surfaceGrowsToFitIsland() {
        std::vector<std::string> errors;
        const auto cfg = parseConfig(R"(
[island]
expanded_width = 800
surface_width = 600
)",
                                     errors);
        QCOMPARE(errors.size(), size_t(1));
        QCOMPARE(cfg.island.surfaceWidth, 800);
    }

    void notificationRules() {
        std::vector<std::string> errors;
        const auto cfg = parseConfig(R"(
[notifications]
timeout = 8000
rules = [
  { app = "discord", mute = true },
  { app = "*spotify*", no_popup = true, urgency = "low" },
  { mute = true },
]
)",
                                     errors);
        QCOMPARE(errors.size(), size_t(1)); // the rule without "app"
        QCOMPARE(cfg.notifications.timeout, 8000);
        QCOMPARE(cfg.notifications.rules.size(), size_t(2));
        QVERIFY(cfg.notifications.rules[0].mute);
        QVERIFY(cfg.notifications.rules[1].noPopup);
        QCOMPARE(cfg.notifications.rules[1].urgency, 0);
    }

    void calendar() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QCOMPARE(cfg.calendar.paths.size(), size_t(2)); // defaults
        cfg = parseConfig(R"(
[calendar]
paths = ["~/cal", 3]
days = 30
reminder_minutes = 5
)",
                          errors);
        QCOMPARE(errors.size(), size_t(1)); // the 3
        QCOMPARE(cfg.calendar.paths.size(), size_t(1));
        QCOMPARE(cfg.calendar.paths[0], std::string("~/cal"));
        QCOMPARE(cfg.calendar.days, 30);
        QCOMPARE(cfg.calendar.reminderMinutes, 5);
        QCOMPARE(cfg.calendar.googleInterval, 10);
        QVERIFY(cfg.calendar.googleHidden.empty());

        errors.clear();
        cfg = parseConfig("[calendar]\ngoogle_interval = 0\ngoogle_hidden = [\"a@group.calendar.google.com\"]\n", errors);
        QVERIFY(errors.empty());
        QCOMPARE(cfg.calendar.googleInterval, 0);
        QCOMPARE(cfg.calendar.googleHidden.size(), size_t(1));
        cfg = parseConfig("[calendar]\ngoogle_hidden = \"x\"\n", errors);
        QCOMPARE(errors.size(), size_t(1));
    }

    void searchEngine() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QCOMPARE(cfg.launcher.searchEngine, std::string("duckduckgo"));
        QCOMPARE(cfg.launcher.searchUrl, std::string("https://duckduckgo.com/?q=%s"));

        cfg = parseConfig("[launcher]\nsearch_engine = \"google\"\nsearch_url = \"\"\n", errors);
        QVERIFY(errors.empty());
        QCOMPARE(cfg.launcher.searchUrl, std::string("https://www.google.com/search?q=%s"));

        cfg = parseConfig("[launcher]\nsearch_engine = \"custom\"\nsearch_url = \"https://s.example/?q=%s\"\n", errors);
        QCOMPARE(cfg.launcher.searchUrl, std::string("https://s.example/?q=%s"));

        // An older config with only its own search_url keeps it.
        cfg = parseConfig("[launcher]\nsearch_url = \"https://s.example/?q=%s\"\n", errors);
        QCOMPARE(cfg.launcher.searchEngine, std::string("custom"));
        QCOMPARE(cfg.launcher.searchUrl, std::string("https://s.example/?q=%s"));
        QVERIFY(errors.empty());

        cfg = parseConfig("[launcher]\nsearch_engine = \"custom\"\nsearch_url = \"https://s.example/\"\n", errors);
        QCOMPARE(errors.size(), size_t(1));
        QCOMPARE(cfg.launcher.searchUrl, std::string("https://duckduckgo.com/?q=%s"));
    }

    void keybinds() {
        std::vector<std::string> errors;
        QVERIFY(parseConfig("", errors).keybinds.empty());
        auto cfg = parseConfig(R"(
[keybinds]
launcher = "super+r"
power = "ALT + TAB"
quick_settings = ""
media = "SUPER + R"
wallpaper = "HYPER + W"
nope = "SUPER + N"
dnd = 3
)", errors);
        QCOMPARE(cfg.keybinds.size(), 2u);
        QCOMPARE(cfg.keybinds[0].action, std::string("launcher"));
        QCOMPARE(cfg.keybinds[0].keys, std::string("SUPER + R"));
        QCOMPARE(cfg.keybinds[1].keys, std::string("ALT + Tab"));
        QCOMPARE(errors.size(), 4u);
        const auto has = [&](std::string_view text) {
            return std::ranges::any_of(errors, [&](const std::string& e) { return e.find(text) != std::string::npos; });
        };
        QVERIFY(has("keybinds.media: SUPER + R is already used by keybinds.launcher"));
        QVERIFY(has("keybinds.wallpaper: unknown modifier"));
        QVERIFY(has("keybinds.nope: unknown action"));
        QVERIFY(has("keybinds.dnd: expected a string"));
    }

    void privacyAndPriorities() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QVERIFY(cfg.privacy.microphone && cfg.privacy.camera && cfg.privacy.screen);
        QVERIFY(cfg.priorities.empty());
        cfg = parseConfig(R"(
[privacy]
microphone = false
screen = "no"

[priorities]
privacy = 30
live = 65
battery-low = 99
tray = -1
media = 150
rain = "high"
)", errors);
        QVERIFY(!cfg.privacy.microphone);
        QVERIFY(cfg.privacy.camera);
        QVERIFY(cfg.privacy.screen); // invalid value keeps the default
        QCOMPARE(cfg.priorities.size(), 4u);
        QCOMPARE(cfg.priorities.at("privacy"), 30);
        QCOMPARE(cfg.priorities.at("tray"), -1);
        QCOMPARE(cfg.priorities.at("live"), 65);
        QCOMPARE(cfg.priorities.at("battery-low"), 99);
        QCOMPARE(errors.size(), 3u); // screen, media out of range, rain not a number
    }

    void live() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QVERIFY(cfg.live.enabled);
        cfg = parseConfig("[live]\nenabled = false\n", errors);
        QVERIFY(errors.empty());
        QVERIFY(!cfg.live.enabled);
        QVERIFY(cfg.live.downloads); // the sources keep their own switches
    }

    void tray() {
        std::vector<std::string> errors;
        QVERIFY(parseConfig("", errors).tray.alerts);
        QVERIFY(!parseConfig("[tray]\nalerts = false\n", errors).tray.alerts);
        QVERIFY(errors.empty());
    }

    void wallpaper() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QCOMPARE(cfg.wallpaper.backend, std::string("auto"));
        QVERIFY(cfg.wallpaper.pywal);

        cfg = parseConfig("[wallpaper]\nbackend = \"awww\"\nbackend_args = \"--transition-type grow\"\n"
                          "pywal = false\n",
                          errors);
        QVERIFY(errors.empty());
        QCOMPARE(cfg.wallpaper.backend, std::string("awww"));
        QCOMPARE(cfg.wallpaper.backendArgs, std::string("--transition-type grow"));
        QVERIFY(!cfg.wallpaper.pywal);

        cfg = parseConfig("[wallpaper]\nbackend = \"feh\"\npywal = \"yes\"\n", errors);
        QCOMPARE(errors.size(), size_t(2));
        QCOMPARE(cfg.wallpaper.backend, std::string("auto"));
        QVERIFY(cfg.wallpaper.pywal);
    }

    void timerAndUpdates() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QVERIFY(cfg.timer.sound.empty());
        QCOMPARE(cfg.timer.volume, 1.0);
        QCOMPARE(cfg.updates.interval, 60);
        QCOMPARE(cfg.updates.manager, std::string("auto"));
        cfg = parseConfig(R"(
            [timer]
            sound = "/usr/share/sounds/freedesktop/stereo/bell.oga"
            volume = 0.4
            [updates]
            manager = "yay"
            command = "paru -Syu --noconfirm"
            interval = 0
        )",
                          errors);
        QVERIFY(errors.empty());
        QCOMPARE(cfg.timer.sound, std::string("/usr/share/sounds/freedesktop/stereo/bell.oga"));
        QCOMPARE(cfg.timer.volume, 0.4);
        QCOMPARE(cfg.updates.command, std::string("paru -Syu --noconfirm"));
        QCOMPARE(cfg.updates.interval, 0);
        QCOMPARE(cfg.updates.manager, std::string("yay"));
        parseConfig("[timer]\nvolume = 3.0\n[updates]\nmanager = \"apt\"\n", errors);
        QCOMPARE(errors.size(), size_t(2));
    }

    void powerModes() {
        std::vector<std::string> errors;
        auto cfg = parseConfig("", errors);
        QCOMPARE(cfg.powerModes.size(), size_t(3));
        QCOMPARE(cfg.powerModes["power-saver"].hyprBlur, std::string("off"));
        QCOMPARE(cfg.powerModes["power-saver"].islandAnimations, std::string("off"));
        QCOMPARE(cfg.powerModes["balanced"].hyprBlur, std::string("keep"));
        QCOMPARE(cfg.powerModes["performance"].hyprShadows, std::string("off"));
        QCOMPARE(cfg.powerModes["performance"].hyprAnimations, std::string("keep"));
        cfg = parseConfig(R"(
            [power_modes.performance]
            hyprland_animations = "off"
            island_animations = "reduced"
            commands = ["notify-send fast"]
            [power_modes.power-saver]
            hyprland_blur = "keep"
        )",
                          errors);
        QVERIFY2(errors.empty(), errors.empty() ? "" : errors.front().c_str());
        QCOMPARE(cfg.powerModes["performance"].hyprAnimations, std::string("off"));
        QCOMPARE(cfg.powerModes["performance"].hyprBlur, std::string("off")); // default kept
        QCOMPARE(cfg.powerModes["performance"].islandAnimations, std::string("reduced"));
        QCOMPARE(cfg.powerModes["performance"].commands, std::vector<std::string>{"notify-send fast"});
        QCOMPARE(cfg.powerModes["power-saver"].hyprBlur, std::string("keep"));
        parseConfig("[power_modes.turbo]\nhyprland_blur = \"off\"\n[power_modes.balanced]\nhyprland_blur = \"maybe\"\n", errors);
        QCOMPARE(errors.size(), size_t(2));
    }

    void rawKeepsUnknownSections() {
        std::vector<std::string> errors;
        const auto cfg = parseConfig("[activities.weather]\ncity = \"Santiago\"\n", errors);
        QVERIFY(errors.empty());
        QCOMPARE(cfg.raw.at_path("activities.weather.city").value_or(std::string()),
                 std::string("Santiago"));
    }
};

QTEST_APPLESS_MAIN(TestConfigData)
#include "tst_configdata.moc"
