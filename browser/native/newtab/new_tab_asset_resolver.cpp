#include "new_tab_asset_resolver.h"

#include <QDir>
#include <QFile>
#include <QStringList>

QString resolveNewTabAssetsDirectory(const QString &applicationDirectory) {
  const QDir appDirectory(applicationDirectory);
  const QStringList candidates{
      appDirectory.absoluteFilePath(QStringLiteral("assets/new-tab")),
      appDirectory.absoluteFilePath(QStringLiteral("../share/dalinira-browser/new-tab")),
      appDirectory.absoluteFilePath(QStringLiteral("../../share/dalinira-browser/new-tab"))};

  for (const QString &candidate : candidates) {
    if (QDir(candidate).exists()) return QDir::cleanPath(candidate);
  }
  return QDir::cleanPath(candidates.constFirst());
}

bool newTabStaticAsset(const QString &requestPath, NewTabStaticAsset *asset) {
  struct Entry {
    const char *path;
    const char *mime;
    const char *resource;
  };
  static constexpr Entry entries[] = {
      {"/dalinira/dalinira-dn-aurora.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-dn-aurora.jpg"},
      {"/dalinira/dalinira-dn-eclipse.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-dn-eclipse.jpg"},
      {"/dalinira/dalinira-bee-cyber.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-bee-cyber.jpg"},
      {"/dalinira/dalinira-bee-honeycomb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-bee-honeycomb.jpg"},
      {"/dalinira/dalinira-dn-aurora-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-dn-aurora-thumb.jpg"},
      {"/dalinira/dalinira-dn-eclipse-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-dn-eclipse-thumb.jpg"},
      {"/dalinira/dalinira-bee-cyber-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-bee-cyber-thumb.jpg"},
      {"/dalinira/dalinira-bee-honeycomb-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-bee-honeycomb-thumb.jpg"},
      {"/dalinira/dalinira-dn-circuit.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-dn-circuit.jpg"},
      {"/dalinira/dalinira-dn-circuit-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-dn-circuit-thumb.jpg"},
      {"/dalinira/dalinira-hive-amber.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-hive-amber.jpg"},
      {"/dalinira/dalinira-hive-amber-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-hive-amber-thumb.jpg"},
      {"/dalinira/dalinira-hive-neon.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-hive-neon.jpg"},
      {"/dalinira/dalinira-hive-neon-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-hive-neon-thumb.jpg"},
      {"/dalinira/dalinira-flow-lines.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-flow-lines.jpg"},
      {"/dalinira/dalinira-flow-lines-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-flow-lines-thumb.jpg"},
      {"/dalinira/dalinira-classic-dawn.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-dawn.jpg"},
      {"/dalinira/dalinira-classic-dawn-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-dawn-thumb.jpg"},
      {"/dalinira/dalinira-classic-dusk.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-dusk.jpg"},
      {"/dalinira/dalinira-classic-dusk-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-dusk-thumb.jpg"},
      {"/dalinira/dalinira-classic-ocean.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-ocean.jpg"},
      {"/dalinira/dalinira-classic-ocean-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-ocean-thumb.jpg"},
      {"/dalinira/dalinira-tech-network.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-tech-network.jpg"},
      {"/dalinira/dalinira-tech-network-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-tech-network-thumb.jpg"},
      {"/dalinira/dalinira-classic-night.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-night.jpg"},
      {"/dalinira/dalinira-classic-night-thumb.jpg", "image/jpeg", ":/new-tab/dalinira/dalinira-classic-night-thumb.jpg"},
      {"/dalinira-browser.png", "image/png", ":/assets/icons/dalinira-browser-128.png"},
      {"/google.ico", "image/x-icon", ":/search-engines/google.ico"},
      {"/duckduckgo.ico", "image/x-icon", ":/search-engines/duckduckgo.ico"},
      {"/startpage.ico", "image/x-icon", ":/search-engines/startpage.ico"},
      {"/mojeek.ico", "image/x-icon", ":/search-engines/mojeek.ico"},
      {"/icons/appearance.svg", "image/svg+xml", ":/browser-icons/appearance.svg"},
      {"/icons/search.svg", "image/svg+xml", ":/browser-icons/search.svg"},
      {"/icons/grid.svg", "image/svg+xml", ":/browser-icons/grid.svg"},
      {"/icons/clock.svg", "image/svg+xml", ":/browser-icons/clock.svg"},
      {"/icons/cards.svg", "image/svg+xml", ":/browser-icons/cards.svg"},
      {"/icons/close.svg", "image/svg+xml", ":/browser-icons/close.svg"},
      {"/icons/settings.svg", "image/svg+xml", ":/browser-icons/settings.svg"},
  };
  for (const Entry &entry : entries) {
    if (requestPath != QLatin1String(entry.path)) continue;
    if (asset) {
      asset->mimeType = QByteArray(entry.mime);
      asset->fileName = QString::fromLatin1(entry.path).mid(1);
      asset->embeddedResource = QString::fromLatin1(entry.resource);
    }
    return true;
  }
  return false;
}

QByteArray readNewTabStaticAsset(const NewTabStaticAsset &asset, const QString &assetsDirectory) {
  QFile file(QDir(assetsDirectory).filePath(asset.fileName));
  if (!assetsDirectory.isEmpty() && file.open(QIODevice::ReadOnly)) return file.readAll();
  QFile embedded(asset.embeddedResource);
  return embedded.open(QIODevice::ReadOnly) ? embedded.readAll() : QByteArray();
}
