(() => {
const $ = id => document.getElementById(id);
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));

// ---- The hit chance figures. Every default is what the mod does today. ----
const R = (key, name, def, min, max, unit, help, step = 1) => ({ key, name, def, min, max, unit, help, step, kind: 'range' });
const HIT = [
  { chip: 'The 100 points', groups: [['What fills the bar', [
    R('ptsBasic', 'Basic aim', 35, 0, 100, ' pts', 'Everyone has this, at any level with any gun.'),
    R('ptsGun', 'The gun', 25, 0, 100, ' pts', 'A gun with a tight spread earns all of it; a loose one earns as little as 30%.'),
    R('ptsPerk', 'Weapon perk', 20, 0, 100, ' pts', 'Split evenly over the five ranks of Rifleman, Gunslinger, Commando or Heavy Gunner.'),
    R('ptsPer', 'Perception', 10, 0, 100, ' pts', 'A tenth of this for each point, up to Perception 10.'),
    R('ptsLevel', 'Level', 10, 0, 100, ' pts', 'A tenth at level 1, all of it at level 50.')]],
  ['Limit', [R('cap', 'Best chance possible', 95, 50, 100, '%', 'No shot ever reads higher than this.')]]] },
  { chip: 'Helps', groups: [['Your stance', [
    R('crouch', 'Crouched', 15, 0, 100, '%', 'Added to your chance while crouched.'),
    R('braced', 'Braced in lean mode', 15, 0, 100, '%', 'Added while leaning and settled.'),
    R('tightShort', 'Tight space: pistol, shotgun', 15, 0, 100, '%', 'Walls close on both sides.'),
    R('tightAuto', 'Tight space: automatic', 10, 0, 100, '%', 'Walls close on both sides.'),
    R('stanceCap', 'Most those three can add', 30, 0, 150, '%', 'Crouch, brace and tight space together never add more than this.')]],
  ['The moment', [
    R('close', 'Close range', 20, 0, 100, '%', 'Inside a quarter of the sweet spot.'),
    R('breath', 'Holding breath (scope)', 15, 0, 100, '%', 'Added far out; taken away right up close.'),
    R('down', 'Target down or staggered', 20, 0, 100, '%', 'Only the best of the target states counts.'),
    R('unaware', "Target unaware, or Dogmeat has it", 15, 0, 100, '%', 'Only the best of the target states counts.'),
    R('busy', 'Target busy fighting', 10, 0, 100, '%', 'Only the best of the target states counts.')]],
  ['Gear and chems', [
    R('vats', 'VATS Enhanced weapon', 33, 0, 200, '%', 'Legendary effect.'),
    R('stalker', "Stalker's weapon, unnoticed", 100, 0, 200, '%', 'Legendary effect, before combat.'),
    R('mentats', 'Mentats', 10, 0, 100, '%', 'While the chem is working.')]]] },
  { chip: 'Hurts', groups: [['You', [
    R('walk', 'Walking', 15, 0, 90, '%', 'Taken from your chance at a walk.'),
    R('run', 'Running or jumping', 40, 0, 90, '%', 'Taken from your chance at a run.'),
    R('unsettled', 'Gun just raised or fired', 30, 0, 90, '%', 'Fades away as your aim settles.'),
    R('arm', 'Each crippled arm', 25, 0, 90, '%', 'Counts once for each arm.')]],
  ['The target', [
    R('across', 'Crossing your view', 30, 0, 90, '%', 'Full at a fast run. Halved in a tight space.'),
    R('cover', 'Partly behind cover', 20, 0, 90, '%', 'Taken from the number shown.'),
    R('sizeTiny', 'Bloatflies, radroaches', 25, 0, 90, '%', 'Smallest creatures.'),
    R('sizeSmall', 'Mole rats, turrets', 15, 0, 90, '%', 'Small creatures.'),
    R('sizeLarge', 'Super mutants (bonus)', 10, 0, 100, '%', 'Big targets are easier.'),
    R('sizeHuge', 'Deathclaws, behemoths (bonus)', 20, 0, 100, '%', 'Huge targets are easier.')]]] },
  { chip: 'Range', groups: [['Sweet spot: no loss out to here', [
    R('rangeShotgun', 'Shotgun', 8, 2, 40, ' m', 'For a new character.'), R('rangePistol', 'Pistol', 15, 5, 60, ' m', 'For a new character.'),
    R('rangeAuto', 'Automatic', 20, 5, 80, ' m', 'For a new character.'), R('rangeHeavy', 'Heavy and launcher', 25, 5, 90, ' m', 'For a new character.'),
    R('rangeRifle', 'Rifle', 35, 10, 120, ' m', 'For a new character.')]],
  ['How fast it drops beyond (higher is faster)', [
    R('fallShotgun', 'Shotgun', 18, 5, 30, '', 'Steepness past the sweet spot.'), R('fallPistol', 'Pistol', 14, 5, 30, '', 'Steepness past the sweet spot.'),
    R('fallAuto', 'Automatic', 13, 5, 30, '', 'Steepness past the sweet spot.'), R('fallHeavy', 'Heavy and launcher', 13, 5, 30, '', 'Steepness past the sweet spot.'),
    R('fallRifle', 'Rifle', 11, 5, 30, '', 'Steepness past the sweet spot.')]],
  ['What stretches it', [
    R('widenLevel', 'Each level', 3, 0, 20, '', 'In tenths of a percent: 3 is 0.3% a level.'),
    R('widenPer', 'Each Perception over 5', 2, 0, 10, '%', 'Under 5 shortens it by the same.'),
    R('widenRank', 'Each rifle or heavy perk rank', 8, 0, 25, '%', 'Gunslinger keeps the figures from the game.'),
    R('scope2', '2x scope', 15, 0, 200, '%', 'Longer sweet spot.'), R('scope4', '4x scope', 40, 0, 200, '%', 'Longer sweet spot.'),
    R('scope6', '6x scope', 60, 0, 200, '%', 'Longer sweet spot.'), R('scope10', '10x scope', 100, 0, 250, '%', 'Longer sweet spot.')]]] },
  { chip: 'Settling', groups: [['How long the aim takes to settle', [
    R('settleShort', 'Pistol and shotgun', 20, 5, 60, ' s', 'Aim time for a new character.'),
    R('settleLong', 'Everything else', 30, 5, 80, ' s', 'Aim time for a new character.'),
    R('settleRank', 'Faster for each perk rank', 10, 0, 18, '%', 'Of the time above.'),
    R('kick', 'Each shot unsettles', 23, 0, 100, '%', 'Of the full penalty, before the gun\'s recoil.')]],
  ['Focus', [R('focusSecs', 'Hold on one part for', 30, 10, 100, ' s', 'Before a perk effect is on offer.'),
    R('focusBonus', 'Then the perk chance goes up by', 7, 0, 50, ' pts', 'On the perk\'s own knock down, disarm, stagger or cripple chance.')]]] },
];
const TENTHS = new Set(['settleShort', 'settleLong', 'focusSecs']);
const POINTS = ['ptsBasic', 'ptsGun', 'ptsPerk', 'ptsPer', 'ptsLevel'];
const COLOURS = ['#eb9a22', '#e9e5d8', '#a8c66c', '#6fb3c9', '#c98bb0'];
const allHit = HIT.flatMap(s => s.groups.flatMap(g => g[1]));
const STANDARD = Object.fromEntries(allHit.map(f => [f.key, f.def]));
const PENALTIES = ['walk', 'run', 'unsettled', 'arm', 'across', 'cover', 'sizeTiny', 'sizeSmall'];
const scaled = k => Object.fromEntries(PENALTIES.map(p => [p, Math.round(STANDARD[p] * k)]));
const PRESETS = {
  Standard: {},
  Forgiving: { ptsBasic: 45, ptsGun: 25, ptsPerk: 15, ptsPer: 8, ptsLevel: 7, ...scaled(0.7) },
  Punishing: { ptsBasic: 22, ptsGun: 25, ptsPerk: 25, ptsPer: 13, ptsLevel: 15, ...scaled(1.3) },
};

// ---- The test shot ----
const O = (key, name, options, def) => ({ key, name, options, def, kind: 'pick' });
const SHOT = [
  ['You', [O('type', 'Weapon', ['Rifle', 'Pistol', 'Automatic', 'Shotgun', 'Heavy'], 0), R('level', 'Level', 10, 1, 50, ''),
    R('perception', 'Perception', 6, 1, 15, ''), R('perkRank', 'Weapon perk rank', 1, 0, 5, ''),
    O('gun', 'Gun quality', ['Poor', 'Typical', 'Good', 'Excellent'], 1), O('scope', 'Scope', ['None', '2x', '4x', '6x', '10x'], 0),
    O('move', 'Moving', ['Still', 'Walking', 'Running', 'Jumping'], 0), O('stance', 'Stance', ['Standing', 'Crouched', 'Braced', 'Crouched and braced'], 0),
    O('space', 'Space', ['Open', 'Tight'], 0), O('aim', 'Aim', ['Settled', 'Just raised'], 0), O('breathing', 'Breath', ['Normal', 'Held'], 0),
    O('arms', 'Crippled arms', ['0', '1', '2'], 0), O('extra', 'Extra', ['None', 'Mentats', 'VATS Enhanced', "Stalker's"], 0)]],
  ['The target', [R('meters', 'Distance', 20, 2, 150, ' m'), O('part', 'Aiming at (example figures)', ['Torso', 'Head', 'Arm', 'Leg'], 0),
    O('creature', 'Size', ['Normal', 'Tiny', 'Small', 'Large', 'Huge'], 0), O('crossing', 'Crossing', ['Still', 'Walking', 'Running'], 0),
    O('state', 'Doing', ['Watching you', 'Fighting someone', 'Unaware', 'Down or staggered'], 0), O('behind', 'Cover', ['In the open', 'Partly covered'], 0)]],
];
const allShot = SHOT.flatMap(g => g[1]);
function conditions(T, s) {
  const type = ['rifle', 'pistol', 'automatic', 'shotgun', 'heavy'][s.type];
  const cone = [1.7, -1, 1.0, 0.6][s.gun];
  const widen = type === 'pistol' ? (s.perkRank >= 3 ? 0.5 : s.perkRank === 2 ? 0.25 : 0) : T.widenRank / 100 * s.perkRank;
  return { type, meters: s.meters, level: s.level, perception: s.perception, perkRank: s.perkRank,
    sightedCone: cone < 0 || type !== 'shotgun' ? cone : cone * 12, perkWiden: widen, barrel: 1, scope: [0, 2, 4, 6, 10][s.scope],
    playerSpeed: [0, 1.8, 4, 0][s.move], jumping: s.move === 3, sprinting: false, moveScale: 1,
    crouched: s.stance === 1 || s.stance === 3, braced: s.stance >= 2, tight: s.space, crippledArms: s.arms,
    unsettled: s.aim, breath: s.breathing === 1, across: [0, 1.5, 3.5][s.crossing], cover: s.behind === 1,
    state: { busy: s.state === 1, unaware: s.state === 2, down: s.state === 3 },
    size: [1, 1 - T.sizeTiny / 100, 1 - T.sizeSmall / 100, 1 + T.sizeLarge / 100, 1 + T.sizeHuge / 100][s.creature],
    part: [1, 0.6, 0.65, 0.75][s.part], mentats: s.extra === 1, vats: s.extra === 2, stalker: s.extra === 3 };
}

// ---- Pages ----
const plain = t => t.replace(/ \(%\)$/, '');
const SETTINGS = SCHEMA.pages.map(p => ({ tab: p.name, chips: p.sections }));
const PAGES = [{ tab: 'Hit chance', hit: true }, ...SETTINGS];
const DEF = { mod: SCHEMA.defaults, hit: STANDARD, shot: Object.fromEntries(allShot.map(f => [f.key, f.def])) };
const state = { mod: { ...DEF.mod }, hit: { ...DEF.hit }, shot: { ...DEF.shot }, locks: {}, keep: true, page: 0, chip: 0, sel: 0, side: false };

const STORE = 'wi-menu-1';
function restore(saved) {
  if (!saved) return;
  for (const b of ['mod', 'hit', 'shot']) for (const k in DEF[b]) if (saved[b] && typeof saved[b][k] === 'number') state[b][k] = saved[b][k];
  if (saved.locks) state.locks = saved.locks;
  if (typeof saved.keep === 'boolean') state.keep = saved.keep;
  if (PAGES[saved.page]) state.page = saved.page;
}
const snapshot = () => ({ mod: state.mod, hit: state.hit, shot: state.shot, locks: state.locks, keep: state.keep, page: state.page });
function save() { try { localStorage.setItem(STORE, JSON.stringify(snapshot())); } catch (e) {} }
// In the game the plugin listens for this and writes the setting.
function send(msg) {
  if (typeof window.wiMenu !== 'function') return;
  window.wiMenu(msg.close ? 'close' : `${msg.set}\n[Main]\n` + Object.entries(msg.values).map(([k, v]) => `${k}=${v}`).join('\n'));
}

// Move one share of the 100 and take the difference from the others that are not locked, in proportion.
function setPoints(key, v) {
  const h = state.hit;
  if (!state.keep) { h[key] = v; return; }
  const free = POINTS.filter(k => k !== key && !state.locks[k]);
  if (!free.length) return;
  const held = POINTS.filter(k => k !== key && state.locks[k]).reduce((a, k) => a + h[k], 0);
  v = clamp(v, 0, Math.max(0, 100 - held));
  const left = Math.max(0, 100 - held - v), sum = free.reduce((a, k) => a + h[k], 0);
  const want = free.map(k => ({ k, x: sum ? h[k] / sum * left : left / free.length }));
  want.forEach(w => { w.n = Math.floor(w.x); });
  let spare = left - want.reduce((a, w) => a + w.n, 0);
  want.sort((a, b) => (b.x - b.n) - (a.x - a.n)).forEach(w => { if (spare > 0) { w.n++; spare--; } });
  h[key] = v;
  want.forEach(w => { h[w.k] = w.n; });
}

let rows = [];  // what is on screen, in order, for the controller
let starts = [];  // the first row of each section on a settings page
function set(row, v) {
  const f = row.f, box = state[row.box];
  v = f.kind === 'range' ? clamp(Math.round((v - f.min) / f.step) * f.step + f.min, f.min, f.max)
    : f.kind === 'pick' ? (v + f.options.length) % f.options.length : v ? 1 : 0;
  if (v === box[f.key]) return;
  if (row.box === 'hit' && POINTS.includes(f.key)) setPoints(f.key, v); else box[f.key] = v;
  if (row.box !== 'shot') send({ set: row.box, values: row.box === 'mod' ? { [f.key]: box[f.key] } : box });
  save(); paint();
}

function control(row) {
  const f = row.f, v = state[row.box][f.key];
  if (f.kind === 'bool') return `<button class="tog${v ? ' on' : ''}" data-act="flip" tabindex="-1">${v ? 'On' : 'Off'}</button>`;
  if (f.kind === 'pick') return `<button class="step" data-act="less" tabindex="-1" aria-label="Previous">&#9664;</button><span class="pick">${esc(f.options[v])}</span><button class="step" data-act="more" tabindex="-1" aria-label="Next">&#9654;</button>`;
  const at = x => (x - f.min) / (f.max - f.min) * 100;
  const shown = TENTHS.has(f.key) ? (v / 10).toFixed(1) : v;
  const lock = row.box === 'hit' && POINTS.includes(f.key) && state.keep
    ? `<button class="lock${state.locks[f.key] ? ' on' : ''}" data-act="lock" tabindex="-1">${state.locks[f.key] ? 'Locked' : 'Lock'}</button>` : '';
  return `${lock}<button class="step" data-act="less" tabindex="-1" aria-label="Less">&minus;</button><div class="track" role="slider" aria-label="${esc(f.name)}" aria-valuemin="${f.min}" aria-valuemax="${f.max}" aria-valuenow="${v}"><i><b style="width:${at(v)}%"></b></i><s style="left:${at(f.def)}%"></s><u style="left:${at(v)}%"></u></div><button class="step" data-act="more" tabindex="-1" aria-label="More">+</button><span class="val">${shown}${f.unit}</span>`;
}
function rowHtml(row) {
  const f = row.f, changed = (row.box === 'mod' || row.box === 'hit') && state[row.box][f.key] !== f.def;
  return `<div class="row${changed ? ' changed' : ''}" data-i="${rows.length - 1}" tabindex="0"><span class="nm">${esc(f.name)}</span><span class="ctl">${control(row)}</span>${f.help ? `<span class="help">${esc(f.help)}</span>` : ''}</div>`;
}
const add = (box, f) => { const row = { box, f }; rows.push(row); return rowHtml(row); };

const KEEP = { key: 'keep', name: 'Keep the total at 100', kind: 'bool', def: 1, help: 'On: raising one share lowers the others. Lock a share to leave it alone.' };
const PRESET = { key: 'preset', name: 'Preset', kind: 'pick', def: 0, options: ['Standard', 'Forgiving', 'Punishing', 'Your own'], help: 'Standard is what the mod does today. Forgiving and Punishing are starting points to adjust.' };
function presetIndex() {
  const names = Object.keys(PRESETS);
  const i = names.findIndex(n => allHit.every(f => state.hit[f.key] === (PRESETS[n][f.key] ?? f.def)));
  return i < 0 ? 3 : i;
}

function listHtml() {
  const page = PAGES[state.page];
  let html = '';
  if (page.hit) {
    state.ui = { preset: presetIndex(), keep: state.keep ? 1 : 0 };
    if (state.chip === 0) html += add('ui', PRESET) + add('ui', KEEP);
    for (const [title, fields] of HIT[state.chip].groups) html += `<h2>${esc(title)}</h2>` + fields.map(f => add('hit', f)).join('');
  } else {
    page.chips.forEach((section, i) => {
      if (i) html += `<h2 data-sec="${i}">${esc(section.title)}</h2>`;
      starts[i] = rows.length;
      for (const group of section.groups) {
        if (group.title) html += `<h2>${esc(group.title)}</h2>`;
        html += group.fields.map(f => add('mod', f)).join('');
        if (group.note) html += `<p class="note">${esc(group.note)}</p>`;
      }
    });
  }
  return html;
}

function curve(T, x, y) {
  const pts = [];
  for (let m = 2; m <= 100; m += 2) pts.push(`${x(m).toFixed(1)},${y(Model.chance(T, conditions(T, { ...state.shot, meters: m }))).toFixed(1)}`);
  return pts.join(' ');
}
function sideHtml() {
  const T = state.hit, c = conditions(T, state.shot), now = Model.chance(T, c), was = Model.chance(STANDARD, conditions(STANDARD, state.shot));
  const { base, list } = Model.breakdown(T, c);
  const total = POINTS.reduce((a, k) => a + T[k], 0);
  const x = m => 34 + m * 3.5, y = v => 10 + (100 - v) * 1.3;
  const grid = [0, 25, 50, 75, 100].map(v => `<line x1="34" x2="384" y1="${y(v)}" y2="${y(v)}" stroke="#37342a"/><text x="28" y="${y(v) + 4}" text-anchor="end">${v}</text>`).join('')
    + [0, 20, 40, 60, 80, 100].map(m => `<text x="${x(m)}" y="156" text-anchor="middle">${m} m</text>`).join('');
  const settle = (state.shot.type === 1 || state.shot.type === 3 ? T.settleShort : T.settleLong) / 10 * (1 - T.settleRank / 100 * state.shot.perkRank);
  let html = `<h2>Test shot</h2><div class="big"><b>${now}%</b><span>${now === was && presetIndex() === 0 ? 'Standard figures' : `Standard figures give ${was}%`}<br>Aim settles in ${Math.max(0, settle).toFixed(1)} s</span></div>`;
  html += `<div class="total">${POINTS.map((k, i) => `<i style="width:${T[k] / Math.max(100, total) * 100}%;background:${COLOURS[i]}"></i>`).join('')}</div>`;
  html += `<div class="legend">${['Basic', 'Gun', 'Perk', 'Perception', 'Level'].map((n, i) => `<span><em style="background:${COLOURS[i]}"></em>${n} ${T[POINTS[i]]}</span>`).join('')}<span class="${total === 100 ? '' : 'warn'}">Total ${total}</span></div>`;
  html += `<table><tr><td>Your base here</td><td>${base}%</td></tr>${list.map(f => `<tr><td>${esc(f.name)}</td><td class="${f.delta < 0 ? 'down' : 'up'}">${f.delta > 0 ? '+' : ''}${f.delta}</td></tr>`).join('')}</table>`;
  html += `<svg viewBox="0 0 400 160" role="img" aria-label="Chance by distance">${grid}<polyline points="${curve(STANDARD, x, y)}" fill="none" stroke="#a29d8c" stroke-width="2" stroke-dasharray="5 4"/><polyline points="${curve(T, x, y)}" fill="none" stroke="#eb9a22" stroke-width="3"/><circle cx="${x(Math.min(100, state.shot.meters))}" cy="${y(now)}" r="5" fill="#e9e5d8"/></svg><div class="legend"><span><em style="background:#eb9a22"></em>Your figures</span><span><em style="background:#a29d8c"></em>Standard (dashed)</span></div>`;
  for (const [title, fields] of SHOT) html += `<h2>${title}</h2>` + fields.map(f => add('shot', f)).join('');
  html += '<p class="note">Perk extras such as the Sniper headshot bonus use the game\'s own figures and are left out here.</p>';
  $('mini').textContent = `${now}% (standard ${was}%)`;
  return html;
}

let firstSide = 0;
function paint(top) {
  const page = PAGES[state.page];
  const scroll = [$('list').scrollTop, $('side').scrollTop];
  rows = [];
  $('nav').innerHTML = PAGES.map((p, i) => `<button data-page="${i}" class="${i === state.page ? 'on' : ''}">${esc(p.tab)}</button>`).join('');
  const chips = page.hit ? HIT.map(h => h.chip) : page.chips.length > 1 ? page.chips.map((s, i) => i ? s.title : 'Top') : [];
  $('chips').style.display = chips.length ? '' : 'none';
  $('chips').innerHTML = chips.map((t, i) => `<button class="chip${i === state.chip ? ' on' : ''}" data-chip="${i}">${esc(t)}</button>`).join('');
  $('list').innerHTML = listHtml();
  firstSide = rows.length;
  if (page.hit) $('side').innerHTML = sideHtml();
  else {
    $('mini').textContent = '';
    $('side').innerHTML = `<h2>${esc(page.tab)}</h2><p class="note">Pick a row to see what it does. A dot marks anything you have changed. The small mark on a slider is its standard value.</p>`;
  }
  $('side').style.display = page.hit ? '' : (window.innerWidth > 820 ? '' : 'none');
  if (!page.hit) state.side = false;
  $('main').className = state.side ? 'test' : '';
  $('vSet').classList.toggle('on', !state.side); $('vTest').classList.toggle('on', state.side);
  $('vTest').style.display = page.hit ? '' : 'none';
  state.sel = clamp(state.sel, 0, rows.length - 1);
  $('list').scrollTop = top ? 0 : scroll[0]; $('side').scrollTop = top ? 0 : scroll[1];
  mark(false);
}
function mark(move) {
  document.querySelectorAll('.row').forEach(el => el.classList.toggle('sel', +el.dataset.i === state.sel));
  const el = document.querySelector(`.row[data-i="${state.sel}"]`);
  if (el && move) { el.focus({ preventScroll: true }); el.scrollIntoView({ block: 'nearest' }); }
}
function jump(chip) {
  state.chip = chip; state.side = false;
  if (PAGES[state.page].hit) { state.sel = 0; paint(true); return; }
  paint(); state.sel = starts[chip]; mark(false);
  const head = document.querySelector(`[data-sec="${chip}"]`);
  $('list').scrollTop = head ? head.offsetTop : 0;
}
function go(page, chip = 0) { state.page = (page + PAGES.length) % PAGES.length; state.chip = chip; state.sel = 0; state.side = false; save(); paint(true); }

function apply(row, what) {
  const f = row.f, ui = row.box === 'ui';
  const v = ui ? state.ui[f.key] : state[row.box][f.key];
  if (what === 'lock') { state.locks[f.key] = !state.locks[f.key]; save(); paint(); return; }
  const next = what === 'reset' ? (row.box === 'shot' ? DEF.shot[f.key] : f.def)
    : f.kind === 'bool' ? (what === 'flip' ? !v : what === 'more') : v + (what === 'less' ? -1 : 1) * (f.step || 1);
  if (ui && f.key === 'keep') { state.keep = !!next; if (state.keep) { const t = POINTS.reduce((a, k) => a + state.hit[k], 0); if (t !== 100) setPoints('ptsBasic', clamp(state.hit.ptsBasic + 100 - t, 0, 100)); } save(); paint(); return; }
  if (ui && f.key === 'preset') {
    const names = Object.keys(PRESETS);
    const i = what === 'reset' ? 0 : ((what === 'less' ? v - 1 : v + 1) + names.length) % names.length;
    state.hit = { ...STANDARD, ...PRESETS[names[i]] };
    send({ set: 'hit', values: state.hit }); save(); paint(); return;
  }
  set(row, next);
}

// ---- Mouse and touch ----
let drag = null;
const dragTo = clientX => {
  const row = rows[drag], el = document.querySelector(`.row[data-i="${drag}"] .track`);
  if (!el) return;
  const r = el.getBoundingClientRect();
  set(row, row.f.min + clamp((clientX - r.left) / r.width, 0, 1) * (row.f.max - row.f.min));
};
const grab = (e, x) => { if (!e.target.closest('.track')) return false; drag = +e.target.closest('.row').dataset.i; state.sel = drag; dragTo(x); mark(false); return true; };
document.addEventListener('mousedown', e => { if (grab(e, e.clientX)) e.preventDefault(); });
document.addEventListener('mousemove', e => { if (drag !== null) dragTo(e.clientX); });
document.addEventListener('mouseup', () => { drag = null; });
document.addEventListener('touchstart', e => { if (grab(e, e.touches[0].clientX)) e.preventDefault(); }, { passive: false });
document.addEventListener('touchmove', e => { if (drag !== null) { dragTo(e.touches[0].clientX); e.preventDefault(); } }, { passive: false });
document.addEventListener('touchend', () => { drag = null; });

document.addEventListener('click', e => {
  const t = e.target;
  if (t.dataset.page !== undefined) return go(+t.dataset.page);
  if (t.dataset.chip !== undefined) return jump(+t.dataset.chip);
  if (t.id === 'vSet' || t.id === 'vTest') { state.side = t.id === 'vTest'; return paint(); }
  if (t.id === 'resetAll') return resetAll(t);
  if (t.id === 'close') return send({ close: true });
  if (t.id === 'copy') return copyChanges(t);
  const el = t.closest('.row');
  if (!el) return;
  state.sel = +el.dataset.i;
  if (t.dataset.act) apply(rows[state.sel], t.dataset.act);
  else if (rows[state.sel].f.kind === 'bool') apply(rows[state.sel], 'flip');
  mark(false);
});

let armed = 0;
function resetAll(button) {
  if (Date.now() - armed > 3000) { armed = Date.now(); button.textContent = 'Press again to reset all'; setTimeout(() => { button.textContent = 'Reset all'; }, 3000); return; }
  state.mod = { ...DEF.mod }; state.hit = { ...DEF.hit }; state.locks = {}; armed = 0; button.textContent = 'Reset all';
  send({ set: 'mod', values: state.mod }); send({ set: 'hit', values: state.hit }); save(); paint();
}
function copyChanges(button) {
  const diff = b => Object.fromEntries(Object.entries(state[b]).filter(([k, v]) => v !== DEF[b][k]));
  const text = JSON.stringify({ hitChance: diff('hit'), settings: diff('mod') });
  const fallback = () => {
    let out = $('out');
    if (!out) { $('list').insertAdjacentHTML('afterbegin', '<textarea id="out" readonly></textarea>'); out = $('out'); }
    out.value = text; state.side = false; $('main').className = ''; out.focus(); out.select(); $('list').scrollTop = 0;
  };
  if (navigator.clipboard) navigator.clipboard.writeText(text).then(() => { button.textContent = 'Copied'; setTimeout(() => { button.textContent = 'Copy my changes'; }, 2000); }, fallback);
  else fallback();
}

// ---- Controller and keyboard ----
function act(name) {
  const page = PAGES[state.page];
  const chips = page.hit ? HIT.length : page.chips.length;
  const from = state.side ? firstSide : 0, to = (state.side ? rows.length : firstSide) - 1;
  if (name === 'up' || name === 'down') { state.sel = state.sel + (name === 'up' ? -1 : 1); if (state.sel < from) state.sel = to; if (state.sel > to) state.sel = from; mark(true); }
  else if ((name === 'less' || name === 'more') && rows[state.sel]) { apply(rows[state.sel], name); mark(true); }
  else if (name === 'A' && rows[state.sel]) { apply(rows[state.sel], rows[state.sel].f.kind === 'bool' ? 'flip' : 'more'); mark(true); }
  else if (name === 'X' && rows[state.sel]) { apply(rows[state.sel], 'reset'); mark(true); }
  else if (name === 'Y' && page.hit) { state.side = !state.side; paint(); state.sel = state.side ? firstSide : 0; mark(true); }
  else if (name === 'LB' || name === 'RB') { go(state.page + (name === 'LB' ? -1 : 1)); mark(true); }
  else if (name === 'LT' || name === 'RT') { jump((state.chip + (name === 'LT' ? -1 : 1) + chips) % chips); mark(true); }
  else if (name === 'RS' && rows[state.sel] && POINTS.includes(rows[state.sel].f.key)) { apply(rows[state.sel], 'lock'); mark(true); }
  else if (name === 'B') send({ close: true });
}
window.addEventListener('prisma-controller-action', e => { const { action, state: s } = e.detail; if (s !== 'released') act(action); });
const KEYS = { ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'less', ArrowRight: 'more', Enter: 'A', ' ': 'A', x: 'X', y: 'Y', q: 'LB', e: 'RB', '[': 'LT', ']': 'RT', l: 'RS', Escape: 'B' };
document.addEventListener('keydown', e => {
  if (e.ctrlKey || e.metaKey || e.altKey || e.target.id === 'out') return;
  if ((e.key === 'Enter' || e.key === ' ') && e.target.tagName === 'BUTTON') return;
  const name = KEYS[e.key];
  if (name) { e.preventDefault(); act(name); }
});
// In the game the page sits over the middle of the screen, and everything in it is sized from the screen. Nothing is
// magnified afterwards: the game's page engine drew magnified text on top of itself.
let inGame = false, size = 1;
function fit() {
  if (!inGame) return;
  size = clamp(Math.min(window.innerWidth * .86 / 1280, window.innerHeight * .86 / 800), .7, 3);
  document.documentElement.style.fontSize = `${(16 * size).toFixed(2)}px`;
}
window.addEventListener('resize', () => { fit(); paint(); });
// The game hands over the settings as they stand, each time the menu opens.
window.wiMenuLoad = json => {
  inGame = true;
  document.documentElement.classList.add('game');
  restore(typeof json === 'string' ? JSON.parse(json) : json);
  state.side = false; state.sel = 0;
  fit(); paint(true); mark(true);
  if (typeof window.wiMenu === 'function') window.wiMenu(`info\n${window.innerWidth}x${window.innerHeight}, text scale ${size.toFixed(2)}, pixel ratio ${window.devicePixelRatio}`);
};

const boot = saved => {
  if (saved && saved.mod) restore(saved); else try { restore(JSON.parse(localStorage.getItem(STORE))); } catch (e) {}
  paint(true);
};
const hot = window.claude && window.claude.hot;
if (hot && hot.snapshot) hot.snapshot(snapshot);
if (hot && hot.ready) hot.ready(boot); else boot(hot && hot.data);
})();
