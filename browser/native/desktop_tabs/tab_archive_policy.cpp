#include "desktop_tabs/tab_archive_policy.h"

#include <algorithm>

namespace dalinira {
namespace {

// Qt shows some international names as "xn--…": compare them all in that form.
QString comparableHost(const QString &host) {
  const QByteArray ace = QUrl::toAce(host);
  return ace.isEmpty() ? host : QString::fromLatin1(ace);
}

QString pathAndQuery(const QUrl &url) {
  const QString path = url.path(QUrl::FullyEncoded);
  return url.hasQuery() ? (path.isEmpty() ? QStringLiteral("/") : path) + QLatin1Char('?') + url.query(QUrl::FullyEncoded)
                        : path;
}

}  // namespace

KeepOpenReasons reasonsToKeepOpen(const TabArchiveFacts &tab, const TabArchiveRules &rules) {
  KeepOpenReasons reasons;
  const auto keep = [&reasons](KeepOpenReason reason, bool applies) {
    if (applies) reasons |= reason;
  };
  const auto protectedBy = [&tab](ProtectedReasons any) { return (tab.protections & any) != ProtectedReason::None; };
  keep(KeepOpenReason::PrivateWindow, tab.excludedWindow);
  keep(KeepOpenReason::TorTab, tab.tor);
  keep(KeepOpenReason::OnScreen, tab.onScreen || protectedBy(ProtectedReason::Visible));
  keep(KeepOpenReason::Tiled, tab.tiled);
  keep(KeepOpenReason::Pinned, tab.pinned || protectedBy(ProtectedReason::UserPinned));
  keep(KeepOpenReason::SavedSite, tab.savedSite);
  keep(KeepOpenReason::InFolder, tab.inFolder);
  keep(KeepOpenReason::Moving, tab.moving);
  keep(KeepOpenReason::Loading, tab.loading);
  keep(KeepOpenReason::Media,
       tab.mediaInUse || protectedBy(ProtectedReason::RecentlyAudible | ProtectedReason::MediaPlayback));
  keep(KeepOpenReason::Capture, tab.capturing || protectedBy(ProtectedReason::WebRTC | ProtectedReason::Camera |
                                                             ProtectedReason::Microphone | ProtectedReason::ScreenCapture));
  keep(KeepOpenReason::Download, protectedBy(ProtectedReason::BrowserDownload));
  keep(KeepOpenReason::Dialog, protectedBy(ProtectedReason::PageDialog));
  keep(KeepOpenReason::UnsavedInput, tab.unsavedInput.value_or(true) || protectedBy(ProtectedReason::FormOrEditState));
  keep(KeepOpenReason::LeaveWarning, tab.leaveWarning);
  keep(KeepOpenReason::NeverSleepSite, protectedBy(ProtectedReason::UserAllowlisted));
  keep(KeepOpenReason::KeepSite, std::any_of(rules.keepSites.cbegin(), rules.keepSites.cend(),
                                             [&tab](const QString &entry) { return matchesKeepSite(tab.url, entry); }));
  keep(KeepOpenReason::NotReopenable, !tab.reopenable);
  keep(KeepOpenReason::RecentlyUsed, rules.unusedAfterMs <= 0 || tab.unusedMs < rules.unusedAfterMs);
  keep(KeepOpenReason::NotSettled, !tab.settled);
  return reasons;
}

QString normalizeKeepSite(const QString &text) {
  QString address = text.trimmed();
  if (const qsizetype scheme = address.indexOf(QLatin1String("://")); scheme >= 0) {
    const QString name = address.left(scheme).toLower();
    if (name != QLatin1String("http") && name != QLatin1String("https")) return {};
    address.remove(0, scheme + 3);
  }
  if (address.startsWith(QLatin1String("*."))) address.remove(0, 2);
  const QUrl url(QStringLiteral("https://") + address);
  const QString host = url.isValid() ? TabPerformanceManager::normalizeSitePattern(comparableHost(url.host())) : QString();
  if (host.isEmpty()) return {};
  QString rest = pathAndQuery(url);
  while (!url.hasQuery() && rest.endsWith(QLatin1Char('/'))) rest.chop(1);
  return host + rest;
}

bool isIncompleteKeepSite(const QString &text) {
  const QString site = normalizeKeepSite(text);
  if (site.isEmpty() || text.contains(QLatin1String("://"))) return false;
  const QString host = site.left(site.indexOf(QLatin1Char('/')));
  return host != QLatin1String("localhost") && !host.contains(QLatin1Char('.')) && !host.contains(QLatin1Char(':'));
}

bool matchesKeepSite(const QUrl &url, const QString &entry) {
  const qsizetype slash = entry.indexOf(QLatin1Char('/'));
  if (!TabPerformanceManager::matchesAllowlistPattern(comparableHost(url.host()), comparableHost(entry.left(slash)))) return false;
  if (slash < 0) return true;
  const QString rest = entry.mid(slash);
  if (rest.contains(QLatin1Char('?'))) return pathAndQuery(url) == rest;
  const QString path = url.path(QUrl::FullyEncoded);
  return path == rest || path.startsWith(rest + QLatin1Char('/'));
}

}  // namespace dalinira
