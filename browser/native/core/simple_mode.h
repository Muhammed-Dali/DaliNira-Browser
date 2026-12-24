#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QStringList>

#include <functional>

namespace dalinira::core {

// Simple mode (Settings › Features, off by default): one switch that turns the
// extra features off. It lies over the features' own settings and never writes
// them, so there is nothing to put back: switching it off, or a crash, leaves
// every feature exactly as the user had set it. A feature the user turns on
// while it is on is kept in a list of its own (simpleMode/allowed), emptied
// each time simple mode is switched on.
//
// Header only: the features' classes are built into many targets. Main thread.
class SimpleMode {
 public:
  static bool enabled() { return state().enabled; }

  // What a feature uses: `stored` is its own setting.
  static bool effective(const QString &feature, bool stored) {
    const State &now = state();
    return now.enabled ? now.allowed.contains(feature) : stored;
  }

  // Called by a feature's setter first. True: simple mode kept the choice and
  // the feature's own setting must stay as it is.
  static bool capture(const QString &feature, bool on) {
    State &now = state();
    if (!now.enabled) return false;
    if (on) now.allowed.insert(feature);
    else now.allowed.remove(feature);
    store();
    return true;
  }

  static void setEnabled(bool on) {
    State &now = state();
    if (now.enabled == on) return;
    const QList<Watcher> watchers = now.watchers;
    QList<bool> before;
    for (const Watcher &watcher : watchers) before.append(watcher.context && watcher.now && watcher.now());
    now.enabled = on;
    if (on) now.allowed.clear();
    store();
    for (qsizetype i = 0; i < watchers.size(); ++i) {
      const Watcher &watcher = watchers[i];
      if (!watcher.context) continue;
      if (!watcher.now) watcher.changed();
      else if (watcher.now() != before[i]) watcher.changed();
    }
    now.watchers.removeIf([](const Watcher &watcher) { return !watcher.context; });
  }

  // Runs `changed` when simple mode is switched and `value` (empty: always)
  // is another one than before; ends with `context`.
  static void watch(QObject *context, std::function<bool()> value, std::function<void()> changed) {
    State &now = state();
    now.watchers.removeIf([](const Watcher &watcher) { return !watcher.context; });
    now.watchers.append({context, std::move(value), std::move(changed)});
  }

  // Reads the stored state again (tests that change the settings' place).
  static void reload() { load(state()); }

 private:
  struct Watcher {
    QPointer<QObject> context;
    std::function<bool()> now;
    std::function<void()> changed;
  };
  struct State {
    bool enabled = false;
    QSet<QString> allowed;
    QList<Watcher> watchers;
  };

  static State &state() {
    static State *shared = [] {
      auto *created = new State;  // outlives the features' own statics
      load(*created);
      return created;
    }();
    return *shared;
  }
  static void load(State &into) {
    const QSettings settings;
    into.enabled = settings.value(QStringLiteral("simpleMode/enabled"), false).toBool();
    const QStringList allowed = settings.value(QStringLiteral("simpleMode/allowed")).toStringList();
    into.allowed = QSet<QString>(allowed.cbegin(), allowed.cend());
  }
  static void store() {
    QSettings settings;
    QStringList allowed(state().allowed.cbegin(), state().allowed.cend());
    allowed.sort();
    settings.setValue(QStringLiteral("simpleMode/allowed"), allowed);
    settings.setValue(QStringLiteral("simpleMode/enabled"), state().enabled);
    settings.sync();
  }
};

}  // namespace dalinira::core
