#pragma once

#include <algorithm>

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Follows the Omarchy theme live: its whole palette, whether it is light or
// dark, Hyprland's window rounding as radius, and the desktop's text size.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    // The one corner every box in Paper shares: dialogs, menus, fields,
    // buttons, selected rows and thumbnails. It follows the desktop's
    // rounding, kept between 6 and 10 so a box never looks square or soft.
    Q_PROPERTY(int corner READ corner NOTIFY changed)
    // The desktop's text size in px, as `omarchy display text size` sets it
    // (12 by default). Paper is mostly text, so all of its type scales from it.
    Q_PROPERTY(int textSize READ textSize NOTIFY changed)
    // "desktop" to look as the Omarchy theme does, or "light" or "dark" when
    // the user has picked the other (D). Kept between runs.
    Q_PROPERTY(QString appearance READ appearance NOTIFY changed)
    // False when Hyprland's animations are off: Paper's own motion is then
    // instant too, while drags still follow the fingers.
    Q_PROPERTY(bool motion READ motion NOTIFY changed)

public:
    // Tests pass a temp directory, a fake hyprctl, and their own event socket.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    QColor accent() const { return color("accent"); }
    QColor accentForeground() const;
    QColor background() const { return color("background"); }
    QColor foreground() const { return color("foreground"); }
    QVariantMap colors() const;
    bool light() const { return m_light; }
    int radius() const { return m_radius; }
    int corner() const { return std::clamp(m_radius, 6, 10); }
    int textSize() const { return m_textSize; }
    QString appearance() const { return m_appearance; }
    bool motion() const { return m_motion; }
    // An animation's duration: as given, or none when motion is off.
    Q_INVOKABLE int ms(int duration) const { return m_motion ? duration : 0; }
    // Light if it is dark, dark if it is light. Back at the desktop's own,
    // it follows the desktop again.
    Q_INVOKABLE void toggleAppearance();

    // The foreground at `strength` over `surface` (the background when
    // invalid; a translucent one is laid on the background first), made
    // stronger where needed to keep `contrast` against it: 4.5 for text,
    // 3 for controls. Quiet text stays quiet without fading out on a light
    // theme or a selected row.
    // `color` where it already keeps `contrast` against `surface`; the
    // foreground, nearly full, where it doesn't (a pale accent on light).
    Q_INVOKABLE QColor legible(const QColor &color, const QColor &surface = {}, qreal contrast = 4.5) const;
    Q_INVOKABLE QColor quiet(qreal strength, const QColor &surface = {}, qreal contrast = 4.5) const;

    // `base-size` under `[font]` in a shell.toml, or 0 when it isn't set.
    static int readBaseSize(const QString &path);

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);

signals:
    void changed();

private:
    QColor color(const QString &key) const;
    void reload();
    // Lays the appearance over the desktop's palette; `changed` is emitted
    // when anything differs, or when `force` says the text size did.
    void apply(bool force = false);
    void refreshRounding();
    void askNext();

    QString m_directory;
    QString m_shellConfig;
    int m_textSize = 12;
    QString m_settingsFile;
    QString m_appearance = "desktop";
    // The Omarchy theme's palette as read, and the one shown.
    QHash<QString, QColor> m_desktopColors;
    bool m_desktopLight = false;
    QHash<QString, QColor> m_colors;
    bool m_light = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    bool m_motion = true;
    // The Hyprland options still to ask for in this round, one at a time.
    QStringList m_asking;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
};
