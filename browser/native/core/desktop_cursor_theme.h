#pragma once

#include <QObject>
#include <QString>

class QDBusVariant;

namespace dalinira::core {

// The desktop's pointer theme as GTK applications of this session see it.
// The Gecko host draws the page's pointer with GTK from a private home that
// cannot see the user's settings, so DaliNira reads them here and passes them
// on (GeckoHostProcess::Config::cursorTheme, GeckoBackend::setCursorTheme).
class DesktopCursorTheme : public QObject {
  Q_OBJECT

 public:
  struct Value {
    QString theme;  // empty: unknown (GTK keeps its default)
    int size = 0;   // 0: the theme's default size
  };

  // The desktop portal (org.freedesktop.portal.Settings, the session's own
  // answer whatever XDG_CONFIG_HOME this process has: npm start points it at
  // the developer profile), else GSettings org.gnome.desktop.interface, else
  // the session's XCURSOR_THEME / XCURSOR_SIZE.
  static Value read();

  explicit DesktopCursorTheme(QObject *parent = nullptr);
  // Reads the current value (read()) and listens to the portal's
  // SettingChanged; false without a session bus or portal.
  bool watch();
  Value current() const { return current_; }

 signals:
  void changed(const QString &theme, int size);

 private slots:
  void onSettingChanged(const QString &nameSpace, const QString &key, const QDBusVariant &value);

 private:
  Value current_;
};

}  // namespace dalinira::core
