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
// Sites the user adds. The ASCII hostname of a web URL; the domain to store for
// what the user typed (empty if refused: not http(s), an address with port or
// credentials, an IP, a dotless name, a public suffix or a built-in domain
// itself; a built-in domain's subdomain is accepted for its own profile).
QString audioPageHost(const QUrl &url);
QString audioDomainFromInput(const QString &input);

}  // namespace dalinira::audio
