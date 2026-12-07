#pragma once

#include <QStringList>
#include <QUrl>

namespace dalinira::audio {

// Single authoritative allowlist for the Web Audio runtime. Subdomains are
// accepted only at a DNS-label boundary (host == domain or "." + domain).
const QStringList &supportedAudioPlatformDomains();
// The sites a user can give a sound profile, and the one a URL belongs to
// (empty outside the fixed list).
const QStringList &audioSiteIds();
QString audioSiteId(const QUrl &url);
bool isSupportedAudioPlatform(const QUrl &url);

}  // namespace dalinira::audio
