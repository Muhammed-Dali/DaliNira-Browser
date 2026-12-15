// Pure rule only (DaliNiraTabUrl.sys.mjs): which URL extensions see for a host
// tab. No Gecko API is exercised.
import assert from 'node:assert/strict';
import {effectiveTabUrl} from '../../resources/gecko-host/chrome/content/DaliNiraTabUrl.sys.mjs';

// At start-up a restored tab is still about:blank while its first load waits
// (uBO suspends requests until its lists load, then asks which sites are open
// to register their document_start rules). Extensions see the pending load.
assert.equal(effectiveTabUrl('about:blank', 'https://www.youtube.com/watch?v=1', true),
  'https://www.youtube.com/watch?v=1');
assert.equal(effectiveTabUrl('about:blank', 'http://example.test/', true), 'http://example.test/');
// Once committed, the document's own URL wins.
assert.equal(effectiveTabUrl('https://a.test/x', 'https://b.test/y', true), 'https://a.test/x');
// Not loading: a real about:blank stays about:blank, never a stale address.
assert.equal(effectiveTabUrl('about:blank', 'https://b.test/', false), 'about:blank');
// Only web addresses are ever reported as pending.
for (const pending of ['', null, undefined, 'about:newtab', 'file:///etc/passwd', 'javascript:alert(1)',
  'moz-extension://x/', 'dalinira://newtab', 'https://user:pw@a.test/', 'HTTPS ://a.test/'])
  assert.equal(effectiveTabUrl('about:blank', pending, true), 'about:blank');
console.log('PASS: pending web load reported for about:blank tabs only');
