#include "newtab/new_tab_media_card.h"

#include <QBuffer>
#include <QEvent>
#include <QImage>
#include <QJsonArray>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <utility>

#include "audio/audio_spectrum_widget.h"
#include "audio/live_spectrum.h"
#include "audio/web_audio_effects_controller.h"
#include "downloads/local_media_delivery.h"
#include "downloads/media_player_tab.h"
#include "engine/gecko/gecko_engine_view.h"
#include "engine/gecko/gecko_session.h"
#include "i18n/i18n.h"
#include "layout/bookmark_bar_controller.h"
#include "media/media_card_sources.h"

using dalinira::media::MediaCardSources;

namespace {

constexpr double kJumpSeconds = 1.5;  // less is the page's own clock's business
constexpr int kArtEdge = 256;
constexpr int kMaxArt = 32 * 1024;
constexpr int kArtTries = 12;

// Site text without control characters, short, never half a character.
QString plain(const QString &text, int most) {
  QString out;
  for (const QChar c : text) out.append(c.unicode() < 32 || c.unicode() == 127 ? QLatin1Char(' ') : c);
  out = out.simplified().left(most);
  if (!out.isEmpty() && out.back().isHighSurrogate()) out.chop(1);
  return out.isValidUtf16() ? out : QString::fromUtf8(out.toUtf8());
}

QString smallPicture(const QByteArray &bytes) {
  const QImage image = QImage::fromData(bytes);
  for (const int edge : {kArtEdge, kArtEdge / 2}) {
    if (image.isNull()) break;
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    const QImage small = image.scaled(QSize(edge, edge).boundedTo(image.size()), Qt::KeepAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB32);
    if (!small.save(&buffer, "JPEG", 85)) break;
    if (jpeg.size() * 4 / 3 + 4 <= kMaxArt) return QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(jpeg.toBase64());
  }
  return {};
}

}  // namespace

NewTabMediaCard::NewTabMediaCard(dalinira::engine::GeckoEngineView *view, std::function<QString(const QUrl &)> icon, QObject *parent)
    : QObject(parent), view_(view), icon_(std::move(icon)) {
  frame_.setTimerType(Qt::PreciseTimer);
  frame_.setInterval(LiveSpectrum::kFrameMs);
  connect(&frame_, &QTimer::timeout, this, &NewTabMediaCard::picture);
  artTimer_.setSingleShot(true);
  artTimer_.setInterval(700);
  connect(&artTimer_, &QTimer::timeout, this, &NewTabMediaCard::publish);
}

NewTabMediaCard::~NewTabMediaCard() {
  if (view_ && watching_)
    if (auto *sources = view_->mediaCardSources()) sources->setWanted(this, false);
}

bool NewTabMediaCard::isPossible(const dalinira::engine::GeckoEngineView *view) {
  return view && !view->isPrivateBrowsing() && view->mediaCardSources();
}

void NewTabMediaCard::configure(bool shown, int barsOpacity, WebAudioEffectsController *effects) {
  if (effects_ != effects) {
    if (effects_) effects_->disconnect(this);
    effects_ = effects;
    if (effects_ && watching_) {
      watch(false);  // connected again below
    }
  }
  shown_ = shown && isPossible(view_);
  barsOpacity_ = barsOpacity;
  if (watching_ != shown_) watch(shown_);
  evaluate();
}

void NewTabMediaCard::watch(bool on) {
  watching_ = on;
  instance_.clear();  // a page without the card forgets it: told anew afterwards
  auto *sources = view_ ? view_->mediaCardSources() : nullptr;
  if (!sources) return;
  if (!on) {
    sources->setWanted(this, false);
    sources->disconnect(this);
    view_->disconnect(this);
    view_->removeEventFilter(this);
    if (window_) window_->removeEventFilter(this);
    if (handle_) handle_->removeEventFilter(this);
    window_ = nullptr;
    handle_ = nullptr;
    if (effects_) effects_->disconnect(this);
    return;
  }
  connect(sources, &MediaCardSources::changed, this, &NewTabMediaCard::publish);
  connect(view_, &dalinira::engine::GeckoEngineView::newTabDocumentChanged, this, &NewTabMediaCard::evaluate);
  view_->installEventFilter(this);
  if (effects_) {
    connect(effects_, &WebAudioEffectsController::spectrumSettingsChanged, this, &NewTabMediaCard::publish);
    connect(effects_, &WebAudioEffectsController::stateChanged, this, &NewTabMediaCard::publish);
    connect(effects_, &WebAudioEffectsController::statusChanged, this, &NewTabMediaCard::publish);
  }
}

bool NewTabMediaCard::eventFilter(QObject *watched, QEvent *event) {
  switch (event->type()) {
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::ParentChange:
    case QEvent::WindowStateChange:
    case QEvent::WinIdChange:
    case QEvent::Expose:
      // After the change has taken effect.
      QMetaObject::invokeMethod(this, &NewTabMediaCard::evaluate, Qt::QueuedConnection);
      break;
    default: break;
  }
  return QObject::eventFilter(watched, event);
}

bool NewTabMediaCard::canBeSeen() const {
  if (!view_ || !view_->isEngineActive() || !view_->isVisible() || view_->window()->isMinimized() ||
      view_->newTabInstance().isEmpty())
    return false;
  // Wayland does not report minimising; the window is no longer exposed then.
  const QWindow *handle = view_->window()->windowHandle();
  return !handle || handle->isExposed();
}

void NewTabMediaCard::evaluate() {
  auto *sources = view_ ? view_->mediaCardSources() : nullptr;
  if (!sources || !watching_) {
    visible_ = false;
    followSound();
    return;
  }
  if (view_->window() != window_ || view_->window()->windowHandle() != handle_) {
    if (window_) window_->removeEventFilter(this);
    if (handle_) handle_->removeEventFilter(this);
    window_ = view_->window();
    handle_ = window_->windowHandle();
    if (window_ != view_) window_->installEventFilter(this);
    if (handle_) handle_->installEventFilter(this);
  }
  visible_ = canBeSeen();
  if (visible_ && instance_ != view_->newTabInstance()) {
    // Another document knows nothing yet; it starts without a card.
    instance_ = view_->newTabInstance();
    sent_ = QJsonValue::Null;
    sentArt_.clear();
    pending_.clear();
  }
  sources->setWanted(this, visible_);
  publish();
}

MediaPlayerTab *NewTabMediaCard::ownPlayer(const QString &tabId) const {
  for (QWidget *widget = view_ ? view_->mediaCardTab(tabId) : nullptr; widget; widget = widget->parentWidget())
    if (auto *player = widget->findChild<MediaPlayerTab *>(QString(), Qt::FindDirectChildrenOnly)) return player;
  return nullptr;
}

QJsonValue NewTabMediaCard::look() const {
  const auto *sources = view_ ? view_->mediaCardSources() : nullptr;
  if (!effects_ || !effects_->enabled() || !effects_->spectrumTap() || barsOpacity_ <= 0 || !sources ||
      sources->reducedMotion() || dalinira::layout::reducedMotionRequested())
    return QJsonValue::Null;
  QJsonObject look = AudioSpectrumWidget::playerLook(effects_->spectrumPalette());
  look.remove(QStringLiteral("styles"));
  look.insert(QStringLiteral("style"), effects_->spectrumStyle());
  return look;
}

QJsonValue NewTabMediaCard::card() const {
  const auto *sources = view_->mediaCardSources();
  const MediaCardSources::Source *shown = sources->shown();
  if (!shown) return QJsonValue::Null;
  QJsonArray list;
  for (const MediaCardSources::Source &source : sources->sources()) {
    // The site's name only: no address reaches the page, least of all the
    // Media Player's own.
    const bool own = ownPlayer(source.tabId) != nullptr;
    QString site = source.origin.host();
    if (site.startsWith(QLatin1String("www."))) site.remove(0, 4);
    if (own) site = I18n::text(QStringLiteral("menu.media_player"));
    QJsonObject entry{{QStringLiteral("source"), source.id},
                      {QStringLiteral("site"), plain(site, 75)},
                      {QStringLiteral("title"), plain(source.title, 200)},
                      {QStringLiteral("playing"), source.playing}};
    const QString icon = own || source.origin.isEmpty() || !icon_ ? QString() : icon_(source.origin);
    if (!icon.isEmpty()) entry.insert(QStringLiteral("icon"), icon);
    list.append(entry);
  }
  return QJsonObject{{QStringLiteral("source"), shown->id},
                     {QStringLiteral("artist"), plain(shown->artist, 200)},
                     {QStringLiteral("playing"), shown->playing},
                     {QStringLiteral("canPrevious"), MediaCardSources::canStep(*shown, false)},
                     {QStringLiteral("canNext"), MediaCardSources::canStep(*shown, true)},
                     {QStringLiteral("canSeek"), MediaCardSources::canSeek(*shown)},
                     {QStringLiteral("hasPosition"), shown->hasPosition},
                     {QStringLiteral("duration"), shown->hasPosition ? shown->duration : 0},
                     {QStringLiteral("rate"), shown->rate},
                     {QStringLiteral("sources"), list},
                     {QStringLiteral("look"), look()}};
}

QString NewTabMediaCard::art() {
  auto *sources = view_->mediaCardSources();
  const MediaCardSources::Source *shown = sources->shown();
  if (!shown) return {};
  MediaPlayerTab *own = ownPlayer(shown->tabId);
  if (!own) return sources->art();
  bool pending = false;
  const QByteArray cover = own->delivery()->artwork(&pending);
  if (pending && artTries_ < kArtTries) {
    ++artTries_;
    artTimer_.start();
  } else if (!pending) {
    artTries_ = 0;
  }
  return cover.isEmpty() ? QString() : smallPicture(cover);
}

void NewTabMediaCard::publish() {
  if (!visible_ || !view_ || !view_->mediaCardSources()) {
    artTimer_.stop();
    followSound();
    return;
  }
  const auto *sources = view_->mediaCardSources();
  const MediaCardSources::Source *shown = sources->shown();
  const QJsonValue now = card();
  const double position = shown && shown->hasPosition ? sources->positionNow(*shown) : 0;
  const double expected =
      sentPosition_ + (shown && shown->playing && sentAt_.isValid() ? static_cast<double>(sentAt_.elapsed()) / 1000.0 * shown->rate : 0);
  if (now != sent_ || std::abs(position - expected) > kJumpSeconds) {
    sent_ = now;
    sentPosition_ = position;
    sentAt_.start();
    QJsonValue message = now;
    if (now.isObject()) {
      QJsonObject object = now.toObject();
      object.insert(QStringLiteral("position"), position);
      message = object;
    }
    view_->deliverNewTabMedia(QStringLiteral("card"), message);
  }
  if (shown) {
    const QString image = art();
    const QString key = shown->id + image;
    if (key != sentArt_) {
      sentArt_ = key;
      view_->deliverNewTabMedia(QStringLiteral("art"), QJsonObject{{QStringLiteral("source"), shown->id}, {QStringLiteral("image"), image}});
    }
  }
  followSound();
}

void NewTabMediaCard::followSound() {
  const auto *sources = view_ ? view_->mediaCardSources() : nullptr;
  const MediaCardSources::Source *shown = visible_ && sources ? sources->shown() : nullptr;
  if (!shown || !shown->playing || !look().isObject()) {
    if (!spectrum_) return;
    frame_.stop();
    spectrum_.reset();
    if (visible_) view_->deliverNewTabMedia(QStringLiteral("rest"), QJsonValue::Null);
    return;
  }
  if (spectrum_ && spectrum_->tap() == effects_->spectrumTap()) return;
  spectrum_ = std::make_unique<LiveSpectrum>(AudioSpectrumWidget::barFrequencies());
  spectrum_->start(effects_->spectrumTap());
  frame_.start();
}

void NewTabMediaCard::picture() {
  if (!spectrum_ || !effects_ || effects_->spectrumTap() != spectrum_->tap()) {
    followSound();
    return;
  }
  if (frame_.interval() != LiveSpectrum::frameMs()) frame_.setInterval(LiveSpectrum::frameMs());
  // (A page that is busy gets the newest picture later, not all of them.)
  if (!spectrum_->step() || pending_) return;
  QByteArray heights;
  heights.reserve(spectrum_->levels().size() * 2);
  for (const QVector<float> *row : {&spectrum_->levels(), &spectrum_->peaks()})
    for (const float height : *row) heights.append(static_cast<char>(std::lround(std::clamp(height, 0.0f, 1.0f) * 255.0f)));
  auto *request = view_->deliverNewTabMedia(QStringLiteral("bars"), QString::fromLatin1(heights.toBase64()));
  pending_ = request;
  if (request)
    connect(request, &dalinira::engine::GeckoRequest::finished, this, [this, request] {
      if (pending_ == request) pending_.clear();
    });
}

void NewTabMediaCard::command(const QJsonObject &action) {
  auto *sources = view_ ? view_->mediaCardSources() : nullptr;
  const QString op = action.value(QStringLiteral("op")).toString();
  const QJsonValue position = action.value(QStringLiteral("position"));
  const bool seeking = op == QLatin1String("seek");
  if (!shown_ || !visible_ || !sources || action.size() != (seeking ? 4 : 3) || seeking != position.isDouble()) return;
  sources->command(action.value(QStringLiteral("source")).toString(), op, position.toDouble());
}
