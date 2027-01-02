#include "media_player_tab.h"

#include "../core/power_saver.h"

#include <QCoreApplication>
#include <QDir>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonObject>
#include <QLocale>
#include <QMimeData>
#include <QMimeDatabase>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QWidget>
#include <QWindow>
#include <QtEndian>

#include <algorithm>
#include <cmath>

#include "audio/audio_spectrum_widget.h"
#include "audio/live_spectrum.h"
#include "audio/web_audio_effects_controller.h"
#include "core/browser_profile_service.h"
#include "general_download_manager.h"
#include "i18n/i18n.h"
#include "local_media_delivery.h"
#include "local_media_levels.h"
#include "media_download_service.h"

namespace {

constexpr int kDownloadsShown = 100;  // the newest

// For the list only: the name says audio or video. Opening checks the content.
LocalMediaPlayerKind kindByName(const QString &path) {
  static const QMimeDatabase database;
  const QString mime = database.mimeTypeForFile(path, QMimeDatabase::MatchExtension).name();
  if (mime.startsWith(QLatin1String("video/"))) return LocalMediaPlayerKind::Video;
  if (mime.startsWith(QLatin1String("audio/")) && !mime.contains(QLatin1String("url")) &&
      !mime.contains(QLatin1String("scpls")))
    return LocalMediaPlayerKind::Audio;
  return LocalMediaPlayerKind::External;
}

// Files and folders of this computer dragged from another application, or
// nothing. A web page can put any address into its drags, so those of our own
// windows and of a browser engine (its "moz" types) are refused.
QStringList draggedFiles(const QDropEvent *event) {
  const QMimeData *data = event->mimeData();
  if (event->source() || !data || !data->hasUrls()) return {};
  for (const QString &format : data->formats())
    if (format.contains(QLatin1String("x-moz-"))) return {};
  QStringList paths;
  for (const QUrl &url : data->urls())
    if (url.isLocalFile()) paths << url.toLocalFile();
  return paths;
}

}  // namespace

MediaPlayerTab::MediaPlayerTab(const Services &services, QObject *parent)
    : QObject(parent),
      services_(services),
      mediaDownload_(services.mediaDownload),
      generalDownloads_(services.profile ? services.profile->downloadManager() : nullptr),
      audioEffects_(services.audioEffects),
      delivery_(new LocalMediaDelivery(this)) {
  delivery_->filesRequested = [this](bool folder) { openDialog(folder); };
  delivery_->downloads = [this] { return shownDownloads_ = downloadList(); };
  delivery_->downloadChosen = [this](int id, bool play) { chooseDownload(id, play); };
  delivery_->barsLook = [this] {
    shownColour_ = audioEffects_ ? audioEffects_->spectrumPalette() : QStringLiteral("blue");
    shownLive_ = liveSound() != nullptr;
    QJsonObject look = AudioSpectrumWidget::playerLook(shownColour_);
    look.insert(QStringLiteral("live"), shownLive_);
    look.insert(QStringLiteral("shown"), audioEffects_ && audioEffects_->playerBarsShown());
    look.insert(QStringLiteral("style"), audioEffects_ ? audioEffects_->playerBarsStyle() : QStringLiteral("center"));
    look.insert(QStringLiteral("perSecond"), LocalMediaLevels::kPerSecond);
    look.insert(QStringLiteral("seconds"), LocalMediaLevels::kSeconds);
    look.insert(QStringLiteral("frameMs"), LiveSpectrum::frameMs() - 6);  // the rest is the wait for the screen
    return look;
  };
  delivery_->barsChosen = [this](const QString &choice) {
    if (!audioEffects_) return false;
    const bool on = choice == QLatin1String("on");
    if (on || choice == QLatin1String("off")) {
      audioEffects_->setPlayerBarsShown(on);
      return true;
    }
    if (!choice.startsWith(QLatin1String("style/")) || !audioEffects_->setPlayerBarsStyle(choice.mid(6))) return false;
    audioEffects_->setPlayerBarsShown(true);
    return true;
  };
  delivery_->barsLive = [this](QTcpSocket *socket) { return sendLive(socket); };
  if (audioEffects_) {
    // The equalizer's colour, or the effects themselves, changed.
    const auto changed = [this] {
      if (audioEffects_->spectrumPalette() != shownColour_ || (liveSound() != nullptr) != shownLive_) delivery_->barsChanged();
    };
    connect(audioEffects_, &WebAudioEffectsController::spectrumSettingsChanged, this, changed);
    connect(audioEffects_, &WebAudioEffectsController::stateChanged, this, changed);
    connect(audioEffects_, &WebAudioEffectsController::statusChanged, this, changed);
  }
  if (const auto *saver = dalinira::PowerSaver::instance())
    connect(saver, &dalinira::PowerSaver::activeChanged, this, [this] { delivery_->barsChanged(); });
  // Download progress reports arrive many times a second.
  downloadsTimer_.setSingleShot(true);
  downloadsTimer_.setInterval(1000);
  connect(&downloadsTimer_, &QTimer::timeout, this, [this] {
    if (downloadList() != shownDownloads_) delivery_->downloadsChanged();
  });
  const auto later = [this] { if (!downloadsTimer_.isActive()) downloadsTimer_.start(); };
  if (mediaDownload_) connect(mediaDownload_, &MediaDownloadService::jobsChanged, this, later);
  if (generalDownloads_) connect(generalDownloads_, &GeneralDownloadManager::jobsChanged, this, later);
}

MediaPlayerTab::~MediaPlayerTab() = default;

QUrl MediaPlayerTab::start() { return delivery_->start() ? delivery_->playerUrl() : QUrl(); }

void MediaPlayerTab::attach(QWidget *view) {
  view_ = view;
  setParent(view);
  view->setAcceptDrops(true);
  // The engine draws the page in a window of its own, which gets the drags.
  QCoreApplication::instance()->installEventFilter(this);
}

// --- the live bars ----------------------------------------------------------

std::shared_ptr<dalinira::audio::SpectrumTap> MediaPlayerTab::liveSound() const {
  return audioEffects_ && audioEffects_->enabled() ? audioEffects_->spectrumTap() : nullptr;
}

// What the equalizer's bars show, picture by picture, for as long as the page
// listens: per bar its height and its peak line's as little-endian 16-bit
// numbers. Ends when the effects do.
bool MediaPlayerTab::sendLive(QTcpSocket *socket) {
  const auto sound = liveSound();
  if (!sound) return false;
  socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
  socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
                "Cross-Origin-Resource-Policy: same-origin\r\nContent-Type: application/octet-stream\r\n\r\n");
  const auto spectrum = std::make_shared<LiveSpectrum>(AudioSpectrumWidget::barFrequencies());
  spectrum->start(sound);
  auto *timer = new QTimer(socket);
  timer->setTimerType(Qt::PreciseTimer);
  connect(socket, &QTcpSocket::disconnected, timer, &QTimer::stop);
  connect(timer, &QTimer::timeout, this, [this, socket, spectrum, timer] {
    if (liveSound() != spectrum->tap()) {
      timer->stop();
      socket->disconnectFromHost();
      return;
    }
    if (timer->interval() != LiveSpectrum::frameMs()) timer->setInterval(LiveSpectrum::frameMs());
    // (A page that does not read gets the newest picture later, not all of them.)
    if (!spectrum->step() || socket->bytesToWrite() > 4096) return;
    QByteArray picture;
    picture.reserve(spectrum->levels().size() * 4);
    for (const QVector<float> *heights : {&spectrum->levels(), &spectrum->peaks()})
      for (const float height : *heights) {
        const auto value = qToLittleEndian(static_cast<quint16>(std::lround(std::clamp(height, 0.0f, 1.0f) * 65535.0f)));
        picture.append(reinterpret_cast<const char *>(&value), sizeof value);
      }
    socket->write(picture);
  });
  timer->start(LiveSpectrum::frameMs());
  return true;
}

// --- files dropped on the page ----------------------------------------------

bool MediaPlayerTab::overPage(QObject *watched, const QDropEvent *event) const {
  if (!view_ || !view_->isVisible()) return false;
  if (watched == view_) return true;
  if (!watched->isWindowType() || !watched->inherits("dalinira::engine::wayland::GeckoWaylandPageWindow")) return false;
  const auto *window = static_cast<const QWindow *>(watched);
  const QWindow *top = window;
  while (top->parent()) top = top->parent();
  // (Several pages may be side by side.)
  return top == view_->window()->windowHandle() &&
         view_->rect().contains(view_->mapFromGlobal(window->mapToGlobal(event->position().toPoint())));
}

bool MediaPlayerTab::eventFilter(QObject *watched, QEvent *event) {
  const QEvent::Type type = event->type();
  if (type == QEvent::DragLeave) {
    if (dragging_ && (watched == view_ || watched->isWindowType())) {
      dragging_ = false;
      delivery_->setDropping(false);
    }
    return false;
  }
  if (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::Drop) return false;
  auto *drop = static_cast<QDropEvent *>(event);
  if (!overPage(watched, drop)) return false;
  const QStringList paths = draggedFiles(drop);
  const bool wanted = !paths.isEmpty();
  if (wanted) {
    drop->setDropAction(Qt::CopyAction);
    drop->accept();
  } else {
    drop->ignore();
  }
  const bool dragging = wanted && type != QEvent::Drop;
  if (dragging != dragging_) {
    dragging_ = dragging;
    delivery_->setDropping(dragging);
  }
  if (type == QEvent::Drop && wanted) delivery_->playlist().addPaths(paths);
  // The page itself never gets a drag: it takes files from the browser only.
  return true;
}

// --- the user's own choice --------------------------------------------------

void MediaPlayerTab::openDialog(bool folder) {
  if (dialog_) {
    dialog_->raise();
    dialog_->activateWindow();
    return;
  }
  if (!view_) return;
  auto *dialog = new QFileDialog(view_, I18n::text(folder ? QStringLiteral("media_player.add_folder")
                                                         : QStringLiteral("media_player.add_files")));
  dialog_ = dialog;
  dialog->setObjectName(QStringLiteral("media-player-dialog"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setFileMode(folder ? QFileDialog::Directory : QFileDialog::ExistingFiles);
  if (folder) {
    dialog->setOption(QFileDialog::ShowDirsOnly);
  } else {
    dialog->setNameFilters(
        {I18n::text(QStringLiteral("media_player.file_filter")) +
             QStringLiteral(" (*.mp3 *.m4a *.m4b *.aac *.flac *.wav *.ogg *.oga *.opus *.wma *.mp4 *.m4v *.webm *.mkv *.mov "
                            "*.avi *.ogv *.wmv *.mpg *.mpeg *.ts *.3gp)"),
         I18n::text(QStringLiteral("media_player.all_files")) + QStringLiteral(" (*)")});
  }
  // The desktop's dialog lists the files under "recent files", and Qt's own
  // one the visited folders: neither for a private window.
  if (services_.privateWindow) {
    dialog->setOption(QFileDialog::DontUseNativeDialog);
    // Qt saves them while the dialog is destroyed, however it was closed:
    // what was there before is put back right after that.
    QVariantMap before;
    const QSettings saved(QSettings::UserScope, QStringLiteral("QtProject"));
    for (const QString &key : {QStringLiteral("FileDialog/history"), QStringLiteral("FileDialog/lastVisited")})
      before.insert(key, saved.value(key));
    connect(dialog, &QObject::destroyed, [before] {
      QSettings settings(QSettings::UserScope, QStringLiteral("QtProject"));
      for (auto it = before.cbegin(); it != before.cend(); ++it) {
        if (it->isValid()) settings.setValue(it.key(), it.value());
        else settings.remove(it.key());
      }
    });
  }
  QString start = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
  if (!QFileInfo(start).isDir()) start = QDir::homePath();
  dialog->setDirectory(start);
  connect(dialog, &QFileDialog::finished, this, [this, dialog, start](int result) {
    const QStringList files = dialog->selectedFiles();
    // (Qt also keeps the last folder in memory for the next dialog.)
    if (services_.privateWindow) dialog->setDirectory(start);
    if (result == QDialog::Accepted) delivery_->playlist().addPaths(files);
  });
  dialog->open();
}

// --- the finished downloads -------------------------------------------------

QList<MediaPlayerTab::Download> MediaPlayerTab::downloads() const {
  struct Entry {
    QString path, root, title;
    LocalMediaPlayerKind kind;
    QDateTime when;
  };
  QList<Entry> entries;
  if (mediaDownload_) {
    for (const MediaDownloadJob &job : mediaDownload_->jobs()) {
      if (job.state != MediaDownloadState::Completed || job.outputPath.isEmpty()) continue;
      const bool video = job.kind == MediaDownloadKind::Video;
      if (!video && job.kind != MediaDownloadKind::AudioOriginal && job.kind != MediaDownloadKind::AudioConvert) continue;
      entries.append({job.outputPath, job.targetDirectory, job.title,
                      video ? LocalMediaPlayerKind::Video : LocalMediaPlayerKind::Audio, job.createdAt});
    }
  }
  if (generalDownloads_) {
    for (const GeneralDownloadJob &job : generalDownloads_->jobs()) {
      if (job.state != GeneralDownloadState::Completed) continue;
      const LocalMediaPlayerKind kind = kindByName(job.targetPath);
      if (kind != LocalMediaPlayerKind::External)
        entries.append({job.targetPath, QFileInfo(job.targetPath).absolutePath(), job.fileName, kind, job.createdAt});
    }
  }
  std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.when > b.when; });
  QList<Download> found;
  QSet<QString> seen;
  for (const Entry &entry : std::as_const(entries)) {
    if (found.size() >= kDownloadsShown) break;
    if (seen.contains(entry.path) || !LocalMediaRouting::isSafeDownloadedFile(entry.path, entry.root)) continue;
    seen.insert(entry.path);
    const QFileInfo file(entry.path);
    Download download;
    int &id = downloadIds_[entry.path];
    if (!id) id = int(downloadIds_.size());
    download.id = id;
    download.request.path = entry.path;
    download.request.allowedRoot = entry.root;
    download.request.title = entry.title.trimmed().isEmpty() ? file.completeBaseName() : entry.title;
    download.request.playerKind = entry.kind;  // a song may be in a video container (WebM)
    download.meta = QStringLiteral("%1 • %2").arg(file.suffix().toUpper(), QLocale().formattedDataSize(file.size(), 1));
    found.append(download);
  }
  return found;
}

QJsonArray MediaPlayerTab::downloadList() const {
  QJsonArray list;
  for (const Download &download : downloads())
    list.append(QJsonObject{{QStringLiteral("id"), download.id},
                            {QStringLiteral("title"), download.request.title},
                            {QStringLiteral("meta"), download.meta}});
  return list;
}

void MediaPlayerTab::chooseDownload(int id, bool play) {
  for (Download &download : downloads()) {
    if (download.id != id) continue;
    // As "Open" on the Downloads page: its content decides.
    if (LocalMediaRouting::classify(download.request.path) == LocalMediaPlayerKind::External) {
      delivery_->say(I18n::text(QStringLiteral("media_player.not_media")).arg(download.request.title));
      return;
    }
    download.request.mimeType = LocalMediaRouting::detectedMimeType(download.request.path);
    if (play) delivery_->playNow(download.request);
    else delivery_->add(download.request);
    return;
  }
}
