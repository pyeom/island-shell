#include "powermodes.h"

#include "apps.h"
#include "config.h"
#include "hyproptions.h"
#include "powerprofiles.h"

#include <QCoreApplication>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcPowerModes, "island.powermodes")

namespace island {

namespace {

struct HyprOption {
    const char* name;
    std::string PowerModeConfig::*setting;
};

constexpr HyprOption kHyprOptions[] = {
    {"animations:enabled", &PowerModeConfig::hyprAnimations},
    {"decoration:blur:enabled", &PowerModeConfig::hyprBlur},
    {"decoration:shadow:enabled", &PowerModeConfig::hyprShadows},
};

PowerModeConfig modeFor(const QString& profile) {
    const auto& modes = Config::instance()->data().powerModes;
    const auto it = modes.find(profile.toStdString());
    return it == modes.end() ? PowerModeConfig{} : it->second;
}

} // namespace

PowerModes* PowerModes::instance() {
    static auto* p = new PowerModes(QCoreApplication::instance());
    return p;
}

PowerModes::PowerModes(QObject* parent) : QObject(parent) {
    auto* profiles = PowerProfiles::create(nullptr, nullptr);
    connect(profiles, &PowerProfiles::changed, this, &PowerModes::update);
    connect(Config::instance(), &Config::changed, this, [this] { apply(false); });
    update();
}

void PowerModes::update() {
    const auto profile = PowerProfiles::create(nullptr, nullptr)->active();
    if (profile.isEmpty() || profile == m_profile)
        return;
    qCInfo(lcPowerModes).noquote() << "power profile:" << profile;
    m_profile = profile;
    apply(true);
}

void PowerModes::apply(bool entering) {
    if (m_profile.isEmpty())
        return;
    const auto mode = modeFor(m_profile);

    Config::instance()->setAnimationsOverride(
        mode.islandAnimations == "keep" ? QString() : QString::fromStdString(mode.islandAnimations));

    auto* options = HyprOptions::instance();
    for (const auto& option : kHyprOptions) {
        const QString name = QLatin1String(option.name);
        const auto& want = mode.*option.setting;
        if (want == "keep")
            options->clear(HyprOptions::Owner::PowerMode, name);
        else
            options->set(HyprOptions::Owner::PowerMode, name, want == "on");
    }

    if (entering) {
        for (const auto& command : mode.commands)
            Apps::instance()->run(QString::fromStdString(command));
    }
}

} // namespace island
