#pragma once

#include <QString>

// The document of the Media Player tab, which LocalMediaDelivery serves to the
// engine under its unguessable address: the empty page with the downloads, the
// player, its list and its live bars. The same for every file.
class LocalMediaPlayerPage final {
 public:
  static QString html();
};
