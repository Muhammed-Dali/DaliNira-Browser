#include "audio_platform_policy.h"

namespace dalinira::audio {

const QStringList &supportedAudioPlatformDomains() {
  static const QStringList domains{
      QStringLiteral("youtube.com"),
      QStringLiteral("youtu.be"),
      QStringLiteral("reddit.com"),
      QStringLiteral("x.com"),
      QStringLiteral("twitter.com"),
      QStringLiteral("facebook.com"),
      QStringLiteral("instagram.com"),
      QStringLiteral("tiktok.com"),
  };
  if (qEnvironmentVariableIntValue("DALINIRA_ALLOW_LOCAL_AUDIO_TEST") == 1) {
    static const QStringList testDomains = [] {
      QStringList list = domains;
      list.append(QStringLiteral("127.0.0.1"));
      list.append(QStringLiteral("localhost"));
      return list;
    }();
    return testDomains;
  }
  return domains;
}

bool isSupportedAudioPlatform(const QUrl &url) {
  if (!url.isValid()) return false;
  const QString scheme = url.scheme().toLower();
  if (scheme != QLatin1String("http") && scheme != QLatin1String("https")) return false;

  const QString host = url.host().toLower();
  if (host.isEmpty()) return false;
  if (qEnvironmentVariableIntValue("DALINIRA_ALLOW_LOCAL_AUDIO_TEST") == 1
      && (host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost"))) {
    return true;
  }
  for (const QString &domain : supportedAudioPlatformDomains()) {
    if (host == domain || host.endsWith(QLatin1Char('.') + domain)) return true;
  }
  return false;
}

const QStringList &audioSiteIds() {
  static const QStringList ids{
      QStringLiteral("youtube"), QStringLiteral("reddit"), QStringLiteral("x"),
      QStringLiteral("facebook"), QStringLiteral("instagram"), QStringLiteral("tiktok"),
  };
  return ids;
}

QString audioSiteId(const QUrl &url) {
  const QString scheme = url.scheme().toLower();
  if (scheme != QLatin1String("http") && scheme != QLatin1String("https")) return {};
  static const struct { const char *domain; const char *id; } sites[] = {
      {"youtube.com", "youtube"}, {"youtu.be", "youtube"},   {"reddit.com", "reddit"},
      {"x.com", "x"},             {"twitter.com", "x"},      {"facebook.com", "facebook"},
      {"instagram.com", "instagram"}, {"tiktok.com", "tiktok"},
  };
  const QString host = url.host().toLower();
  for (const auto &site : sites) {
    const QString domain = QLatin1String(site.domain);
    if (host == domain || host.endsWith(QLatin1Char('.') + domain)) return QLatin1String(site.id);
  }
  return {};
}

}  // namespace dalinira::audio
