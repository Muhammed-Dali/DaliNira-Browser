/* Which URL extensions see for a host tab (ext-dalinira.js Tab._url/_uri).
 * No chrome globals, so Node tests can run it.
 *
 * A tab created with a web address stays about:blank until its first
 * document commits. At start-up uBlock Origin holds that load until its
 * filter lists are ready, then lists the open tabs to register each site's
 * document_start rules (e.g. YouTube's ytInitialPlayerResponse ad pruning).
 * Seeing about:blank there, it skipped the site, and the first page of the
 * session ran without those rules. Like Firefox's pending session-restore
 * tabs, report the pending web address while that first load is in flight. */

const WEB = /^https?:\/\/[^\s/@]+(?:[/?#]|$)/;

export function effectiveTabUrl(currentSpec, pendingSpec, loading) {
  if (currentSpec !== "about:blank" || !loading) return currentSpec;
  return typeof pendingSpec === "string" && WEB.test(pendingSpec) ? pendingSpec : currentSpec;
}
