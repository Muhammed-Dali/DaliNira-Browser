#include "local_media_delivery.h"
#include "local_media_player_page.h"
#include "download_desktop_actions.h"
#include <QLocalSocket>
#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>
#include <QUuid>
#include <QFileInfo>
#include <QRegularExpression>
#include <memory>
#include <sys/socket.h>
#include <unistd.h>
#include <QSet>
#include <QProcess>
#include <QStandardPaths>
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImageReader>
#include <QCoreApplication>
#include "i18n/i18n.h"

namespace {
QSet<QUrl> activePlayers;

quint32 number32(const QByteArray &bytes, qsizetype at) {
  return at >= 0 && at + 4 <= bytes.size() ? qFromBigEndian<quint32>(bytes.constData() + at) : 0;
}

// A piped MP4 does not say how long it will be, and the engine treats such
// media as endless: no media keys, no speaker on the tab, no protection from
// tab sleep. Adds the length ("mehd") to the header at the start of `head`.
// False while the header is incomplete.
bool addLength(QByteArray &head, double seconds) {
  const auto boxAt = [&](qsizetype from, qsizetype end, const char *name) -> qsizetype {
    for (qsizetype at = from; at + 8 <= end;) {
      const quint32 size = number32(head, at);
      if (head.mid(at + 4, 4) == name) return at;
      if (size < 8) return -1;
      at += size;
    }
    return -1;
  };
  const qsizetype moov = boxAt(0, head.size(), "moov");
  if (moov < 0) return head.size() > 1024 * 1024;  // not what is expected: as it is
  const qsizetype end = moov + number32(head, moov);
  if (end > head.size()) return false;
  const qsizetype mvhd = boxAt(moov + 8, end, "mvhd"), mvex = boxAt(moov + 8, end, "mvex");
  const quint32 scale = mvhd < 0 || head.at(mvhd + 8) != 0 ? 0 : number32(head, mvhd + 20);
  if (mvex < 0 || !scale || boxAt(mvex + 8, mvex + number32(head, mvex), "mehd") >= 0) return true;
  QByteArray mehd(16, '\0');
  qToBigEndian<quint32>(16, mehd.data());
  mehd.replace(4, 4, "mehd");
  qToBigEndian<quint32>(quint32(qBound(0.0, seconds * scale, 4e9)), mehd.data() + 12);
  for (const qsizetype box : {moov, mvex}) qToBigEndian<quint32>(number32(head, box) + 16, head.data() + box);
  head.insert(mvex + 8, mehd);
  return true;
}
}
LocalMediaDelivery::~LocalMediaDelivery() { activePlayers.remove(url_); }
bool LocalMediaDelivery::ownsPlayerUrl(const QUrl &url) { return activePlayers.contains(url.adjusted(QUrl::RemoveFragment)); }

LocalMediaDelivery::LocalMediaDelivery(QObject *parent) : QTcpServer(parent) {
  setMaxPendingConnections(16);
  connect(this, &QTcpServer::newConnection, this, &LocalMediaDelivery::acceptClient);
}

bool LocalMediaDelivery::open(const LocalMediaOpenRequest &request, bool embeddedFullscreen) {
  if (!LocalMediaRouting::isSafeDownloadedFile(request.path, request.allowedRoot) ||
      request.playerKind == LocalMediaPlayerKind::External) return false;
  allowedRoot_ = request.allowedRoot;
  media_.setFileName(QFileInfo(request.path).canonicalFilePath());
  if (!media_.open(QIODevice::ReadOnly) || !listen(QHostAddress::LocalHost, 0)) return false;
  token_ = QUuid::createUuid().toString(QUuid::Id128).toLatin1();
  url_ = QUrl(QStringLiteral("http://127.0.0.1:%1/%2/player").arg(serverPort()).arg(QString::fromLatin1(token_)));
  mime_ = LocalMediaRouting::detectedMimeType(media_.fileName(), {}).toLatin1();
  video_ = request.playerKind == LocalMediaPlayerKind::Video;
  if (!mime_.startsWith("audio/") && !mime_.startsWith("video/") && mime_ != "application/ogg")
    mime_ = "application/octet-stream";
  QUrl mediaUrl(url_); mediaUrl.setPath(QStringLiteral("/%1/media").arg(QString::fromLatin1(token_)));
  // All assets are inert inline markup. The page has no local-file or remote-network access.
  html_ = LocalMediaPlayerPage::playerHtml(request, mediaUrl, true, {}, true).toUtf8();
  // Native engine bootstrap must own the element before this trusted page
  // starts playback (Gecko's typed bootstrap completes after document load).
  html_.replace(" autoplay ", " ");
  html_.replace("m.play().catch(()=>{});", R"JS((async () => {
    const enginePlay=m.play.bind(m);
    // Files the engine cannot play: the browser converts them while they
    // play. The page then sees one long file: the time and length below are
    // the file's, each jump starts a new stream.
    let info=null, converting=false, offset=0, target=-1, wanted=true, timer=0;
    const time=Object.getOwnPropertyDescriptor(HTMLMediaElement.prototype,'currentTime');
    const ask=async()=>{
      for (let i=0; !info && i<100; ++i) {
        const answer=await fetch('convert',{cache:'no-store'});
        if (answer.status===200) info=await answer.json();
        else await new Promise(resolve=>setTimeout(resolve,150));
      }
      return info||{ok:false};
    };
    const jump=async()=>{
      const at=target;
      let from=at;
      try { from=Number(await (await fetch('keyframe?t='+at.toFixed(3))).text()); } catch (_) {}
      if (at!==target) return;
      offset=Number.isFinite(from)?from:at; target=-1; reached=offset;
      m.src='stream?t='+offset.toFixed(3);
      m.playbackRate=speed;
      if (wanted) enginePlay().catch(playFailed);
    };
    let speed=1;
    m.addEventListener('ratechange',()=>{ if (m.readyState>0) speed=m.playbackRate; });
    const seek=(to,wait)=>{
      if (target<0) wanted=wanted||!m.paused;
      target=Math.max(0,Math.min(to,Math.max(0,info.duration-0.5)));
      clearTimeout(timer); timer=setTimeout(jump,wait);
    };
    const start=async()=>{
      if (!(await ask()).ok) {
        if (info && info.reason==='no-ffmpeg') document.getElementById('error').textContent=@@NO_FFMPEG@@;
        converting='failed'; showProblem(true); return;
      }
      converting=true;
      const at=time.get.call(m)||0;
      Object.defineProperty(m,'currentTime',{configurable:true,get:()=>target>=0?target:offset+time.get.call(m),set:to=>seek(Number(to)||0,200)});
      if (info.duration>0) Object.defineProperty(m,'duration',{configurable:true,get:()=>info.duration});
      Object.defineProperty(m,'buffered',{configurable:true,get:()=>({length:0})});
      const media=navigator.mediaSession;
      if (media && info.duration>0) {
        m.addEventListener('timeupdate',()=>{ try { media.setPositionState({duration:info.duration,playbackRate:m.playbackRate||1,position:Math.min(m.currentTime,info.duration)}); } catch (_) {} });
        media.setActionHandler('seekto',e=>{ m.currentTime=e.seekTime; });
        media.setActionHandler('seekbackward',e=>{ m.currentTime-=e.seekOffset||10; });
        media.setActionHandler('seekforward',e=>{ m.currentTime+=e.seekOffset||10; });
      }
      m.dataset.converted='true';
      seek(at,0);
    };
    // The page has a problem to show: true when a conversion takes over.
    window.daliniraConvert=()=>{
      if (converting) return converting==='starting';
      converting='starting'; start();
      return true;
    };
    // It plays, but without its picture or its sound.
    m.addEventListener('loadeddata',async()=>{
      if (converting || (m.mozHasAudio!==false && (m.tagName!=='VIDEO' || m.videoWidth))) return;
      const found=await ask();
      if (!converting && found.ok && ((found.picture && !m.videoWidth) || (found.sound && m.mozHasAudio===false))) window.daliniraConvert();
    });
    const nativePlay=()=>{
      wanted=true;
      if (converting==='starting' || (converting===true && target>=0)) return Promise.resolve();
      if (converting===true && m.ended) { seek(0,0); return Promise.resolve(); }
      return enginePlay();
    };
    // The conversion broke off long before the end (then the engine jumps to it).
    let reached=0;
    m.addEventListener('timeupdate',()=>{ if (target<0 && !m.ended) reached=m.currentTime; });
    m.addEventListener('ended',()=>{
      if (converting===true && target<0 && Math.max(reached,offset)<info.duration*0.9-3) setTimeout(()=>showProblem(true));
    });
    m.addEventListener('pause',()=>{ if (target<0 && !m.ended) wanted=false; });
    const pause=ms=>new Promise(resolve=>setTimeout(resolve,ms));
    const routed=async(timeout)=>{
      const controller=new AbortController(), timer=setTimeout(()=>controller.abort(),timeout);
      try { return (await fetch('audio-ready',{signal:controller.signal})).status===204; }
      catch (_) { return false; }
      finally { clearTimeout(timer); }
    };
    // The sound effects get a moment to be ready. Without them the file plays
    // too: Play pressed meanwhile starts when the wait is over.
    const started=(async()=>{
      for (const end=Date.now()+2000; Date.now()<end; await pause(100)) if (await routed(500)) return true;
      return false;
    })();
    m.play=()=>started.then(()=>nativePlay());
    let effects=await started;
    m.dataset.audioReady=String(effects);
    m.play=()=>nativePlay();
    nativePlay().catch(err=>{ if (err.name==='NotSupportedError') playFailed(err); });
    for (let attempt=0; !effects && attempt<20; ++attempt) { await pause(1000); effects=await routed(1000); }
    m.dataset.audioReady=String(effects);
  })();)JS");
  if (embeddedFullscreen) {
    html_.replace(" playsinline ", " playsinline disablepictureinpicture ");
    // Keep Gecko's embedded widget in its Qt parent. A native Gecko chrome
    // fullscreen transition cannot fullscreen that foreign parent window.
    html_.replace("<head>", R"JS(<head><script>
let fullscreenRequests=Promise.resolve(), fullscreenSerial=0, fullscreenPending=0;
function applyEmbeddedFullscreen(on){
    if(document.documentElement.classList.contains('embedded-fullscreen')!==on){
      document.documentElement.classList.toggle('embedded-fullscreen',on);
      document.dispatchEvent(new Event('fullscreenchange'));
    }
}
window.__daliniraEmbeddedFullscreen = function(mode) {
  if(mode==='state' && fullscreenPending) return fullscreenRequests;
  const serial=++fullscreenSerial;
  const previous=document.documentElement.classList.contains('embedded-fullscreen');
  if(mode!=='state') applyEmbeddedFullscreen(mode==='on');
  ++fullscreenPending;
  fullscreenRequests=fullscreenRequests.catch(()=>{}).then(async()=>{
    try {
      const r=await fetch('fullscreen/'+mode,{method:'POST',headers:{'X-DaliNira-Player':'1'}});
      if(!r.ok) throw new Error('Fullscreen request refused');
      const on=(await r.text())==='1';
      if(serial===fullscreenSerial) applyEmbeddedFullscreen(on);
    } catch (_) { if(serial===fullscreenSerial) applyEmbeddedFullscreen(previous); }
    finally { --fullscreenPending; }
  });
  return fullscreenRequests;
};
document.addEventListener('keydown', e=>{ if(e.key==='Escape') window.__daliniraEmbeddedFullscreen('off'); });
setInterval(()=>{ if(document.documentElement.classList.contains('embedded-fullscreen')) window.__daliniraEmbeddedFullscreen('state'); },500);
</script>)JS");
  }
  html_.replace("media-src file: blob:", "media-src 'self' blob:");
  html_.replace("img-src data: file: https: http:", "img-src data:");
  html_.replace("style-src 'unsafe-inline'", "connect-src 'self'; base-uri 'none'; form-action 'none'; style-src 'unsafe-inline'");
  const QByteArray external = "<button type=\"button\" id=\"external-open\" class=\"external-btn\">@@EXTERNAL_LABEL@@</button><script>document.getElementById('external-open').onclick=()=>fetch('external',{method:'POST',headers:{'X-DaliNira-Player':'1'}});</script>";
  html_.replace("href=\"dalinira://audio-effects\"", "href=\"#\" onclick=\"fetch('effects',{method:'POST',headers:{'X-DaliNira-Player':'1'}});return false\"");
  html_.replace("</main>", external + "</main>");
  html_.replace("@@NO_FFMPEG@@", QJsonDocument(QJsonArray{dalinira::i18n::I18n::text(QStringLiteral("media_player.needs_ffmpeg"))})
                    .toJson(QJsonDocument::Compact).replace('<', "\\u003c").append("[0]"));
  html_.replace("@@EXTERNAL_LABEL@@", dalinira::i18n::I18n::text(QStringLiteral("media_player.open_external")).toHtmlEscaped().toUtf8());
  html_.replace("</body>", R"JS(<script>
(() => {
  let attempts = 0;
  async function cover() {
    try {
      const response = await fetch('artwork', {cache:'no-store'});
      if (response.status === 202 && ++attempts < 24) { setTimeout(cover, 500); return; }
      if (!response.ok || response.status !== 200) return;
      const bytes = await response.blob();
      if (bytes.size > 2 * 1024 * 1024) return;
      const reader = new FileReader();
      reader.onload = () => {
        const img = document.getElementById('cover');
        img.onload = () => { img.style.display='block'; document.getElementById('cover-placeholder').style.display='none'; };
        img.src = reader.result;
      };
      reader.readAsDataURL(bytes);
    } catch (_) {}
  }
  cover();
})();
</script></body>)JS");
  activePlayers.insert(url_);
  QTimer::singleShot(0, this, &LocalMediaDelivery::extractArtwork);
  return true;
}
QUrl LocalMediaDelivery::playerUrl() const { return url_; }

QStringList LocalMediaDelivery::confinedInput() const {
  // Force a recognized container demuxer: downloaded playlists must never
  // become an ffmpeg file/network traversal mechanism.
  static const QHash<QByteArray, QString> formats{{"audio/mpeg", "mp3"}, {"audio/mp3", "mp3"}, {"audio/mp2", "mp3"},
    {"video/mp4", "mov"}, {"audio/mp4", "mov"}, {"audio/x-m4a", "mov"}, {"audio/x-m4b", "mov"}, {"video/x-m4v", "mov"},
    {"video/quicktime", "mov"}, {"video/3gpp", "mov"}, {"video/3gpp2", "mov"}, {"audio/3gpp", "mov"},
    {"video/webm", "matroska"}, {"audio/webm", "matroska"}, {"video/x-matroska", "matroska"}, {"video/matroska", "matroska"},
    {"audio/x-matroska", "matroska"}, {"audio/matroska", "matroska"},
    {"audio/flac", "flac"}, {"audio/x-flac", "flac"}, {"audio/aac", "aac"}, {"audio/ac3", "ac3"},
    {"audio/wav", "wav"}, {"audio/x-wav", "wav"}, {"audio/vnd.wave", "wav"}, {"audio/x-aiff", "aiff"}, {"audio/aiff", "aiff"},
    {"audio/x-ms-wma", "asf"}, {"video/x-ms-wmv", "asf"}, {"video/vnd.avi", "avi"}, {"video/x-msvideo", "avi"},
    {"video/avi", "avi"}, {"video/x-flv", "flv"}, {"video/mpeg", "mpeg"}, {"video/mp2t", "mpegts"}, {"application/ogg", "ogg"}};
  const QString format = mime_.endsWith("ogg") ? QStringLiteral("ogg") : formats.value(mime_);
  if (format.isEmpty()) return {};
  QString input = media_.fileName();
#ifdef Q_OS_LINUX
  // Reopen the validated descriptor, rather than resolving a path again if a
  // download is renamed/replaced while the program starts.
  input = QStringLiteral("/proc/%1/fd/%2").arg(QCoreApplication::applicationPid()).arg(media_.handle());
#endif
  return {"-max_alloc", "67108864", "-max_pixels", "16777216", "-probesize", "2097152", "-analyzeduration", "2000000",
          "-protocol_whitelist", "file", "-f", format, "-i", input};
}

void LocalMediaDelivery::runHelper(const QString &program, const QStringList &arguments,
                                   std::function<void(const QByteArray &)> done) {
  auto *process = new QProcess(this);
  auto bytes = std::make_shared<QByteArray>();
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  connect(process, &QProcess::readyReadStandardOutput, this, [process, bytes] {
    *bytes += process->readAllStandardOutput();
    if (bytes->size() > 256 * 1024) { bytes->clear(); process->kill(); }
  });
  connect(process, &QProcess::errorOccurred, this, [process, done](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;  // else finished() follows
    process->deleteLater();
    done({});
  });
  connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [process, bytes, done](int code, QProcess::ExitStatus status) {
    process->deleteLater();
    done(code == 0 && status == QProcess::NormalExit ? *bytes : QByteArray());
  });
  QTimer::singleShot(8000, process, [process] { if (process->state() != QProcess::NotRunning) process->kill(); });
  process->start(program, arguments);
}

void LocalMediaDelivery::probe() {
  if (probed_) return;
  probed_ = true;
  const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (ffprobe.isEmpty() || ffmpeg.isEmpty()) { conversion_ = R"({"ok":false,"reason":"no-ffmpeg"})"; return; }
  const QStringList input = confinedInput();
  if (input.isEmpty()) { conversion_ = R"({"ok":false,"reason":"unsupported"})"; return; }
  runHelper(ffprobe, QStringList{"-v", "error"} + input +
      QStringList{"-show_entries", "format=duration,start_time:stream=codec_type,codec_name,pix_fmt:stream_disposition=attached_pic", "-of", "json"},
      [this, ffmpeg](const QByteArray &output) {
    const QJsonObject found = QJsonDocument::fromJson(output).object();
    for (const QJsonValue &value : found.value("streams").toArray()) {
      const QJsonObject stream = value.toObject();
      const QString type = stream.value("codec_type").toString(), codec = stream.value("codec_name").toString();
      if (type == QLatin1String("audio") && !hasSound_) {
        hasSound_ = true;
        aacSound_ = codec == QLatin1String("aac");
        copySound_ = QStringList{"aac", "mp3", "opus", "flac"}.contains(codec);
      }
      if (video_ && type == QLatin1String("video") && !hasPicture_ &&
          stream.value("disposition").toObject().value("attached_pic").toInt() == 0) {
        hasPicture_ = true;
        copyPicture_ = QStringList{"h264", "vp9", "av1"}.contains(codec) &&
                       stream.value("pix_fmt").toString() == QLatin1String("yuv420p");
      }
    }
    const QJsonObject format = found.value("format").toObject();
    startTime_ = format.value("start_time").toString().toDouble();
    if (!hasSound_ && !hasPicture_) { conversion_ = R"({"ok":false,"reason":"unsupported"})"; return; }
    duration_ = format.value("duration").toString().toDouble();
    const auto ready = [this] {
      convertible_ = true;
      conversion_ = QJsonDocument(QJsonObject{{"ok", true}, {"duration", duration_}, {"picture", hasPicture_}, {"sound", hasSound_}})
                        .toJson(QJsonDocument::Compact);
    };
    if (!hasPicture_ || copyPicture_) { ready(); return; }
    // The picture has to be encoded: with what this ffmpeg has.
    runHelper(ffmpeg, {"-hide_banner", "-v", "error", "-encoders"}, [this, ready](const QByteArray &encoders) {
      x264_ = encoders.contains(" libx264 ");
      if (x264_ || encoders.contains(" libvpx ")) ready();
      else conversion_ = R"({"ok":false,"reason":"unsupported"})";
    });
  });
}

// A copied picture can only start at a keyframe: tells the page where the one
// before `at` is, so that the shown time stays right.
void LocalMediaDelivery::sendKeyframe(QTcpSocket *socket, double at) {
  const QPointer<QTcpSocket> client(socket);
  const auto answer = [client](double seconds) {
    if (!client) return;
    const QByteArray body = QByteArray::number(qMax(0.0, seconds), 'f', 3);
    client->write("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: text/plain\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
    client->disconnectFromHost();
  };
  if (!hasPicture_ || !copyPicture_ || at <= 0) { answer(at); return; }
  runHelper(QStandardPaths::findExecutable(QStringLiteral("ffprobe")),
            QStringList{"-v", "error"} + confinedInput() +
                QStringList{"-select_streams", "v:0", "-read_intervals", QString::number(at + startTime_, 'f', 3) + QStringLiteral("%+#1"),
                            "-show_entries", "packet=pts_time", "-of", "csv=p=0"},
            [this, answer, at](const QByteArray &output) {
    bool ok = false;
    const double found = output.trimmed().split('\n').first().split(',').first().toDouble(&ok) - startTime_;
    answer(ok && found <= at ? found : at);
  });
}

void LocalMediaDelivery::streamConverted(QTcpSocket *socket, double from) {
  if (converter_) converter_->kill();  // one at a time
  const bool mp4 = !hasPicture_ || copyPicture_ || x264_;
  auto *process = new QProcess(socket);
  converter_ = process;
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  // QProcess reads all it can get. Through a socket with a bounded buffer
  // ffmpeg has to wait: it runs only as far ahead as is played.
  int ends[2];
  if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) { socket->abort(); return; }
  auto *output = new QLocalSocket(process);
  output->setReadBufferSize(256 * 1024);
  output->setSocketDescriptor(ends[0], QLocalSocket::ConnectedState, QIODevice::ReadOnly);
  process->setStandardOutputFile(QProcess::nullDevice());
  process->setChildProcessModifier([out = ends[1]] { ::dup2(out, STDOUT_FILENO); });
  QStringList arguments{"-nostdin", "-v", "error", "-threads", "4", "-filter_threads", "2"};
  if (from > 0) arguments << "-ss" << QString::number(from + (copyPicture_ ? 0.001 : 0.0), 'f', 3);
  arguments += confinedInput();
  if (hasPicture_) {
    arguments << "-map" << "0:v:0";
    if (copyPicture_) arguments << "-c:v" << "copy";
    else {
      arguments << "-vf" << "scale=trunc(min(1920\\,iw)/2)*2:-2" << "-pix_fmt" << "yuv420p" << "-threads" << "4";
      if (x264_) arguments << "-c:v" << "libx264" << "-preset" << "ultrafast" << "-crf" << "21" << "-g" << "50";
      else arguments << "-c:v" << "libvpx" << "-deadline" << "realtime" << "-cpu-used" << "8" << "-b:v" << "4M" << "-g" << "50";
    }
  }
  if (hasSound_) {
    arguments << "-map" << "0:a:0";
    if (mp4 && copySound_) {
      arguments << "-c:a" << "copy";
      // MPEG-TS and .aac files carry AAC with headers that MP4 does not take.
      if (aacSound_) arguments << "-bsf:a" << "aac_adtstoasc";
    }
    else if (mp4) arguments << "-c:a" << "aac" << "-b:a" << "192k" << "-ac" << "2";
    else arguments << "-c:a" << "libopus" << "-b:a" << "160k" << "-ac" << "2";
  }
  arguments << "-map_metadata" << "-1" << "-map_chapters" << "-1" << "-sn" << "-dn";
  // (delay_moov: the header waits for what the sound's filter finds out.)
  if (mp4) arguments << "-movflags" << "delay_moov+default_base_moof+frag_keyframe" << "-frag_duration" << "1000000" << "-f" << "mp4";
  else arguments << "-f" << "webm";
  arguments << "pipe:1";
  socket->write(QByteArray("HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nAccept-Ranges: none\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: ") +
                (hasPicture_ ? "video/" : "audio/") + (mp4 ? "mp4" : "webm") + "\r\n\r\n");
  auto head = std::make_shared<QByteArray>();
  const auto ready = std::make_shared<bool>(!mp4 || duration_ <= from);
  const auto pump = [socket, output, head, ready, left = duration_ - from] {
    if (!*ready) {
      *head += output->readAll();
      if (!addLength(*head, left) && output->state() == QLocalSocket::ConnectedState) return;
      *ready = true;
      socket->write(*head);
      head->clear();
    }
    while (output->bytesAvailable() > 0 && socket->bytesToWrite() < 256 * 1024) socket->write(output->read(64 * 1024));
    if (output->state() != QLocalSocket::ConnectedState && output->bytesAvailable() == 0) socket->disconnectFromHost();
  };
  connect(output, &QLocalSocket::readyRead, socket, pump);
  connect(output, &QLocalSocket::disconnected, socket, pump);
  connect(process, &QProcess::errorOccurred, socket, [socket](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) socket->abort();
  });
  connect(socket, &QTcpSocket::bytesWritten, output, pump);
  connect(socket, &QTcpSocket::disconnected, process, [process] { process->kill(); });
  process->start(QStandardPaths::findExecutable(QStringLiteral("ffmpeg")), arguments);
  ::close(ends[1]);
}

void LocalMediaDelivery::extractArtwork() {
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (ffmpeg.isEmpty() || !LocalMediaRouting::isSafeDownloadedFile(media_.fileName(), allowedRoot_)) return;
  const QStringList input = confinedInput();
  if (input.isEmpty()) return;
  artworkPending_ = true;
  auto *process = new QProcess(this);
  auto bytes = std::make_shared<QByteArray>();
  process->setStandardInputFile(QProcess::nullDevice());
  process->setStandardErrorFile(QProcess::nullDevice());
  process->setProgram(ffmpeg);
  process->setArguments(QStringList{"-nostdin", "-v", "error", "-threads", "1", "-filter_threads", "1"} + input +
    QStringList{"-map", "0:v:0", "-frames:v", "1",
    "-vf", "scale=640:640:force_original_aspect_ratio=decrease", "-threads", "1",
    "-f", "image2pipe", "-c:v", "png", "pipe:1"});
  connect(process, &QProcess::readyReadStandardOutput, this, [process, bytes] {
    *bytes += process->readAllStandardOutput();
    if (bytes->size() > 2 * 1024 * 1024) { bytes->clear(); process->kill(); }
  });
  connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) { artworkPending_ = false; });
  connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [this, process, bytes](int code, QProcess::ExitStatus status) {
    artworkPending_ = false;
    if (code == 0 && status == QProcess::NormalExit && !bytes->isEmpty() && bytes->size() <= 2 * 1024 * 1024) {
      QBuffer buffer(bytes.get()); buffer.open(QIODevice::ReadOnly);
      QImageReader reader(&buffer, "PNG");
      const QSize size = reader.size();
      if (size.isValid() && size.width() <= 640 && size.height() <= 640 && !reader.read().isNull()) artwork_ = *bytes;
    }
    process->deleteLater();
  });
  QTimer::singleShot(8000, process, [process] { if (process->state() != QProcess::NotRunning) process->kill(); });
  process->start();
}

void LocalMediaDelivery::acceptClient() {
  while (hasPendingConnections()) {
    auto *socket = nextPendingConnection();
    if (findChildren<QTcpSocket *>(QString{}, Qt::FindDirectChildrenOnly).size() > 32) {
      socket->abort(); socket->deleteLater(); continue;
    }
    socket->setReadBufferSize(16385);
    auto header = std::make_shared<QByteArray>();
    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    QTimer::singleShot(10000, socket, [socket] { if (!socket->property("answered").toBool()) socket->disconnectFromHost(); });
    connect(socket, &QTcpSocket::readyRead, socket, [this, socket, header] {
      if (socket->property("answered").toBool()) return;
      *header += socket->readAll();
      if (header->size() > 16384) { socket->disconnectFromHost(); return; }
      if (!header->contains("\r\n\r\n")) return;
      socket->setProperty("answered", true);
      const auto lines = header->split('\n');
      const auto request = lines.first().trimmed().split(' ');
      const auto finish = [socket](int status, const QByteArray &body = {}) {
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " Response\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        socket->disconnectFromHost();
      };
      if (request.size() != 3) { finish(400); return; }
      QHash<QByteArray, QByteArray> fields;
      for (qsizetype i = 1; i < lines.size(); ++i) {
        const int colon = lines[i].indexOf(':');
        if (colon > 0) {
          const auto key = lines[i].left(colon).trimmed().toLower();
          if (fields.contains(key)) { finish(400); return; }
          fields.insert(key, lines[i].mid(colon + 1).trimmed());
        }
      }
      const QByteArray host = "127.0.0.1:" + QByteArray::number(serverPort());
      const QByteArray origin = "http://" + host;
      if (fields.value("host") != host ||
          (fields.contains("origin") && fields.value("origin") != origin) ||
          fields.value("sec-fetch-site") == "cross-site") { finish(403); return; }
      const QByteArray prefix = '/' + token_ + '/';
      if (request[1].startsWith(prefix + "fullscreen/") && request[0] == "POST" && fields.value("x-dalinira-player") == "1") {
        const auto mode = request[1].mid((prefix + "fullscreen/").size());
        if (!fullscreenRequested || (mode != "on" && mode != "off" && mode != "state")) { finish(403); return; }
        finish(200, fullscreenRequested(mode == "state" ? -1 : mode == "on" ? 1 : 0) ? "1" : "0");
        return;
      }
      if (request[1] == prefix + "effects" && request[0] == "POST" && fields.value("x-dalinira-player") == "1") {
        finish(204);
        if (audioEffectsRequested) audioEffectsRequested();
        return;
      }
      if (request[1] == prefix + "external" && request[0] == "POST" && fields.value("x-dalinira-player") == "1") {
        // Exact capability and non-simple same-origin request; never run a downloaded program.
        const QString path = media_.fileName();
        finish(204);
        const QStringList mediaExtensions{QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("m4a"), QStringLiteral("aac"), QStringLiteral("webm"), QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("mov"), QStringLiteral("avi"), QStringLiteral("ogv"), QStringLiteral("wma"), QStringLiteral("wmv"), QStringLiteral("mpeg"), QStringLiteral("mpg"), QStringLiteral("m4v"), QStringLiteral("m4b"), QStringLiteral("mka"), QStringLiteral("oga"), QStringLiteral("aif"), QStringLiteral("aiff"), QStringLiteral("flv"), QStringLiteral("ts"), QStringLiteral("m2ts"), QStringLiteral("mts"), QStringLiteral("3gp")};
        if (!QFileInfo(path).isExecutable() && mediaExtensions.contains(QFileInfo(path).suffix().toLower()) &&
            LocalMediaRouting::detectedMimeType(path, {}).toLatin1() == mime_ &&
            (mime_.startsWith("audio/") || mime_.startsWith("video/") || mime_ == "application/ogg"))
          DownloadDesktopActions::openFile(path, allowedRoot_);
        return;
      }
      if (request[0] != "GET" && request[0] != "HEAD") { finish(405); return; }
      if (request[1] == prefix + "audio-ready") { finish(audioReady && audioReady() ? 204 : 202); return; }
      if (request[1] == prefix + "artwork") {
        if (artwork_.isEmpty()) { finish(artworkPending_ ? 202 : 404); return; }
        socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: image/png\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\nContent-Length: " + QByteArray::number(artwork_.size()) + "\r\n\r\n");
        if (request[0] == "GET") socket->write(artwork_);
        socket->disconnectFromHost();
        return;
      }
      if (request[1] == prefix + "convert" && request[0] == "GET") {
        probe();
        finish(conversion_.isEmpty() ? 202 : 200, conversion_);
        return;
      }
      for (const QByteArray &name : {QByteArray("keyframe?t="), QByteArray("stream?t=")}) {
        if (!request[1].startsWith(prefix + name) || request[0] != "GET") continue;
        bool ok = false;
        const double at = request[1].mid(prefix.size() + name.size()).toDouble(&ok);
        if (!ok || !(at >= 0 && at < 1e7) || (!hasPicture_ && !hasSound_) || !convertible_) { finish(404); return; }
        if (name.startsWith("stream")) streamConverted(socket, at);
        else sendKeyframe(socket, at);
        return;
      }
      const bool player = request[1] == prefix + "player";
      if (!player && request[1] != prefix + "media") { finish(404); return; }
      const qint64 size = player ? html_.size() : media_.size();
      qint64 start = 0, end = size - 1;
      const bool partial = !player && fields.contains("range");
      if (partial) {
        const auto match = QRegularExpression(QStringLiteral("^bytes=(\\d*)-(\\d*)$")).match(QString::fromLatin1(fields.value("range")));
        bool ok = false;
        if (!match.hasMatch() || (match.captured(1).isEmpty() && match.captured(2).isEmpty())) { finish(416); return; }
        if (match.captured(1).isEmpty()) {
          const qint64 suffix = match.captured(2).toLongLong(&ok);
          if (!ok || suffix <= 0) { finish(416); return; }
          start = qMax(qint64(0), size - suffix);
        } else {
          start = match.captured(1).toLongLong(&ok);
          if (!ok) { finish(416); return; }
          if (!match.captured(2).isEmpty()) {
            end = match.captured(2).toLongLong(&ok);
            if (!ok) { finish(416); return; }
            end = qMin(end, size - 1);
          }
        }
        if (start < 0 || start >= size || end < start) { finish(416); return; }
      }
      QByteArray response = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
      response += "Connection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nCross-Origin-Resource-Policy: same-origin\r\nContent-Type: " + (player ? QByteArray("text/html; charset=utf-8") : mime_) + "\r\nContent-Length: " + QByteArray::number(qMax(qint64(0), end - start + 1)) + "\r\nAccept-Ranges: bytes\r\n";
      if (partial) response += "Content-Range: bytes " + QByteArray::number(start) + '-' + QByteArray::number(end) + '/' + QByteArray::number(size) + "\r\n";
      socket->write(response + "\r\n");
      if (request[0] == "HEAD") { socket->disconnectFromHost(); return; }
      if (player) { socket->write(html_); socket->disconnectFromHost(); return; }
      // Bounded streaming, with a per-client offset into the already-open descriptor.
      auto offset = std::make_shared<qint64>(start);
      const auto pump = [this, socket, offset, end] {
        while (*offset <= end && socket->bytesToWrite() < 128 * 1024) {
          if (!media_.seek(*offset)) { socket->abort(); return; }
          const auto bytes = media_.read(qMin(qint64(64 * 1024), end - *offset + 1));
          if (bytes.isEmpty()) { socket->abort(); return; }
          socket->write(bytes); *offset += bytes.size();
        }
        if (*offset > end) socket->disconnectFromHost();
      };
      connect(socket, &QTcpSocket::bytesWritten, socket, [pump](qint64) { pump(); });
      pump();
    });
  }
}
