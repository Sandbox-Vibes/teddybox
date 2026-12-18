// Version comparison of the setup page (online update): ver() and cmpv() are
// taken from setup.html itself. Run: node test_setup_version.mjs
import { readFileSync } from 'node:fs';
const html = readFileSync(new URL('../../teddybox/main/setup.html', import.meta.url), 'utf8');
const src = ['const ver=', 'const cmpv='].map(k => html.split('\n').find(l => l.startsWith(k))).join('\n');
const { ver, cmpv } = new Function(src + '\nreturn {ver,cmpv};')();
let fails = 0;
const check = (what, ok) => { console.log((ok ? '  ok   ' : '  FAIL ') + what); fails += !ok; };
// what the page does: newer = cmpv(latest, current) > 0, dev = current.dev && cmpv == 0
const state = (latest, cur) => { const l = ver(latest), c = ver(cur); const d = cmpv(l, c);
  return d > 0 ? 'newer' : (c.dev && d === 0 ? 'dev' : 'latest'); };
check('beta of the same number gets the release offered', state('v0.7.7', 'v0.7.7-beta.7') === 'newer');
check('build of a beta gets the release offered', state('v0.7.7', 'v0.7.7-beta.6-41-g5c87860') === 'newer');
check('build after the release counts as development', state('v0.7.7', 'v0.7.7-12-g0654a54') === 'dev');
check('same release: up to date', state('v0.7.7', 'v0.7.7') === 'latest');
check('older release gets the newer offered', state('v0.7.7', 'v0.7.6') === 'newer');
check('newer release than the latest: up to date', state('v0.7.7', 'v0.7.8') === 'latest');
check('beta of the next number is newer than the release', state('v0.7.7', 'v0.7.8-beta.1') === 'latest');
check('numbers compare as numbers', state('v0.7.10', 'v0.7.9') === 'newer');
process.exit(fails ? 1 : 0);
