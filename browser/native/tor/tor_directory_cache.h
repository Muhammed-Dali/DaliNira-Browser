#pragma once

#include <QString>

namespace dalinira::tor {

// The public relay lists Tor downloaded, kept in this process' memory so that
// Tor connects faster the next time it is switched on in the same browser run.
// Nothing reaches the disk outside Tor's own temporary folder, and the lists
// are gone when the browser ends. Only these files are kept, never Tor's state
// (its entry relays) or anything about visited sites. Tor checks the lists'
// signatures itself when it reads them.
class TorDirectoryCache {
 public:
  // Takes the lists from a stopped Tor's data directory.
  static void remember(const QString &dataDirectory);
  // Writes the kept lists into a new data directory (created 0700).
  static void restore(const QString &dataDirectory);
  static qint64 size();
  static void clear();
};

}  // namespace dalinira::tor
