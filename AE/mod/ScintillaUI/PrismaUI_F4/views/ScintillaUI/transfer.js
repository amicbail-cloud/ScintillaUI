'use strict';
// The transfer menu. The plugin sends both lists through transferUpdate(); choices go back through transferAction().
const ICONS = {
  all: '<path d="M7 8h10l2 4v9H5v-9zM9 8V4h6v4M5 14h14M12 14v3"/>', star: '<path d="M12 3l2.7 5.8 6.3.8-4.6 4.4 1.2 6.3L12 17.2 6.4 20.3l1.2-6.3L3 9.6l6.3-.8z"/>',
  weapon: '<path d="M3 7h18v5h-9l-2 7H5l2-7H3z"/>', rifle: '<path d="M2 11h12l2-3h6v4h-8l-2 2h-3l-1 5H4l1-5H2z"/>',
  knife: '<path d="M4 20l5-5M8 12l4 4M10 14L20 4v6l-6 8"/>', grenade: '<circle cx="11" cy="14" r="6.5"/><path d="M9 7.5h4V5H9zM13 6h3l2 2"/>',
  mine: '<path d="M4 17h16l-2-5H6zM12 12V8M10 8h4"/>', apparel: '<path d="M8 4l4 3 4-3 5 4-3 4v8H6v-8L3 8z"/>',
  aid: '<path d="M14 4a4 4 0 016 6l-10 10a4 4 0 01-6-6zM9 9l6 6"/>', food: '<path d="M7 3v18M4 3v5a3 3 0 006 0V3M17 21V3c-3 2-3 8-3 11h3"/>',
  cooked: '<path d="M3 13h18a9 8 0 01-18 0zM8 9c-2-2 2-3 0-6M13 9c-2-2 2-3 0-6M18 9c-2-2 2-3 0-6"/>', raw: '<path d="M3 13h18a9 8 0 01-18 0z"/><circle cx="12" cy="6" r="4"/><path d="M12 6h.01"/>',
  drink: '<path d="M10 2h4v5l3 4v11H7V11l3-4zM7 14h10"/>', booze: '<path d="M3 4h18l-9 9zM12 13v8M7 21h10"/>',
  misc: '<path d="M9 3h6l-2 4h-2zM11 7C6 10 4 14 4 17c0 3 3 4 8 4s8-1 8-4c0-3-2-7-7-10z"/>', junk: '<path d="M14 4a5 5 0 00-4 7l-7 7 3 3 7-7a5 5 0 007-6l-3 3-3-1-1-3z"/>',
  note: '<path d="M6 3h9l4 4v14H6zM9 9h7M9 13h7M9 17h5"/>', ammo: '<path d="M5 21V9l2-5 2 5v12zM15 21V9l2-5 2 5v12z"/>',
  wt: '<path d="M8 9h8l3 12H5zM9 9a3 3 0 116 0"/>', caps: '<circle cx="12" cy="12" r="9"/><path d="M15 9a4 4 0 100 6"/>'
};
const CATS = [['all', 'All', 'all'], ['fav', 'Favourites', 'star'], ['weapon', 'Weapons', 'weapon'], ['apparel', 'Apparel', 'apparel'], ['aid', 'Aid', 'aid'],
  ['food', 'Food and drink', 'food'], ['misc', 'Misc', 'misc'], ['junk', 'Junk', 'junk'], ['note', 'Notes', 'note'], ['ammo', 'Ammo', 'ammo']];
const SUBS = { food: ['cooked', 'raw', 'drink', 'booze'], weapon: ['rifle', 'weapon'] };
const PAGE = 15;

let data = { name: 'Container', mine: [], other: [], carry: null, caps: 0 };
let side = 0, cat = 0, sub = null, sortKey = null, sortDir = 1, query = '', compare = false, inspect = false, searching = false;
let sel = [0, 0], selId = [null, null], shownModel = '';

const $ = s => document.querySelector(s);
const svg = k => `<svg viewBox="0 0 24 24">${ICONS[k] || ICONS.misc}</svg>`;
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const perWeight = x => x.w ? Math.round(x.v / x.w) : null;
const COLUMN = { AMMO: x => x.ammo, DMG: x => x.dmg, RNG: x => x.rng, DR: x => x.dr, ER: x => x.er, RR: x => x.rr, EXTRAS: x => x.ex,
  HP: x => x.hp, Rads: x => x.rad, WT: x => x.w, VAL: x => x.v, 'V/W': perWeight };
const columns = () => ({ weapon: ['AMMO', 'DMG', 'RNG', 'WT', 'VAL', 'V/W'], apparel: ['DR', 'ER', 'RR', 'WT', 'VAL', 'V/W'],
  aid: ['EXTRAS', 'HP', 'Rads', 'WT', 'VAL', 'V/W'], food: ['EXTRAS', 'HP', 'Rads', 'WT', 'VAL', 'V/W'] }[CATS[cat][0]] || ['WT', 'VAL', 'V/W']);
const listOf = s => (s ? data.other : data.mine) || [];
const inCategory = x => {
  const k = CATS[cat][0];
  return (k === 'all' || (k === 'fav' ? x.fav : x.g === k)) && (!sub || x.i === sub) && x.n.toLowerCase().includes(query);
};
function visible(s) {
  const out = listOf(s).filter(inCategory);
  const value = !sortKey || sortKey === 'NAME' ? x => x.n : COLUMN[sortKey];
  const direction = sortKey ? sortDir : 1;
  return out.sort((a, b) => {
    const A = value(a) ?? '', B = value(b) ?? '';
    return direction * (typeof A === 'string' || typeof B === 'string' ? String(A).localeCompare(String(B)) : A - B) || a.n.localeCompare(b.n);
  });
}
const total = list => Math.round(list.reduce((sum, x) => sum + x.w * x.q, 0));

function send(action) {
  if (typeof window.transferAction === 'function') window.transferAction(JSON.stringify(action));
}

function statRows(x) {
  const worn = compare && !x.eq && (listOf(0).find(y => y.eq && y.g === x.g && y.i === x.i) || listOf(0).find(y => y.eq && y.g === x.g));
  const delta = key => {
    if (!worn || x[key] == null || worn[key] == null) return '';
    const n = x[key] - worn[key];
    return n ? `<i class="${(key === 'w' ? -n : n) > 0 ? 'up' : 'down'}">${n > 0 ? '+' : ''}${+n.toFixed(1)}</i>` : '';
  };
  let rows;
  if (x.g === 'weapon') {
    const ammo = x.ammo && listOf(0).find(y => y.g === 'ammo' && y.n === x.ammo);
    rows = [['Damage', x.dmg, 'dmg'], ['Range', x.rng, 'rng'], ['Ammo', x.ammo && `${x.ammo} (${ammo ? ammo.q : 0})`]];
  } else if (x.g === 'apparel') rows = [['Ballistic resist', x.dr, 'dr'], ['Energy resist', x.er, 'er'], ['Radiation resist', x.rr, 'rr']];
  else rows = [['HP', x.hp], ['Rads', x.rad], ['Effect', x.ex]];
  rows.push(['Mods', x.mods], ['Weight', x.w, 'w'], ['Value', x.v, 'v'], ['Value/weight', perWeight(x) ?? '–']);
  return rows.filter(r => r[1] != null && r[1] !== '')
    .map(r => `<div class="st"><span>${r[0]}</span><b>${esc(r[1])}${r[2] ? delta(r[2]) : ''}</b></div>`).join('');
}

function render() {
  $('#tabs').innerHTML = CATS.map((c, i) => `<div class="tab ${i === cat ? 'on' : ''}" data-cat="${i}" title="${c[1]}">${svg(c[2])}</div>`).join('');
  const C = columns();
  let chosen = null;
  [0, 1].forEach(s => {
    const list = visible(s);
    // Stay on the same item when the lists change under us.
    const at = selId[s] === null ? -1 : list.findIndex(x => x.id === selId[s]);
    if (at >= 0) sel[s] = at;
    sel[s] = Math.max(0, Math.min(sel[s], list.length - 1));
    selId[s] = list[sel[s]] ? list[sel[s]].id : null;
    if (s === side) chosen = list[sel[s]] || null;
    const start = Math.max(0, Math.min(sel[s] - 9, list.length - PAGE));
    const panel = $('#p' + s);
    panel.className = 'panel ' + (s === side ? 'on' : '');
    const by = k => k === sortKey ? 'by' : '';
    const carried = data.carry ? data.carry.cur : total(listOf(0)), max = data.carry ? data.carry.max : 0;
    const boxes = s
      ? `<div class="box">${svg('wt')}${total(list)} / ${total(listOf(1))} / ∞</div>`
      : `<div class="box load ${max && carried > max ? 'over' : ''}">${svg('wt')}${total(list)} / ${carried} / ${max}<u><i style="width:${max ? Math.min(100, carried / max * 100) : 0}%"></i></u></div><div class="box">${svg('caps')}${data.caps}</div>`;
    panel.innerHTML = `<div class="subs">${(SUBS[CATS[cat][0]] || []).map(k => `<span data-sub="${k}" class="${!sub || sub === k ? 'on' : ''}">${svg(k)}</span>`).join('')}</div>`
      + `<div class="hd"><div class="nm ${by('NAME')}" data-sort="NAME">${s ? esc(data.name) : 'Inventory'}</div>${C.map(k => `<span class="c ${k} ${by(k)}" data-sort="${k}">${k}</span>`).join('')}</div>`
      + (list.length ? list.slice(start, start + PAGE).map((x, k) => `<div class="row ${k + start === sel[s] ? 'sel' : ''}" data-s="${s}" data-i="${k + start}"><span class="ico">${svg(x.i)}</span>`
        + `<span class="nm">${x.leg ? '★ ' : ''}${esc(x.n)}${x.q > 1 ? ` (${x.q})` : ''}${x.fav ? '<span class="mark">♥</span>' : ''}${x.eq ? '<span class="mark">◆</span>' : ''}</span>`
        + C.map(k => `<span class="c ${k}">${esc(COLUMN[k](x) ?? '')}</span>`).join('') + '</div>').join('') : '<div class="empty">Nothing here</div>')
      + `<div class="boxes">${boxes}</div>`;
  });
  $('#card').innerHTML = chosen ? `<small>SELECTED</small><h2>${esc(chosen.n)}</h2>${statRows(chosen)}` : '';
  $('#verb').textContent = side ? 'Take' : 'Store';
  $('#st').classList.toggle('inspect', inspect);
  $('#find').classList.toggle('open', searching);
  // The game draws the 3D item; tell it which one is selected.
  const model = chosen ? `${side}:${chosen.id}` : '';
  if (model && model !== shownModel) send({ do: 'show', side, id: chosen.id });
  shownModel = model;
}

const moveSelection = n => { sel[side] += n; selId[side] = null; };
const resetLists = () => { sub = null; sortKey = null; sel = [0, 0]; selId = [null, null]; };
const setCategory = i => { cat = (i + CATS.length) % CATS.length; resetLists(); };
function closeSearch() { searching = false; query = ''; $('#q').value = ''; $('#q').blur(); }
function resetView() { side = 0; cat = 0; compare = inspect = false; closeSearch(); resetLists(); shownModel = ''; }

const ACTIONS = {
  go() {
    const x = visible(side)[sel[side]];
    if (x && !x.eq) send({ do: 'move', side, id: x.id, count: x.q });
  },
  all() { send({ do: 'all' }); },
  inspect() { inspect = !inspect; },
  compare() { compare = !compare; },
  search() { if (searching) closeSearch(); else { searching = true; setTimeout(() => $('#q').focus()); } },
  exit() { resetView(); send({ do: 'exit' }); },
  back() { if (searching) closeSearch(); else if (inspect) inspect = false; else ACTIONS.exit(); },
  swap() { side = 1 - side; },
  prev() { setCategory(cat - 1); },
  next() { setCategory(cat + 1); },
  up() { moveSelection(-1); },
  down() { moveSelection(1); }
};

window.transferUpdate = json => {
  const message = typeof json === 'string' ? JSON.parse(json) : json;
  if (message.reset) resetView();
  else { data = message; render(); }
};

document.addEventListener('click', e => {
  const hit = s => e.target.closest(s);
  let m;
  if ((m = hit('.row'))) {
    const s = +m.dataset.s, i = +m.dataset.i;
    if (s === side && i === sel[s]) ACTIONS.go();
    else { side = s; sel[s] = i; selId[s] = null; }
  } else if ((m = hit('[data-act]'))) ACTIONS[m.dataset.act]();
  else if ((m = hit('[data-cat]'))) setCategory(+m.dataset.cat);
  else if ((m = hit('[data-sub]'))) { sub = sub === m.dataset.sub ? null : m.dataset.sub; sel = [0, 0]; selId = [null, null]; }
  else if ((m = hit('[data-sort]'))) {
    const k = m.dataset.sort;
    if (sortKey === k) sortDir = -sortDir;
    else { sortKey = k; sortDir = k === 'NAME' ? 1 : -1; }
  } else return;
  render();
});
document.addEventListener('wheel', e => {
  const panel = e.target.closest('.panel');
  if (!panel) return;
  side = panel.id === 'p1' ? 1 : 0;
  moveSelection(e.deltaY > 0 ? 1 : -1);
  render();
});
document.addEventListener('input', e => {
  if (e.target.id !== 'q') return;
  query = e.target.value.toLowerCase();
  sel = [0, 0]; selId = [null, null];
  render();
});
document.addEventListener('keydown', e => {
  if (e.target.id === 'q') {
    if (e.key === 'Escape' || e.key === 'Tab') closeSearch();
    else if (e.key === 'Enter') e.target.blur();
    else return;
    e.preventDefault();
    render();
    return;
  }
  const key = e.key.length === 1 ? e.key.toLowerCase() : e.key;
  const action = { ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'swap', ArrowRight: 'swap', e: 'go', Enter: 'go', r: 'all', x: 'inspect', y: 'compare',
    f: 'search', q: 'prev', w: 'next', Tab: 'exit', Escape: 'back' }[key];
  if (!action) return;
  e.preventDefault();
  if (e.repeat && !['up', 'down'].includes(action)) return;
  ACTIONS[action]();
  if (action !== 'exit') render();
});

const fit = () => { $('#st').style.transform = `scale(${Math.min(innerWidth / 1920, innerHeight / 1080)})`; };
addEventListener('resize', fit);
fit();

// transfer.html#preview in a browser shows sample items.
if (location.hash === '#preview') {
  document.body.style.background = '#2d2c27';
  const item = (id, g, i, n, q, w, v, more = {}) => ({ id, g, i, n, q, w, v, ...more });
  data = {
    name: 'Workshop', carry: { cur: 214, max: 248 }, caps: 11371,
    mine: [item('1', 'weapon', 'rifle', 'Combat Shotgun', 1, 11, 192, { dmg: 62, rng: 47, ammo: 'Shotgun Shell', eq: true, fav: true, leg: true, mods: 'Hardened receiver, Long barrel' }),
      item('2', 'weapon', 'weapon', '10mm Pistol', 1, 3.5, 50, { dmg: 18, rng: 83, ammo: '10mm Round' }), item('3', 'apparel', 'apparel', 'Leather Chest Piece', 1, 6, 40, { dr: 20, er: 20, rr: 0, eq: true }),
      item('4', 'food', 'drink', 'Purified Water', 46, 0.5, 20, { hp: 40, fav: true }), item('5', 'food', 'raw', 'Radstag Meat', 2, 1, 50, { hp: 60, rad: 13 }), item('6', 'aid', 'aid', 'Stimpak', 7, 0.1, 48, { fav: true }),
      item('7', 'ammo', 'ammo', 'Shotgun Shell', 216, 0, 3)],
    other: Array.from({ length: 24 }, (_, n) => item('o' + n, n % 3 ? 'food' : 'junk', n % 3 ? 'raw' : 'junk', (n % 3 ? 'Tato ' : 'Desk Fan ') + n, n + 1, 0.5, 7 + n, n % 3 ? { hp: 10, rad: 5 } : {}))
  };
  render();
}
