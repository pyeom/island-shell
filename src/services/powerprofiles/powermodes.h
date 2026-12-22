#pragma once

#include <QObject>
#include <QString>

namespace island {

// What changes with the power profile ([power_modes.<profile>]): Hyprland's
// animations, blur and shadows, the island's own animations, and commands.
// Hyprland options go through HyprOptions, which puts them back when the
// profile no longer wants them (game mode, which wins over power modes,
// changes some of the same ones).
class PowerModes : public QObject {
    Q_OBJECT

public:
    static PowerModes* instance();

private:
    explicit PowerModes(QObject* parent = nullptr);
    void update();
    void apply(bool entering);

    QString m_profile;
};

} // namespace island
