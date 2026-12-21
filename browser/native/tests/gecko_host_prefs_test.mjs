// Reads the Gecko host's default preferences (defaults/preferences/dng-host.js)
// and checks the speed-relevant firefox.js defaults the host must restate,
// because Firefox's own browser prefs file is not loaded for this app.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const text = readFileSync(new URL('../../resources/gecko-host/defaults/preferences/dng-host.js', import.meta.url), 'utf8');
const prefs = new Map();
for (const m of text.matchAll(/^pref\("([^"]+)",\s*([^)]+)\);/gm)) {
  assert(!prefs.has(m[1]), `duplicate pref ${m[1]}`);
  prefs.set(m[1], m[2].trim());
}

// A preallocated content process: with site isolation a new site's document
// moves to a new process when its response arrives; without a spare one the
// process starts then (~320 ms before the first subresource, measured on
// amazon.com 2026-12-12). Firefox keeps 3; DaliNira keeps 1 to save memory.
assert.equal(prefs.get('dom.ipc.processPrelaunch.enabled'), 'true');
assert.equal(prefs.get('dom.ipc.processPrelaunch.fission.number'), '1');
assert.equal(prefs.get('dom.ipc.processCount'), '1');
assert.equal(prefs.get('browser.sessionhistory.max_total_viewers'), '4');

console.log('PASS: host prefs keep one preallocated content process');
