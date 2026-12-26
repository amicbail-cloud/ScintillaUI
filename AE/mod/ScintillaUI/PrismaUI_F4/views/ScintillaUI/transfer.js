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
const PAGE = 14;

let data = { name: 'Container', mine: [], other: [], carry: null, caps: 0 };
let side = 0, cat = 0, sub = null, sortKey = null, sortDir = 1, query = '', compare = false, inspect = false, searching = false;
let sel = [0, 0], selId = [null, null], shownModel = '';
let many = null, keysShown = '';   // many: the "how many?" box, { side, id, n, max }
// The game asks how many once a stack is bigger than this; smaller stacks move one at a time.
const ASK_ABOVE = 5;
const MARKS = {
  fav: '<svg class="mark" viewBox="0 0 24 24" aria-label="Favourite"><path d="M12 21s-9-5.6-9-12a5 5 0 0 1 9-3 5 5 0 0 1 9 3c0 6.4-9 12-9 12z"/></svg>',
  steal: '<svg class="hand" viewBox="0 0 24 24" aria-label="Stealing"><path d="M8 13V5.5a1.5 1.5 0 0 1 3 0V11M11 11V4a1.5 1.5 0 0 1 3 0v7M14 11V5.5a1.5 1.5 0 0 1 3 0V14c0 4-2.5 7-6 7-2.5 0-3.8-1-5-3l-2.5-4.3a1.5 1.5 0 0 1 2.5-1.6L8 14"/></svg>'
};
const mode = () => data.mode || 'loot';
const theft = () => mode() === 'steal' || mode() === 'pickpocket';
const barter = () => mode() === 'barter';

const $ = s => document.querySelector(s);
const svg = k => `<svg viewBox="0 0 24 24">${ICONS[k] || ICONS.misc}</svg>`;
// The FallUI picture for an item when the icon pack is installed, the drawn one otherwise.
const PACK_KIND = { rifle: 'AssaultRifle', weapon: 'Pistol', knife: 'MeleeOneHand', grenade: 'Grenade', mine: 'Mine', apparel: 'Shirt', aid: 'MedSyringe',
  food: 'Food', cooked: 'Meat', raw: 'Meat', drink: 'Water', booze: 'Beer', misc: 'Sack', junk: 'Tools', note: 'Paper', ammo: 'Ammo' };
function itemIcon(x) {
  const lib = data.fallUIIcons !== false && window.FALLUI_ICONS;
  if (!lib || !window.ScintillaIconName) return svg(x.i);
  const kind = PACK_KIND[x.i] || PACK_KIND[x.g];
  // Names are only trusted to pick a more exact picture within gear; elsewhere the kind the game reports is right.
  const named = window.ScintillaIconName({ n: x.n, g: x.g });
  const byName = named && named !== 'Sack' && named !== 'Shirt';
  const icon = lib[byName ? named : kind] || lib[named];
  return icon ? `<svg class="pack" viewBox="0 0 ${icon.w} ${icon.h}">${icon.g}</svg>` : svg(x.i);
}
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const weightText = w => w > 0 && Math.round(w * 10) === 0 ? '<0.1' : Math.round(w * 10) / 10;
const perWeight = x => x.w ? Math.round(x.v / x.w) : null;
const COLUMN = { AMMO: x => x.ammo, DMG: x => x.dmg, RNG: x => x.rng, DR: x => x.dr, ER: x => x.er, RR: x => x.rr, EXTRAS: x => x.ex,
  HP: x => x.hp, Rads: x => x.rad, WT: x => x.w, VAL: x => x.v, PRICE: x => x.price, 'V/W': perWeight, TYPE: x => TYPES[x.g] || 'Misc', 'DMG/ARM': x => x.dmg ?? x.dr };
const TYPES = { weapon: 'Weapon', apparel: 'Apparel', aid: 'Aid', food: 'Food', misc: 'Misc', junk: 'Junk', note: 'Note', ammo: 'Ammo' };
const columns = () => barter() ? ['WT', 'PRICE'] : ({ weapon: ['AMMO', 'DMG', 'RNG', 'WT', 'VAL', 'V/W'], apparel: ['DR', 'ER', 'RR', 'WT', 'VAL', 'V/W'],
  aid: ['EXTRAS', 'HP', 'Rads', 'WT', 'VAL', 'V/W'], food: ['EXTRAS', 'HP', 'Rads', 'WT', 'VAL', 'V/W'] , all: ['DMG/ARM', 'WT', 'VAL', 'V/W'] }[CATS[cat][0]] || ['WT', 'VAL', 'V/W']);
// Your own list sits in the narrower middle panel.
const myColumns = () => ['WT', barter() ? 'PRICE' : 'VAL'];
// What is on someone is marked in words, so it can be found at a glance.
const wornTag = x => x.eq ? `<span class="tag on-body">${x.g === 'weapon' || x.g === 'ammo' ? 'HELD' : 'WORN'}</span>` : '';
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
  rows.push(['Mods', x.mods], ['Weight', x.w != null ? weightText(x.w) : null, 'w']);
  if (barter()) rows.push(['Price', x.price != null ? `${x.price} each` : null]);
  else rows.push(['Value', x.v, 'v'], ['Value/weight', perWeight(x) ?? '–']);
  return rows.filter(r => r[1] != null && r[1] !== '')
    .map(r => `<div class="st ${wide(r)}"><span>${r[0]}</span><b>${esc(r[1])}${r[2] ? delta(r[2]) : ''}</b></div>`).join('');
}

// Which figures need a whole row of the card to themselves.
const wide = r => String(r[1]).length > 40 ? 'wide long' : String(r[1]).length > 9 || r[0] === 'Ammo' ? 'wide' : '';

const selected = () => visible(side)[sel[side]] || null;
const tradeStaged = () => barter() && (((data.trade || {}).amount || 0) > 0 || [...listOf(0), ...listOf(1)].some(x => x.in));
const verb = x => {
  if (barter()) return x && x.in >= x.q ? 'Undo' : side ? 'Buy' : 'Sell';
  if (side) return theft() ? 'Steal' : 'Take';
  return mode() === 'pickpocket' ? 'Plant' : 'Store';
};
// The second action: put gear on a companion or settler, or reset a trade, or invest in the shop.
function altAction(x) {
  if (mode() === 'companion' && side === 1 && x && (x.g === 'apparel' || x.g === 'weapon'))
    return { label: x.eq ? 'Unequip' : 'Equip on them', send: { do: 'equip', side, id: x.id } };
  if (tradeStaged()) return { label: 'Reset trade', send: { do: 'reset' } };
  if (barter() && data.trade && data.trade.canInvest) return { label: 'Invest', send: { do: 'invest' } };
  return null;
}

function keyBar(x) {
  const pad = data.pad, alt = altAction(x), out = [];
  const add = (act, keyboard, button, label) => {
    const cap = pad ? button : keyboard;
    if (cap) out.push(`<div data-act="${act}"><em class="${cap.length === 1 ? 'round' : ''}">${cap}</em><span>${label}</span></div>`);
  };
  if (inspect) { add('inspect', 'X', 'RS', 'Back to lists'); return out.join(''); }
  add('go', 'E', 'A', verb(x));
  if (barter()) add('all', 'R', 'X', 'Accept trade');
  else if (mode() !== 'pickpocket') add('all', 'R', 'X', mode() === 'steal' ? 'Steal all' : 'Take all');
  if (alt) add('alt', 'T', 'Y', alt.label);
  if (SUBS[CATS[cat][0]]) add('sub', null, 'LS', 'Sub-category');
  add('sort', null, 'LT', 'Sort');
  if (mode() !== 'pickpocket') add('compare', 'Y', 'RT', 'Compare');
  add('inspect', 'X', 'RS', 'Inspect');
  add('search', 'F', null, 'Search');
  add('swap', null, '✥', 'Move / side');
  add('exit', 'Tab', 'B', barter() ? 'Cancel' : 'Exit');
  return out.join('');
}

function manyBox() {
  const x = many && listOf(many.side).find(y => y.id === many.id);
  if (!x) { many = null; return ''; }
  many.max = x.q;
  many.n = Math.max(1, Math.min(many.n, many.max));
  const k = (act, keyboard, button, label) => `<div data-act="${act}"><em>${data.pad ? button : keyboard}</em><span>${label}</span></div>`;
  return `<div class="veil"></div><div class="many"><h3>${esc(x.n)}: how many?</h3><b>${many.n}</b>`
    + `<u data-bar><i style="width:${many.n / many.max * 100}%"></i></u><small>of ${many.max}</small><div class="mkeys">`
    + k('less', '◄', '✥ ◄', '1 less') + k('more', '►', '✥ ►', '1 more') + k('prev', '▼', 'LB', '10 less') + k('next', '▲', 'RB', '10 more')
    + k('all', 'R', 'X', 'All') + k('go', 'E', 'A', verb(x)) + k('back', 'Tab', 'B', 'Cancel') + '</div></div>';
}

function tradeBox() {
  const t = data.trade || {};
  const worth = list => list.reduce((sum, x) => sum + (x.in || 0) * (x.price || 0), 0);
  const buying = worth(listOf(0)), selling = worth(listOf(1));
  const pays = t.pays !== false, amount = t.amount || 0;
  const mine = data.caps, theirs = t.vendorCaps || 0;
  const after = (from, change) => Math.max(0, from + change);
  const line = (label, value, cls = '') => `<div class="${cls}"><span>${label}</span><span>${value}</span></div>`;
  return (buying ? line('Buying', buying) : '') + (selling ? line('Selling', selling) : '')
    + line(pays || !amount ? 'You pay' : 'You get', amount, 'due')
    + line('Your caps', amount ? `${mine} → ${after(mine, pays ? -amount : amount)}` : mine, pays && amount > mine ? 'short' : '')
    + line('Their caps', amount ? `${theirs} → ${after(theirs, pays ? amount : -amount)}` : theirs, !pays && amount > theirs ? 'short' : '');
}

function pickBox(x) {
  const odds = x && data.pick && data.pick.id === x.id && data.pick.side === side ? data.pick.percent : null;
  return `<small>PICKPOCKETING</small><b>${odds == null ? '–' : odds + '%'}</b><span>chance to ${side ? 'steal' : 'plant'} this</span><em>Get caught and they turn hostile</em>`;
}

function cardNote(x) {
  if (mode() === 'steal' && side) return '<div class="crime">STEALING</div>';
  if (mode() === 'pickpocket' && side && x.eq) return '<div class="warn">Equipped: may need a perk</div>';
  if (mode() === 'pickpocket' && !side && (x.i === 'grenade' || x.i === 'mine')) return '<div class="warn">Live explosive: may need a perk</div>';
  if (mode() === 'companion' && side && x.eq) return `<div class="note">Worn by ${esc(data.name)}</div>`;
  return '';
}

// What a legendary item does, in smaller writing under its name.
const abilities = x => (x.ab || []).map(a => `<em class="abil">${esc(a)}</em>`).join('');
// Weapon names carry the same elemental effect as on the HUD. Painted ones are kept, so moving about doesn't restart them.
const lookOf = x => x.g === 'weapon' && window.ScintillaFx ? window.ScintillaFx.lookFor([x.n, ...(x.ab || [])].join(' ')) : '';
const named = (x, text) => `<u class="wn" data-look="${lookOf(x)}">${esc(text)}</u>`;
let painted = new Map(), ticker = 0;
function paintNames() {
  const next = new Map();
  if (data.fx !== false) document.querySelectorAll('.wn[data-look]:not([data-look=""])').forEach(el => {
    const w = el.offsetWidth, h = el.offsetHeight, look = el.dataset.look, text = el.textContent;
    if (!w) return;
    const key = [el.closest('#card') ? 'card' : 'worn', text, look, w, h].join('|');
    let fx = painted.get(key) || next.get(key);
    if (!fx) {
      const cs = getComputedStyle(el), PAD = 16, ABOVE = 20, BELOW = 14;
      fx = window.ScintillaFx.make({ fx: look, text, font: `${cs.fontWeight} ${cs.fontSize} ${cs.fontFamily}`, gap: parseFloat(cs.letterSpacing) || 0,
        w: w + PAD * 2, h: h + ABOVE + BELOW, x: PAD, y: ABOVE + h / 2 + 1, seed: 11 + text.length });
      fx.el.style.cssText = `position:absolute;z-index:-1;left:${-PAD}px;top:${-ABOVE}px;width:${w + PAD * 2}px;height:${h + ABOVE + BELOW}px;max-width:none;pointer-events:none`;
    }
    el.classList.add('lit-fx');
    el.appendChild(fx.el);
    next.set(key, fx);
  });
  painted = next;
  if (next.size && !ticker) ticker = setInterval(() => painted.forEach(fx => fx.step()), 55);
  else if (!next.size && ticker) { clearInterval(ticker); ticker = 0; }
}
// What you have on, laid out by the game's equipment slots, so an upgrade stands out while looting.
// Slot numbers are the game's biped slots; a.slots has bit (number - 30) set for each one a piece of apparel covers.
const SLOTS = [
  ['Head and neck', [['Head', [30, 31, 46]], ['Eyes', [47]], ['Mouth', [49]], ['Neck', [50]]]],
  ['Outfit and armour', [['Outfit', [33]], ['Chest', [41]], ['Left arm', [42]], ['Right arm', [43]], ['Left leg', [44]], ['Right leg', [45]]]]
];
const covers = (y, numbers) => !!y && y.g === 'apparel' && numbers.some(n => ((y.slots || 0) >>> (n - 30)) & 1);
const thrown = y => y.i === 'grenade' || y.i === 'mine';
const armour = y => [y.dr, y.er, y.rr].some(v => v) ? `${y.dr || 0} / ${y.er || 0} / ${y.rr || 0}` : '';

function wornBox(x) {
  const worn = listOf(0).filter(y => y.eq);
  const cell = (label, y, lit, figure) => `<div class="slot ${y ? 'full' : ''} ${lit ? 'lit' : ''}"><small>${label}${figure ? ' · ' + figure : ''}</small><span>${y ? named(y, y.n) : 'Empty'}</span>${y && y.g === 'weapon' ? abilities(y) : ''}</div>`;
  const group = (title, cells) => `<h4>${title}</h4><div class="grid">${cells.join('')}</div>`;
  const gun = worn.find(y => y.g === 'weapon' && !thrown(y)), bomb = worn.find(y => y.g === 'weapon' && thrown(y));
  const ring = worn.find(y => covers(y, [51]));
  const ammo = gun && gun.ammo && listOf(0).find(y => y.g === 'ammo' && y.n === gun.ammo);
  const like = y => !!x && !x.eq && x.g === 'weapon' && !!y && thrown(x) === thrown(y);
  return '<h3>Worn and readied</h3>'
    + group('In your hands', [cell('Weapon', gun, like(gun), gun && gun.dmg != null ? `DMG ${gun.dmg}` : ''), cell('Grenade or mine', bomb, like(bomb))])
    + SLOTS.map(([title, slots]) => group(title, slots.map(([label, numbers]) => {
      const y = worn.find(w => covers(w, numbers));
      return cell(label, y, x && !x.eq && covers(x, numbers), y && label === 'Outfit' ? armour(y) : '');
    }))).join('')
    + group('Extras', [cell('Ring', ring, x && !x.eq && covers(x, [51])), cell('Ammo', ammo && { n: `${ammo.n} (${ammo.q})` })]);
}

// The item card.
function cardBox(x) {
  if (!x) return '';
  const all = statRows(x), head = `<small>${TYPES[x.g] || 'Item'}</small><h2>${x.leg ? '★ ' : ''}${named(x, x.n)}</h2>${abilities(x)}`;
  return `<div class="info">${head}<div class="stats">${all}</div>${cardNote(x)}</div>`;
}

function render() {
  const badge = t => data.pad ? `<em>${t}</em>` : '';
  $('#tabs').innerHTML = badge('LB') + CATS.map((c, i) => `<div class="tab ${i === cat ? 'on' : ''}" data-cat="${i}" title="${c[1]}">${svg(c[2])}</div>`).join('') + badge('RB');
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
    const C = s ? columns() : myColumns();
    panel.className = 'panel ' + (s === side ? 'on' : '') + (s && theft() ? ' theft' : '');
    const by = k => k === sortKey ? 'by' : '';
    const theirs = data.theirCarry;
    const boxes = s && !barter() ? `<div class="box ${theirs && theirs.cur > theirs.max ? 'over' : ''}">${svg('wt')}${total(list)} / ${theirs ? `${theirs.cur} / ${theirs.max}` : `${total(listOf(1))} / ∞`}</div>` : '';
    const title = s ? esc(data.name) : 'You';
    const tag = x => x.in ? `<span class="tag">${s ? 'SELLING' : 'BUYING'}${x.in > 1 ? ' ' + x.in : ''}</span>` : '';
    panel.innerHTML = `<h3>${title}</h3>`
      + (s ? `<div class="subs">${(SUBS[CATS[cat][0]] || []).map(k => `<span data-sub="${k}" class="${!sub || sub === k ? 'on' : ''}">${svg(k)}</span>`).join('')}</div>` : '')
      + `<div class="hd"><div class="nm ${by('NAME')}" data-sort="NAME">Name</div>${C.map(k => `<span class="c ${k} ${by(k)}" data-sort="${k}">${k}</span>`).join('')}</div>`
      + (list.length ? list.slice(start, start + PAGE).map((x, k) => `<div class="row ${k + start === sel[s] ? 'sel' : ''} ${x.eq ? 'eq' : ''}" data-s="${s}" data-i="${k + start}"><span class="ico">${itemIcon(x)}</span>`
        + `<span class="nm"><span class="label">${x.leg ? '★ ' : ''}${esc(x.n)}${x.q > 1 ? ` (${x.q})` : ''}</span>${x.fav ? MARKS.fav : ''}${wornTag(x)}${s && theft() ? MARKS.steal : ''}${tag(x)}</span>`
        + C.map(k => `<span class="c ${k}">${esc(k === 'WT' && x.w != null ? weightText(x.w) : COLUMN[k](x) ?? '')}</span>`).join('') + '</div>').join('') : '<div class="empty">Nothing here</div>')
      + `<div class="boxes">${boxes}</div>`;
  });
  const carried = data.carry ? data.carry.cur : total(listOf(0)), max = data.carry ? data.carry.max : 0;
  $('#title').textContent = { barter: 'Barter', steal: 'Stealing', pickpocket: 'Pickpocket', companion: 'Companion' }[mode()] || 'Container';
  $('#carry').innerHTML = `<div class="load ${max && carried > max ? 'over' : ''}"><div><small>Carry</small><span>${carried} / ${max}</span></div><u><i style="width:${max ? Math.min(100, carried / max * 100) : 0}%"></i></u></div><div class="caps"><small>Caps</small><b>${data.caps}</b></div>`;
  $('#card').innerHTML = cardBox(chosen);
  $('#pick').innerHTML = mode() === 'pickpocket' ? pickBox(chosen) : '';
  $('#worn').innerHTML = ['loot', 'steal', 'companion'].includes(mode()) ? wornBox(chosen) : '';
  $('#trade').innerHTML = barter() ? tradeBox() : '';
  $('#many').innerHTML = many ? manyBox() : '';
  const keys = keyBar(chosen);
  if (keys !== keysShown) $('#keys').innerHTML = keysShown = keys;
  paintNames();
  $('#st').classList.toggle('inspect', inspect);
  $('#find').classList.toggle('open', searching);
  fitCard();
  // The game draws the 3D item; tell it which one is selected.
  const model = chosen ? `${side}:${chosen.id}` : '';
  if (model && model !== shownModel) send({ do: 'show', side, id: chosen.id });
  shownModel = model;
}

// The card sits under the worn panel; if a long one would reach into it, it is drawn smaller.
function fitCard() {
  const card = $('#card'), worn = $('#worn');
  card.style.transform = '';
  if (inspect || !worn.offsetHeight || !card.offsetHeight) return;
  const room = card.offsetTop + card.offsetHeight - (worn.offsetTop + worn.offsetHeight) - 6;
  if (card.offsetHeight > room) card.style.transform = `scale(${room / card.offsetHeight})`;
}

const moveSelection = n => { sel[side] += n; selId[side] = null; };
const resetLists = () => { sub = null; sortKey = null; sel = [0, 0]; selId = [null, null]; };
const setCategory = i => { cat = (i + CATS.length) % CATS.length; resetLists(); };
function closeSearch() { searching = false; query = ''; $('#q').value = ''; $('#q').blur(); }
function resetView() { side = 0; cat = 0; compare = inspect = false; many = null; closeSearch(); resetLists(); shownModel = ''; }

// The pickpocket odds depend on how many are being moved.
function setMany(n) {
  many.n = Math.max(1, Math.min(n, many.max));
  if (mode() === 'pickpocket') send({ do: 'count', count: many.n });
}
function endMany() {
  many = null;
  if (mode() === 'pickpocket') send({ do: 'count', count: -1 });
}
function move(x, from, count) {
  send({ do: 'move', side: from, id: x.id, count });
  shownModel = '';   // the game picks its own item after a move; show ours again
}

const ACTIONS = {
  go() {
    if (many) {
      const x = listOf(many.side).find(y => y.id === many.id);
      if (x) move(x, many.side, many.n);
      many = null;
      return;
    }
    const x = selected();
    if (!x) return;
    if (x.q > ASK_ABOVE) { many = { side, id: x.id, n: x.q, max: x.q }; setMany(x.q); }
    else move(x, side, 1);
  },
  all() {
    if (many) setMany(many.max);
    else if (barter()) send({ do: 'accept' });
    else if (mode() !== 'pickpocket') send({ do: 'all' });
  },
  alt() {
    const action = altAction(selected());
    if (action) send(action.send);
  },
  less() { setMany(many.n - 1); },
  more() { setMany(many.n + 1); },
  inspect() { inspect = !inspect; send({ do: 'inspect', on: inspect }); },
  compare() { compare = !compare; },
  search() { if (searching) closeSearch(); else { searching = true; setTimeout(() => $('#q').focus()); } },
  sort() {
    const order = [null, ...columns()];
    sortKey = order[(order.indexOf(sortKey) + 1) % order.length];
    sortDir = sortKey ? -1 : 1;
  },
  sub() {
    const order = [null, ...(SUBS[CATS[cat][0]] || [])];
    sub = order[(order.indexOf(sub) + 1) % order.length];
    sel = [0, 0]; selId = [null, null];
  },
  exit() { resetView(); send({ do: 'exit' }); },
  back() { if (many) endMany(); else if (searching) closeSearch(); else if (inspect) ACTIONS.inspect(); else ACTIONS.exit(); },
  swap() { side = 1 - side; },
  prev() { if (many) setMany(many.n - 10); else setCategory(cat - 1); },
  next() { if (many) setMany(many.n + 10); else setCategory(cat + 1); },
  up() { moveSelection(-1); },
  down() { moveSelection(1); }
};
// While the "how many?" box is up, only these do anything.
const IN_BOX = ['go', 'all', 'back', 'less', 'more', 'prev', 'next'];
function act(name, repeat) {
  if (many) name = { up: 'next', down: 'prev', exit: 'back' }[name] || name;
  if (!name || (many && !IN_BOX.includes(name))) return;
  if (repeat && !['up', 'down', 'less', 'more', 'prev', 'next'].includes(name)) return;
  ACTIONS[name]();
  if (name !== 'exit') render();
}

// Controller buttons, bound by the plugin. The D-pad and left stick arrive as arrow keys.
const PAD = { A: 'go', B: 'back', X: 'all', Y: 'alt', LB: 'prev', RB: 'next', LT: 'sort', RT: 'compare', LS: 'sub', RS: 'inspect' };
window.addEventListener('prisma-controller-action', e => {
  const { action, state } = e.detail;
  if (state === 'released' || !PAD[action]) return;
  data.pad = true;
  act(PAD[action], state === 'repeat');
});

window.transferUpdate = json => {
  const message = typeof json === 'string' ? JSON.parse(json) : json;
  if (message.reset) resetView();
  else { data = message; render(); }
};

document.addEventListener('click', e => {
  const hit = s => e.target.closest(s);
  let m;
  if ((m = hit('[data-bar]'))) {
    const r = m.getBoundingClientRect();
    setMany(Math.round((e.clientX - r.left) / r.width * many.max));
  } else if ((m = hit('[data-act]'))) { act(m.dataset.act); return; }
  else if (many) return;
  else if ((m = hit('.row'))) {
    const s = +m.dataset.s, i = +m.dataset.i;
    if (s === side && i === sel[s]) ACTIONS.go();
    else { side = s; sel[s] = i; selId[s] = null; }
  } else if ((m = hit('[data-cat]'))) setCategory(+m.dataset.cat);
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
  if (!panel || many) return;
  side = panel.id === 'p1' ? 1 : 0;
  moveSelection(e.deltaY > 0 ? 1 : -1);
  render();
});
document.addEventListener('focusin', e => { if (e.target.id === 'q') searching = true; });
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
  const action = { ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: many ? 'less' : 'swap', ArrowRight: many ? 'more' : 'swap', e: 'go', Enter: 'go',
    r: 'all', t: 'alt', x: 'inspect', y: 'compare', f: 'search', q: 'prev', w: 'next', Tab: 'exit', Escape: 'back' }[key];
  if (!action) return;
  e.preventDefault();
  act(action, e.repeat);
});

// Centred, so screens taller or wider than 16:9 get an even margin.
const fit = () => {
  const k = Math.min(innerWidth / 1920, innerHeight / 1080);
  $('#st').style.transform = `translate(${(innerWidth - 1920 * k) / 2}px,${(innerHeight - 1080 * k) / 2}px) scale(${k})`;
};
addEventListener('resize', fit);
fit();

// transfer.html#preview in a browser shows sample items.
if (location.hash.startsWith('#preview')) {
  const screen = (location.hash.split('=')[1] || 'loot').replace(',pad', '');
  document.body.style.background = '#2d2c27';
  const item = (id, g, i, n, q, w, v, more = {}) => ({ id, g, i, n, q, w, v, ...more });
  data = {
    name: 'Workshop', carry: { cur: 214, max: 248 }, caps: 11371,
    mine: [item('1', 'weapon', 'rifle', 'Combat Shotgun', 1, 11, 192, { dmg: 62, rng: 47, ammo: 'Shotgun Shell', eq: true, fav: true, leg: true, mods: 'Hardened receiver, Long barrel' }),
      item('2', 'weapon', 'weapon', '10mm Pistol', 1, 3.5, 50, { dmg: 18, rng: 83, ammo: '10mm Round' }), item('3', 'apparel', 'apparel', 'Leather Chest Piece', 1, 6, 40, { dr: 20, er: 20, rr: 0, eq: true, slots: 1 << 11 }), item('8', 'apparel', 'apparel', 'Vault 111 Jumpsuit', 1, 1, 5, { dr: 0, er: 5, rr: 10, eq: true, slots: 1 << 3 }), item('9', 'apparel', 'apparel', 'Wedding Ring', 1, 0, 50, { eq: true, slots: 1 << 21 }),
      item('4', 'food', 'drink', 'Purified Water', 46, 0.5, 20, { hp: 40, fav: true }), item('5', 'food', 'raw', 'Radstag Meat', 2, 1, 50, { hp: 60, rad: 13 }), item('6', 'aid', 'aid', 'Stimpak', 7, 0.1, 48, { fav: true }),
      item('7', 'ammo', 'ammo', 'Shotgun Shell', 216, 0, 3)],
    other: Array.from({ length: 24 }, (_, n) => item('o' + n, n % 3 ? 'food' : 'junk', n % 3 ? 'raw' : 'junk', (n % 3 ? 'Tato ' : 'Desk Fan ') + n, n + 1, 0.5, 7 + n, n % 3 ? { hp: 10, rad: 5 } : {}))
  };
  if (screen === 'steal') Object.assign(data, { mode: 'steal', name: 'Cash Register' });
  if (screen === 'pickpocket') Object.assign(data, { mode: 'pickpocket', name: 'Settler', pick: { side: 1, id: 'o0', percent: 62 } });
  if (screen === 'companion') Object.assign(data, { mode: 'companion', name: 'Piper', theirCarry: { cur: 62, max: 150 } });
  if (screen === 'barter') {
    data.mode = 'barter'; data.name = 'Arturo';
    data.trade = { amount: 154, pays: true, vendorCaps: 420, canInvest: true };
    data.mine.forEach(x => x.price = x.v);
    data.other.forEach(x => x.price = x.v * 4);
    data.other[0].in = 1; data.mine[1].in = 1;
  }
  if (screen !== 'loot' && screen !== 'many') { side = 1; data.other[0].eq = true; }
  data.pad = location.hash.includes('pad');
  render();
  if (screen === 'many') { sel[0] = 6; selId[0] = null; render(); ACTIONS.go(); setMany(40); render(); }
}
