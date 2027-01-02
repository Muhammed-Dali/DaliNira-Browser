#include "media/media_card_sources.h"

#include <QJsonArray>
#include <QRandomGenerator>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <utility>

namespace dalinira::media {

namespace {

constexpr int kGoneMs = 1500;
constexpr double kLongest = 86400.0 * 30.0;

bool matches(const QJsonValue &value, const QString &pattern) {
  return value.isString() &&
         QRegularExpression(QRegularExpression::anchoredPattern(pattern)).match(value.toString()).hasMatch();
}

bool within(const QJsonValue &value, double least, double most) {
  return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() >= least && value.toDouble() <= most;
}

bool hasExactly(const QJsonObject &object, const QStringList &keys) {
  return object.size() == keys.size() &&
         std::all_of(keys.cbegin(), keys.cend(), [&](const QString &key) { return object.contains(key); });
}

const QString kTabId = QStringLiteral("tab-[0-9a-f]{32}");

QString newId() {
  return QStringLiteral("%1").arg(QRandomGenerator::system()->generate64(), 16, 16, QLatin1Char('0'));
}

}  // namespace

MediaCardSources::MediaCardSources(QObject *parent) : QObject(parent) {
  gone_.setSingleShot(true);
  gone_.setInterval(kGoneMs);
  connect(&gone_, &QTimer::timeout, this, [this] { tabClosed(goneTab_); });
}

bool MediaCardSources::isValidSourcesEvent(const QJsonObject &message) {
  if (!hasExactly(message, {"type", "sessionId", "sequence", "sources", "reducedMotion"}) ||
      !message.value(QStringLiteral("reducedMotion")).isBool() || !message.value(QStringLiteral("sources")).isArray())
    return false;
  const QJsonArray sources = message.value(QStringLiteral("sources")).toArray();
  if (sources.size() > 8) return false;
  static const QSet<QString> kKeys{"focus", "play", "pause", "playpause", "stop", "previoustrack", "nexttrack",
                                   "seekbackward", "seekforward", "seekto"};
  QSet<QString> tabs;
  for (const QJsonValue &value : sources) {
    const QJsonObject source = value.toObject();
    if (!hasExactly(source, {"tabId", "playing", "started", "title", "artist", "origin", "artId", "supportedKeys",
                             "hasPosition", "duration", "position", "playbackRate"}))
      return false;
    const QString tab = source.value(QStringLiteral("tabId")).toString();
    if (!matches(source.value(QStringLiteral("tabId")), kTabId) || tabs.contains(tab)) return false;
    tabs.insert(tab);
    const QJsonValue started = source.value(QStringLiteral("started"));
    if (!source.value(QStringLiteral("playing")).isBool() || !source.value(QStringLiteral("hasPosition")).isBool() ||
        !within(started, 0, 1e9) || started.toDouble() != std::floor(started.toDouble()))
      return false;
    for (const QString &key : {QStringLiteral("title"), QStringLiteral("artist")})
      if (!source.value(key).isString() || source.value(key).toString().size() > 200) return false;
    if (!matches(source.value(QStringLiteral("origin")), QStringLiteral("(|https?://[^/\\s@?#\\\\]{1,290}/)")) ||
        !matches(source.value(QStringLiteral("artId")), QStringLiteral("(|[0-9a-f]{32})")))
      return false;
    const QJsonValue keys = source.value(QStringLiteral("supportedKeys"));
    if (!keys.isArray() || keys.toArray().size() > 16) return false;
    for (const QJsonValue &key : keys.toArray())
      if (!key.isString() || !kKeys.contains(key.toString())) return false;
    if (!within(source.value(QStringLiteral("duration")), 0, kLongest) ||
        !within(source.value(QStringLiteral("position")), 0, kLongest) ||
        !within(source.value(QStringLiteral("playbackRate")), 1e-6, 16))
      return false;
  }
  return true;
}

bool MediaCardSources::isValidArtEvent(const QJsonObject &message) {
  return hasExactly(message, {"type", "sessionId", "sequence", "tabId", "artId", "data"}) &&
         matches(message.value(QStringLiteral("tabId")), kTabId) &&
         matches(message.value(QStringLiteral("artId")), QStringLiteral("[0-9a-f]{32}")) &&
         message.value(QStringLiteral("data")).toString().size() <= 32 * 1024 &&
         matches(message.value(QStringLiteral("data")), QStringLiteral("[A-Za-z0-9+/]+={0,2}"));
}

void MediaCardSources::setWanted(QObject *who, bool wanted) {
  if (wanted == wanting_.contains(who)) return;
  if (wanted) wanting_.insert(who);
  else wanting_.remove(who);
  request();
}

void MediaCardSources::request() {
  const QString artTab = isWanted() ? shownTab_ : QString();
  if (asked_ == isWanted() && askedTab_ == artTab) return;
  asked_ = isWanted();
  askedTab_ = artTab;
  emit requestSources(asked_, artTab);
}

void MediaCardSources::clear() {
  gone_.stop();
  sources_.clear();
  shownTab_.clear();
  heldTab_.clear();
  artId_.clear();
  art_.clear();
  asked_ = false;
  askedTab_.clear();
  emit changed();
}

void MediaCardSources::hostReady() {
  asked_ = false;
  askedTab_.clear();
  request();
}

const MediaCardSources::Source *MediaCardSources::find(const QString &tabId) const {
  for (const Source &source : sources_)
    if (source.tabId == tabId) return &source;
  return nullptr;
}

double MediaCardSources::positionNow(const Source &source) const {
  if (!source.playing) return source.position;
  return std::min(source.duration, source.position + static_cast<double>(sinceReport_.elapsed()) / 1000.0 * source.rate);
}

QString MediaCardSources::art() const {
  const Source *source = shown();
  return source && !artId_.isEmpty() && source->artId == artId_ ? art_ : QString();
}

void MediaCardSources::apply(const QJsonObject &message) {
  reducedMotion_ = message.value(QStringLiteral("reducedMotion")).toBool();
  QList<Source> next;
  for (const QJsonValue &value : message.value(QStringLiteral("sources")).toArray()) {
    const QJsonObject object = value.toObject();
    Source source;
    source.tabId = object.value(QStringLiteral("tabId")).toString();
    source.playing = object.value(QStringLiteral("playing")).toBool();
    source.started = object.value(QStringLiteral("started")).toInt();
    source.title = object.value(QStringLiteral("title")).toString();
    source.artist = object.value(QStringLiteral("artist")).toString();
    source.origin = QUrl(object.value(QStringLiteral("origin")).toString(), QUrl::StrictMode);
    if (isSocialSite(source.origin)) continue;
    source.artId = object.value(QStringLiteral("artId")).toString();
    for (const QJsonValue &key : object.value(QStringLiteral("supportedKeys")).toArray()) source.keys.append(key.toString());
    source.duration = object.value(QStringLiteral("duration")).toDouble();
    source.hasPosition = object.value(QStringLiteral("hasPosition")).toBool() && source.duration > 0;
    source.position = std::min(object.value(QStringLiteral("position")).toDouble(), source.duration);
    source.rate = object.value(QStringLiteral("playbackRate")).toDouble(1);
    const Source *before = find(source.tabId);
    source.id = before && before->origin == source.origin ? before->id : newId();
    next.append(source);
  }
  // Between two songs the card keeps the last one for a moment, paused. A
  // closed tab goes at once (tabClosed).
  const Source *last = shown();
  const bool missing =
      last && std::none_of(next.cbegin(), next.cend(), [&](const Source &source) { return source.tabId == last->tabId; });
  if (missing) {
    Source kept = *last;
    kept.position = positionNow(*last);
    kept.playing = false;
    next.append(kept);
    if (!gone_.isActive() || goneTab_ != kept.tabId) gone_.start();
    goneTab_ = kept.tabId;
  } else {
    gone_.stop();
  }
  sources_ = next;
  sinceReport_.start();
  if (!missing) choose();
  emit changed();
}

void MediaCardSources::applyArt(const QJsonObject &message) {
  // The report that names it comes right after, and tells the card.
  if (message.value(QStringLiteral("tabId")).toString() != shownTab_) return;
  artId_ = message.value(QStringLiteral("artId")).toString();
  art_ = QStringLiteral("data:image/jpeg;base64,") + message.value(QStringLiteral("data")).toString();
}

void MediaCardSources::tabClosed(const QString &tabId) {
  if (!find(tabId)) return;
  if (tabId == goneTab_) gone_.stop();
  const QString closed = tabId;
  sources_.removeIf([&closed](const Source &source) { return source.tabId == closed; });
  choose();
  emit changed();
}

void MediaCardSources::choose() {
  // The newest start, among the playing ones first; without any start the
  // host's own order (its pickMainTab rule).
  const auto newest = std::max_element(sources_.cbegin(), sources_.cend(),
                                       [](const Source &a, const Source &b) { return a.started < b.started; });
  if (!heldTab_.isEmpty() && (!find(heldTab_) || (newest->tabId != heldTab_ && newest->started > heldStart_)))
    heldTab_.clear();
  const auto usual = std::max_element(sources_.cbegin(), sources_.cend(), [](const Source &a, const Source &b) {
    return a.playing != b.playing ? b.playing : a.playing && a.started < b.started;
  });
  shownTab_ = !heldTab_.isEmpty() ? heldTab_ : usual == sources_.cend() ? QString() : usual->tabId;
  request();
}

void MediaCardSources::hold(const QString &tabId) {
  heldTab_ = tabId;
  heldStart_ = 0;
  for (const Source &source : std::as_const(sources_)) heldStart_ = std::max(heldStart_, source.started);
  choose();
}

bool MediaCardSources::canStep(const Source &source, bool forward) {
  return source.keys.contains(forward ? QStringLiteral("nexttrack") : QStringLiteral("previoustrack"));
}

bool MediaCardSources::canSeek(const Source &source) {
  // As the desktop's controls decide it (MprisService::canSeek).
  return source.hasPosition && (source.keys.contains(QStringLiteral("seekto")) || source.keys.contains(QStringLiteral("seekforward")) ||
                                source.keys.contains(QStringLiteral("seekbackward")));
}

bool MediaCardSources::isSocialSite(const QUrl &origin) {
  static const QStringList kSites{
      "tiktok.com",   "instagram.com", "facebook.com", "fb.watch",     "fb.com",       "messenger.com", "x.com",
      "twitter.com",  "threads.net",   "threads.com",  "reddit.com",   "redd.it",      "snapchat.com",  "linkedin.com",
      "bsky.app",     "tumblr.com",    "vk.com",       "ok.ru",        "weibo.com",    "discord.com",   "whatsapp.com",
      "telegram.org", "9gag.com",      "mastodon.social"};
  const QString host = origin.host().toLower();
  // Pinterest has an address of its own for many countries.
  static const QRegularExpression kPinterest(QStringLiteral("(^|\\.)pinterest\\.[a-z]{2,3}(\\.[a-z]{2})?$"));
  return kPinterest.match(host).hasMatch() || std::any_of(kSites.cbegin(), kSites.cend(), [&host](const QString &site) {
           return host == site || host.endsWith(QLatin1Char('.') + site);
         });
}

bool MediaCardSources::command(const QString &id, const QString &op, double position) {
  const auto source = std::find_if(sources_.cbegin(), sources_.cend(), [&](const Source &one) { return one.id == id; });
  if (source == sources_.cend()) return false;
  const QString tab = source->tabId;
  if (op == QLatin1String("raise")) {
    emit raiseRequested(tab);
    return true;
  }
  QString action;
  double target = 0;
  if (op == QLatin1String("play") || op == QLatin1String("pause")) {
    action = op;
  } else if (op == QLatin1String("previous") || op == QLatin1String("next")) {
    if (!canStep(*source, op == QLatin1String("next"))) return false;
    action = QStringLiteral("card_") + op;
  } else if (op == QLatin1String("seek")) {
    if (!canSeek(*source) || !std::isfinite(position)) return false;
    action = QStringLiteral("card_seek");
    target = std::clamp(position, 0.0, source->duration);
  } else if (op != QLatin1String("select")) {
    return false;
  }
  hold(tab);
  if (!action.isEmpty()) emit actionRequested(tab, action, target);
  emit changed();
  return true;
}

}  // namespace dalinira::media
