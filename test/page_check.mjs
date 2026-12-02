// Host check for the web page's pure helpers (the first <script> block in
// src/index_html.h) plus a parse check of every script. Run: node test/page_check.mjs
import fs from 'node:fs';
import assert from 'node:assert/strict';
const page = fs.readFileSync(new URL('../src/index_html.h', import.meta.url), 'utf8');
const pure = page.match(/<script>([\s\S]*?)<\/script>/)[1];
const { makeHold, speedToCycle, cycleToSpeed, tooFast } =
  new Function(pure + '; return { makeHold, speedToCycle, cycleToSpeed, tooFast };')();

const sent = []; const h = makeHold(c => sent.push(c));
h.press('fwd'); h.press('back'); h.release('fwd'); h.release('back');   // second finger switches
assert.deepEqual(sent, ['drive fwd', 'drive back', 'x']);
sent.length = 0;
h.press('up'); h.cancel(); h.release('up'); h.cancel();                // hold: cancel (hide, close)
assert.deepEqual(sent, ['drive up', 'x']);
assert.equal(h.active, null);                                           // nothing left to resume

sent.length = 0;                                                        // final review #5
h.press('fwd'); h.blur('fwd');               // finger hold: focus moving to another control must not stop it
assert.deepEqual(sent, ['drive fwd']);
h.release('fwd'); sent.length = 0;
h.press('back', true); h.blur('back');       // keyboard hold: losing focus releases it
assert.deepEqual(sent, ['drive back', 'x']);

assert.equal(speedToCycle(50), 2000); assert.equal(speedToCycle(333), 300);
assert.equal(speedToCycle(1), 6000);  assert.equal(cycleToSpeed(2000), 50);
assert.equal(tooFast(30, 30, 2000), false); assert.equal(tooFast(30, 20, 300), true);
assert.equal(tooFast(15, 50, 300), false);

const all = [...page.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(m => m[1]).join('\n');
new Function(all);                                                      // whole page parses
console.log('page_check OK');
