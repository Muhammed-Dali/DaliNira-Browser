#if defined(DALINIRA_HAS_GIO)
// Before any Qt header: GIO's headers use the word `signals`, a Qt macro.
#include <gio/gio.h>
#endif

#include "core/desktop_cursor_theme.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QVariant>

namespace dalinira::core {
namespace {

const QString kPortalService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPortalPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kPortalSettings = QStringLiteral("org.freedesktop.portal.Settings");
const QString kInterfaceNamespace = QStringLiteral("org.gnome.desktop.interface");
const QString kThemeKey = QStringLiteral("cursor-theme");
const QString kSizeKey = QStringLiteral("cursor-size");

QVariant unwrap(QVariant value) {
  while (value.userType() == qMetaTypeId<QDBusVariant>()) value = value.value<QDBusVariant>().variant();
  return value;
}

// One org.gnome.desktop.interface value from the desktop portal.
QVariant readPortal(const QString &key) {
  QDBusMessage call = QDBusMessage::createMethodCall(kPortalService, kPortalPath, kPortalSettings,
                                                     QStringLiteral("ReadOne"));
  call << kInterfaceNamespace << key;
  // Short: this runs on the start-up path, before the first window.
  const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 250);
  if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) return {};
  return unwrap(reply.arguments().constFirst());
}

}  // namespace

DesktopCursorTheme::Value DesktopCursorTheme::read() {
  Value value;
  if (const QVariant theme = readPortal(kThemeKey);
      theme.userType() == QMetaType::QString && !theme.toString().isEmpty()) {
    value.theme = theme.toString();
    const QVariant size = readPortal(kSizeKey);
    value.size = size.userType() == QMetaType::Int ? size.toInt() : 0;
    return value;
  }
#if defined(DALINIRA_HAS_GIO)
  if (GSettingsSchemaSource *source = g_settings_schema_source_get_default()) {
    if (GSettingsSchema *schema = g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", TRUE)) {
      const bool hasTheme = g_settings_schema_has_key(schema, "cursor-theme");
      const bool hasSize = g_settings_schema_has_key(schema, "cursor-size");
      g_settings_schema_unref(schema);
      if (hasTheme) {
        GSettings *settings = g_settings_new("org.gnome.desktop.interface");
        gchar *name = g_settings_get_string(settings, "cursor-theme");
        value.theme = QString::fromUtf8(name);
        g_free(name);
        if (hasSize) value.size = g_settings_get_int(settings, "cursor-size");
        g_object_unref(settings);
      }
    }
  }
#endif
  if (value.theme.isEmpty()) {
    value.theme = qEnvironmentVariable("XCURSOR_THEME");
    value.size = qEnvironmentVariableIntValue("XCURSOR_SIZE");
  }
  return value;
}

DesktopCursorTheme::DesktopCursorTheme(QObject *parent) : QObject(parent) {}

bool DesktopCursorTheme::watch() {
  current_ = read();
  return QDBusConnection::sessionBus().connect(
      kPortalService, kPortalPath, kPortalSettings, QStringLiteral("SettingChanged"), this,
      SLOT(onSettingChanged(QString, QString, QDBusVariant)));
}

void DesktopCursorTheme::onSettingChanged(const QString &nameSpace, const QString &key, const QDBusVariant &value) {
  if (nameSpace != kInterfaceNamespace || (key != kThemeKey && key != kSizeKey)) return;
  const QVariant changedValue = unwrap(value.variant());
  Value next = current_;
  if (key == kThemeKey && changedValue.userType() == QMetaType::QString)
    next.theme = changedValue.toString();
  else if (key == kSizeKey && changedValue.userType() == QMetaType::Int)
    next.size = changedValue.toInt();
  else
    return;
  if (next.theme == current_.theme && next.size == current_.size) return;
  current_ = next;
  emit changed(current_.theme, current_.size);
}

}  // namespace dalinira::core
