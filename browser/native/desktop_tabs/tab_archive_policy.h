#pragma once

#include <QFlags>
#include <QStringList>
#include <QUrl>

#include <optional>

#include "desktop_tabs/tab_performance_manager.h"
#include "desktop_tabs/tab_usage_tracker.h"

namespace dalinira {

// Why the tab archive leaves a tab open.
enum class KeepOpenReason : uint32_t {
  PrivateWindow = 1 << 0,  // private and web app windows
  TorTab = 1 << 1,
  OnScreen = 1 << 2,
  Tiled = 1 << 3,
  Pinned = 1 << 4,
  SavedSite = 1 << 5,  // a site of the side panel's grid
  InFolder = 1 << 6,   // a tab group
  Moving = 1 << 7,     // being dragged to another window
  Loading = 1 << 8,
  Media = 1 << 9,    // playing or paused, silent video included
  Capture = 1 << 10,  // camera, microphone, screen
  Download = 1 << 11,
  Dialog = 1 << 12,         // a permission question or a page's own dialog
  UnsavedInput = 1 << 13,   // typed form values, or not known to be none
  LeaveWarning = 1 << 14,   // the page asks to be asked before it closes
  NeverSleepSite = 1 << 15,
  KeepSite = 1 << 16,       // on the user's "do not archive" list
  NotReopenable = 1 << 17,  // DaliNira's own pages; an address that would lose a part on disk
  RecentlyUsed = 1 << 18,
  NotSettled = 1 << 19,  // just started, woken up or the clock changed
};
Q_DECLARE_FLAGS(KeepOpenReasons, KeepOpenReason)
Q_DECLARE_OPERATORS_FOR_FLAGS(KeepOpenReasons)

// What is known about one tab at this moment.
struct TabArchiveFacts {
  bool excludedWindow = false;
  bool tor = false;
  bool onScreen = false;
  bool tiled = false;
  bool pinned = false;
  bool savedSite = false;
  bool inFolder = false;
  bool moving = false;
  bool loading = false;
  bool mediaInUse = false;
  bool capturing = false;
  bool leaveWarning = false;
  std::optional<bool> unsavedInput = std::nullopt;  // nullopt: not known
  ProtectedReasons protections = ProtectedReason::None;  // the sleep policy's
  QUrl url;
  bool reopenable = false;
  qint64 unusedMs = 0;
  bool settled = false;
};

struct TabArchiveRules {
  qint64 unusedAfterMs = 7LL * 24 * 60 * 60 * 1000;
  QStringList keepSites;  // normalizeKeepSite() entries
  qint64 settleMs = TabUsageTracker::kSettleMs;
};

// None: the tab may be archived. Asked before the user is told, and again
// right before the tab is closed.
KeepOpenReasons reasonsToKeepOpen(const TabArchiveFacts &tab, const TabArchiveRules &rules);

// An entry of the "do not archive" list: a domain with its subdomains, or an
// address with everything below it. Empty when `text` is neither.
QString normalizeKeepSite(const QString &text);
bool matchesKeepSite(const QUrl &url, const QString &entry);
// A bare name such as "gmail": accepted by normalizeKeepSite(), but no web
// site is called that. Names on the local network ("localhost", or any name
// typed with http://) are complete.
bool isIncompleteKeepSite(const QString &text);

}  // namespace dalinira
