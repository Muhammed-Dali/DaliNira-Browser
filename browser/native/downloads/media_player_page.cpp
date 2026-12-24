#include "media_player_page.h"

#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleHints>
#include <QVBoxLayout>

#include <algorithm>

#include "core/browser_icons.h"
#include "core/browser_profile_service.h"
#include "general_download_manager.h"
#include "i18n/i18n.h"
#include "media_download_service.h"

namespace {

constexpr int kListLimit = 100;  // the newest downloads

struct Entry {
  QString path;
  QString root;
  QString title;
  LocalMediaPlayerKind kind = LocalMediaPlayerKind::External;
  QDateTime when;
};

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

// One local file from another application, or empty. A page of this browser
// can put any address into its drags, so drags of our own are refused.
QString droppedFile(const QDropEvent *event) {
  if (event->source() || !event->mimeData()->hasUrls()) return {};
  const QList<QUrl> urls = event->mimeData()->urls();
  return !urls.isEmpty() && urls.first().isLocalFile() ? urls.first().toLocalFile() : QString();
}

}  // namespace

MediaPlayerPage::MediaPlayerPage(MediaDownloadService *service, BrowserProfileService *profileService,
                                 bool privateWindow, QWidget *parent)
    : QWidget(parent),
      service_(service),
      generalDownloads_(profileService ? profileService->downloadManager() : nullptr),
      privateWindow_(privateWindow) {
  setObjectName(QStringLiteral("media-player-page"));
  setAttribute(Qt::WA_StyledBackground);
  setAcceptDrops(true);
  setAccessibleName(I18n::text(QStringLiteral("menu.media_player")));

  auto *outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  auto *scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("media-player-scroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  outer->addWidget(scroll);
  auto *content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("media-player-content"));
  auto *center = new QHBoxLayout(content);
  center->setContentsMargins(18, 20, 18, 28);
  auto *column = new QWidget(content);
  column->setMaximumWidth(900);
  column->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  center->addWidget(column);
  center->setAlignment(column, Qt::AlignTop);
  auto *layout = new QVBoxLayout(column);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(12);
  scroll->setWidget(content);

  auto *title = new QLabel(I18n::text(QStringLiteral("menu.media_player")), column);
  title->setObjectName(QStringLiteral("media-player-title"));
  layout->addWidget(title);

  dropCard_ = new QFrame(column);
  dropCard_->setObjectName(QStringLiteral("media-player-drop"));
  auto *dropLayout = new QVBoxLayout(dropCard_);
  dropLayout->setContentsMargins(20, 24, 20, 24);
  dropLayout->setSpacing(12);
  auto *hint = new QLabel(I18n::text(QStringLiteral("media_player.drop_hint")), dropCard_);
  hint->setObjectName(QStringLiteral("media-player-hint"));
  hint->setAlignment(Qt::AlignCenter);
  hint->setWordWrap(true);
  dropLayout->addWidget(hint);
  openButton_ = new QPushButton(BrowserIcons::icon(BrowserIcon::FolderOpen),
                                I18n::text(QStringLiteral("media_player.open_file")), dropCard_);
  openButton_->setObjectName(QStringLiteral("media-player-open"));
  openButton_->setMinimumHeight(38);
  connect(openButton_, &QPushButton::clicked, this, &MediaPlayerPage::chooseFile);
  dropLayout->addWidget(openButton_, 0, Qt::AlignHCenter);
  message_ = new QLabel(dropCard_);
  message_->setObjectName(QStringLiteral("media-player-message"));
  message_->setAlignment(Qt::AlignCenter);
  message_->setWordWrap(true);
  message_->setTextFormat(Qt::PlainText);
  message_->hide();
  dropLayout->addWidget(message_);
  layout->addWidget(dropCard_);

  auto *heading = new QLabel(I18n::text(QStringLiteral("media_player.downloaded")), column);
  heading->setObjectName(QStringLiteral("media-player-heading"));
  layout->addWidget(heading);
  listLayout_ = new QVBoxLayout;
  listLayout_->setSpacing(6);
  layout->addLayout(listLayout_);

  // Download progress reports arrive many times a second.
  refreshTimer_.setSingleShot(true);
  refreshTimer_.setInterval(250);
  connect(&refreshTimer_, &QTimer::timeout, this, &MediaPlayerPage::refreshList);
  const auto later = [this] { if (isVisible() && !refreshTimer_.isActive()) refreshTimer_.start(); };
  if (service_) connect(service_, &MediaDownloadService::jobsChanged, this, later);
  if (generalDownloads_) connect(generalDownloads_, &GeneralDownloadManager::jobsChanged, this, later);

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  setProperty("lightTheme", QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light);
  connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme scheme) {
    setProperty("lightTheme", scheme == Qt::ColorScheme::Light);
    const QString sheet = styleSheet();
    setStyleSheet({});
    setStyleSheet(sheet);
  });
#endif
  setStyleSheet(QStringLiteral(R"CSS(
    #media-player-page, #media-player-content, #media-player-scroll { background:#10151c; color:#edf2f7; border:0; }
    #media-player-title { color:#f4f7fb; font-size:24px; font-weight:750; }
    #media-player-hint, #media-player-empty, #media-player-meta { color:#9eabba; font-size:13px; }
    #media-player-message { color:#ffabb4; font-size:13px; }
    #media-player-heading { color:#8ab4f8; font-size:11px; font-weight:750; letter-spacing:1px; }
    QFrame#media-player-drop { background:#181f28; border:1px dashed #3a4a5a; border-radius:12px; }
    QFrame#media-player-drop[dropping="true"] { background:#1c2a39; border-color:#70b4f4; }
    QFrame#media-player-row { background:#151c24; border:0; border-radius:10px; }
    #media-player-row-title { color:#edf3f8; font-size:14px; font-weight:650; }
    QPushButton { background:#242e39; color:#e9f0f7; border:1px solid #354352; border-radius:9px; padding:6px 14px; }
    QPushButton:hover { background:#2d3a47; border-color:#4a5d70; }
    QPushButton:focus { border-color:#70b4f4; }
    QPushButton#media-player-open { background:#2476c7; color:#ffffff; border-color:#2476c7; font-weight:700; }
    QPushButton#media-player-open:hover { background:#2e86d9; }
    #media-player-page[lightTheme="true"], #media-player-page[lightTheme="true"] #media-player-content,
    #media-player-page[lightTheme="true"] #media-player-scroll { background:#f4f7fa; color:#18222d; }
    #media-player-page[lightTheme="true"] #media-player-title,
    #media-player-page[lightTheme="true"] #media-player-row-title { color:#17212c; }
    #media-player-page[lightTheme="true"] #media-player-hint, #media-player-page[lightTheme="true"] #media-player-empty,
    #media-player-page[lightTheme="true"] #media-player-meta { color:#5d6b79; }
    #media-player-page[lightTheme="true"] #media-player-message { color:#a92f3a; }
    #media-player-page[lightTheme="true"] #media-player-heading { color:#1764a8; }
    #media-player-page[lightTheme="true"] QFrame#media-player-drop { background:#ffffff; border-color:#b7c4d0; }
    #media-player-page[lightTheme="true"] QFrame#media-player-drop[dropping="true"] { background:#e4eef8; border-color:#3988ca; }
    #media-player-page[lightTheme="true"] QFrame#media-player-row { background:#ffffff; }
    #media-player-page[lightTheme="true"] QPushButton { background:#eef2f6; color:#17212c; border-color:#cbd5df; }
    #media-player-page[lightTheme="true"] QPushButton#media-player-open { background:#176fbd; color:#ffffff; border-color:#176fbd; }
  )CSS"));
  refreshList();
}

void MediaPlayerPage::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  refreshList();
}

void MediaPlayerPage::showMessage(const QString &text) {
  message_->setText(text);
  message_->setVisible(!text.isEmpty());
}

bool MediaPlayerPage::openChosenFile(const QString &path) {
  const std::optional<LocalMediaOpenRequest> request = LocalMediaRouting::chosenFileRequest(path);
  showMessage(request ? QString()
                      : I18n::text(QStringLiteral("media_player.not_media")).arg(QFileInfo(path).fileName()));
  if (!request) return false;
  emit openRequested(*request);
  return true;
}

void MediaPlayerPage::chooseFile() {
  if (dialog_) {
    dialog_->raise();
    dialog_->activateWindow();
    return;
  }
  auto *dialog = new QFileDialog(this, I18n::text(QStringLiteral("media_player.open_file")));
  dialog_ = dialog;
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setFileMode(QFileDialog::ExistingFile);
  dialog->setNameFilters(
      {I18n::text(QStringLiteral("media_player.file_filter")) +
           QStringLiteral(" (*.mp3 *.m4a *.m4b *.aac *.flac *.wav *.ogg *.oga *.opus *.wma *.mp4 *.m4v *.webm *.mkv *.mov "
                          "*.avi *.ogv *.wmv *.mpg *.mpeg *.ts *.3gp)"),
       I18n::text(QStringLiteral("media_player.all_files")) + QStringLiteral(" (*)")});
  // The desktop's dialog lists the file under "recent files", and Qt's own
  // one the visited folders: neither for a private window.
  if (privateWindow_) dialog->setOption(QFileDialog::DontUseNativeDialog);
  const QStringList visited = dialog->history();
  QString start = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
  if (!QFileInfo(start).isDir()) start = QDir::homePath();
  dialog->setDirectory(start);
  connect(dialog, &QFileDialog::finished, this, [this, dialog, visited, start](int result) {
    const QStringList files = dialog->selectedFiles();
    if (privateWindow_) {
      // (Qt saves the last folder and the history when the dialog goes.)
      dialog->setDirectory(start);
      dialog->setHistory(visited);
    }
    if (result == QDialog::Accepted && !files.isEmpty()) openChosenFile(files.first());
  });
  dialog->open();
}

void MediaPlayerPage::setDropHighlight(bool on) {
  dropCard_->setProperty("dropping", on);
  dropCard_->style()->unpolish(dropCard_);
  dropCard_->style()->polish(dropCard_);
}

void MediaPlayerPage::dragEnterEvent(QDragEnterEvent *event) {
  if (droppedFile(event).isEmpty()) return;
  event->setDropAction(Qt::CopyAction);
  event->accept();
  setDropHighlight(true);
}

void MediaPlayerPage::dragLeaveEvent(QDragLeaveEvent *) { setDropHighlight(false); }

void MediaPlayerPage::dropEvent(QDropEvent *event) {
  setDropHighlight(false);
  const QString path = droppedFile(event);
  if (path.isEmpty()) return;
  event->setDropAction(Qt::CopyAction);
  event->accept();
  openChosenFile(path);
}

void MediaPlayerPage::refreshList() {
  QVector<Entry> entries;
  if (service_) {
    for (const MediaDownloadJob &job : service_->jobs()) {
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
  QStringList shown;
  QVector<Entry> present;
  for (const Entry &entry : std::as_const(entries)) {
    if (present.size() >= kListLimit) break;
    if (shown.contains(entry.path) || !LocalMediaRouting::isSafeDownloadedFile(entry.path, entry.root)) continue;
    present.append(entry);
    shown.append(entry.path);
  }
  if (shown == shown_ && listLayout_->count() > 0) return;
  shown_ = shown;
  while (QLayoutItem *item = listLayout_->takeAt(0)) {
    if (item->widget()) item->widget()->deleteLater();
    delete item;
  }
  if (present.isEmpty()) {
    auto *empty = new QLabel(I18n::text(QStringLiteral("media_player.no_downloads")), this);
    empty->setObjectName(QStringLiteral("media-player-empty"));
    empty->setWordWrap(true);
    listLayout_->addWidget(empty);
    return;
  }
  for (const Entry &entry : std::as_const(present)) {
    auto *row = new QFrame(this);
    row->setObjectName(QStringLiteral("media-player-row"));
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(14, 10, 14, 10);
    rowLayout->setSpacing(12);
    auto *icon = new QLabel(row);
    icon->setPixmap(BrowserIcons::icon(entry.kind == LocalMediaPlayerKind::Video ? BrowserIcon::Video : BrowserIcon::Music)
                        .pixmap(24, 24));
    rowLayout->addWidget(icon);
    const QFileInfo file(entry.path);
    const QString name = entry.title.trimmed().isEmpty() ? file.completeBaseName() : entry.title;
    auto *text = new QVBoxLayout;
    text->setSpacing(2);
    auto *title = new QLabel(name, row);
    title->setObjectName(QStringLiteral("media-player-row-title"));
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    title->setToolTip(entry.path.toHtmlEscaped());
    auto *meta = new QLabel(QStringLiteral("%1 • %2").arg(file.suffix().toUpper(),
                                                          QLocale().formattedDataSize(file.size(), 1)), row);
    meta->setObjectName(QStringLiteral("media-player-meta"));
    text->addWidget(title);
    text->addWidget(meta);
    rowLayout->addLayout(text, 1);
    auto *play = new QPushButton(BrowserIcons::icon(BrowserIcon::Play), I18n::text(QStringLiteral("media_player.play")), row);
    play->setAccessibleName(I18n::text(QStringLiteral("media_player.play")) + QStringLiteral(": ") + name);
    connect(play, &QPushButton::clicked, this, [this, entry, name] {
      // As "Open" on the Downloads page.
      const bool media = LocalMediaRouting::isSafeDownloadedFile(entry.path, entry.root) &&
                         LocalMediaRouting::classify(entry.path) != LocalMediaPlayerKind::External;
      showMessage(media ? QString() : I18n::text(QStringLiteral("media_player.not_media")).arg(name));
      if (!media) return;
      LocalMediaOpenRequest request;
      request.path = entry.path;
      request.allowedRoot = entry.root;
      request.title = name;
      request.mimeType = LocalMediaRouting::detectedMimeType(entry.path);
      request.playerKind = entry.kind;  // a song may be in a video container (WebM)
      emit openRequested(request);
    });
    rowLayout->addWidget(play);
    listLayout_->addWidget(row);
  }
}
