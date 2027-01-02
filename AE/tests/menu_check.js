// Reads menu_check.cpp's output and works the same shots out with the menu's own code. Run from the AE folder.
const fs = require('fs');
const Model = require('../menu/model.js');
const source = fs.readFileSync('menu/menu.js', 'utf8');
const HIT = eval(source.slice(source.indexOf('const R = '), source.indexOf('const TENTHS')) + ';HIT');
const fields = HIT.flatMap(s => s.groups.flatMap(g => g[1]));

const [head, ...shots] = fs.readFileSync(0, 'utf8').trim().split('\n').map(JSON.parse);
const table = Object.fromEntries(fields.map(f => [f.key, [f.def, f.min, f.max]]));
const names = new Set([...Object.keys(head), ...Object.keys(table)]);
const wrong = [...names].filter(k => JSON.stringify(head[k]) !== JSON.stringify(table[k]));
const bad = { built: 0, chance: 0, base: 0, sum: 0 };
for (const c of shots) {
  const b = Model.breakdown(c.T, c);
  if (Math.abs(Model.built(c.T, c) - c._built) > 1e-9) bad.built++;
  if (Model.chance(c.T, c) !== c._chance) bad.chance++;
  if (b.base !== c._base) bad.base++;
  if (b.base + b.list.reduce((a, f) => a + f.delta, 0) !== c._sum) bad.sum++;
}
const failed = wrong.length || Object.values(bad).some(n => n) || shots.length === 0;
console.log(`menu check: ${shots.length} shots, ${names.size} figures; ${failed ? 'FAILED' : 'passed'}`);
if (failed) { console.log('figures that differ:', wrong.join(' ') || 'none', JSON.stringify(bad)); process.exit(1); }
