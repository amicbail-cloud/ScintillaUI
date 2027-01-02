// The hit chance, as the plugin works it out (AccuracyCore.h), with every tunable figure taken from T.
const Model = (() => {
  const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
  const SPOT = { shotgun: 'Shotgun', pistol: 'Pistol', automatic: 'Auto', heavy: 'Heavy', launcher: 'Heavy', rifle: 'Rifle' };
  const spot = (T, type) => ({ to: T['range' + SPOT[type]], falloff: T['fall' + SPOT[type]] / 10 });
  const widening = (T, c) => Math.max(0.8, 1 + c.perkWiden + T.widenLevel / 1000 * clamp(c.level - 1, 0, 49) + T.widenPer / 100 * (clamp(c.perception, 1, 15) - 5));
  const scopeReach = (T, m) => {
    if (m <= 0) return 1;
    m = clamp(m, 2, 10);
    const a = 1 + T.scope2 / 100, b = 1 + T.scope4 / 100, d = 1 + T.scope6 / 100, e = 1 + T.scope10 / 100;
    return m <= 4 ? a + (b - a) * (m - 2) / 2 : m <= 6 ? b + (d - b) * (m - 4) / 2 : d + (e - d) * (m - 6) / 4;
  };
  const bare = (T, c) => spot(T, c.type).to * widening(T, c) * clamp(c.barrel, 0.7, 1.3);
  const inRange = (T, c) => { const to = bare(T, c) * scopeReach(T, c.scope); return c.meters > to ? Math.pow(to / c.meters, spot(T, c.type).falloff) : 1; };
  const breath = (T, c) => {
    if (!c.breath || c.scope <= 0) return 1;
    const m = clamp(c.scope, 2, 10);
    return 1 + T.breath / 100 * clamp((c.meters - m) / m, -1, 1);
  };
  const moving = (T, c) => {
    const walk = T.walk / 100, run = T.run / 100;
    if (c.jumping) return run;
    const v = c.playerSpeed;
    const lost = c.sprinting ? run : v <= 0.3 ? 0 : v < 1.2 ? walk * (v - 0.3) / 0.9 : v <= 2.5 ? walk : walk + (run - walk) * clamp(v - 2.5, 0, 1);
    return lost * c.moveScale;
  };
  const across = (T, c) => 1 - T.across / 100 * clamp((c.across - 0.3) / 3.2, 0, 1) * (1 - 0.5 * clamp(c.tight, 0, 1));
  const stance = (T, c) => {
    const most = c.type === 'shotgun' || c.type === 'pistol' ? T.tightShort / 100 : c.type === 'automatic' ? T.tightAuto / 100 : 0;
    let s = { crouch: c.crouched ? 1 + T.crouch / 100 : 1, braced: c.braced ? 1 + T.braced / 100 : 1, tight: 1 + most * clamp(c.tight, 0, 1) };
    const all = s.crouch * s.braced * s.tight, cap = 1 + T.stanceCap / 100;
    if (all > cap) { const k = Math.log(cap) / Math.log(all); s = { crouch: Math.pow(s.crouch, k), braced: Math.pow(s.braced, k), tight: Math.pow(s.tight, k) }; }
    return s;
  };
  const gunPoints = (T, c) => {
    if (c.sightedCone < 0) return T.ptsGun * 0.6;
    const cone = c.type === 'shotgun' ? c.sightedCone / 12 : c.sightedCone;
    return T.ptsGun * clamp((2.2 - cone) / 1.6, 0.3, 1);
  };
  const parts = (T, c) => ({
    basic: T.ptsBasic,
    gun: gunPoints(T, c),
    perk: T.ptsPerk * clamp(c.perkRank, 0, 5) / 5,
    perception: T.ptsPer * clamp(c.perception, 1, 10) / 10,
    level: T.ptsLevel / 10 + (T.ptsLevel - T.ptsLevel / 10) * clamp(c.level - 1, 0, 49) / 49,
  });
  const built = (T, c) => Object.values(parts(T, c)).reduce((a, b) => a + b, 0) / 100;
  const stateBonus = (T, s) => s.down ? T.down / 100 : s.unaware || s.held ? T.unaware / 100 : s.busy ? T.busy / 100 : 0;
  const factors = (T, c) => {
    const out = [];
    const add = (name, times) => { if (Math.abs(times - 1) > 0.005) out.push({ name, times, sign: times > 1 ? 1 : -1 }); };
    add('Body part', c.part);
    add('Target size', c.size);
    add('Target crossing', across(T, c));
    add(c.jumping ? 'Jumping' : c.sprinting || c.playerSpeed >= 3 ? 'Running' : 'Walking', 1 - moving(T, c));
    add('Just raised', 1 - T.unsettled / 100 * clamp(c.unsettled, 0, 1));
    add('Crippled arm', Math.pow(1 - T.arm / 100, clamp(c.crippledArms, 0, 2)));
    const s = stance(T, c);
    add('Crouched', s.crouch);
    add('Braced', s.braced);
    add('Tight space', s.tight);
    add('Close range', c.meters <= bare(T, c) / 4 ? 1 + T.close / 100 : 1);
    const b = breath(T, c);
    add(b > 1 ? 'Holding breath' : 'Breath, too close', b);
    add('Target state', 1 + stateBonus(T, c.state));
    add('VATS Enhanced', c.vats ? 1 + T.vats / 100 : 1);
    add("Stalker's", c.stalker ? 1 + T.stalker / 100 : 1);
    add('Mentats', c.mentats ? 1 + T.mentats / 100 : 1);
    add('Past sweet spot', inRange(T, c));
    add('Behind cover', c.cover ? 1 - T.cover / 100 : 1);
    return out;
  };
  const FAR = 'Past sweet spot', COVER = 'Behind cover';
  const grown = (T, c) => factors(T, c).reduce((x, f) => f.name === FAR || f.name === COVER ? x : x * f.times, built(T, c));
  const aim = (T, c) => clamp(grown(T, c) * inRange(T, c), 0.01, T.cap / 100);
  const chance = (T, c) => Math.round(Math.round(aim(T, c) * 100) * (c.cover ? 1 - T.cover / 100 : 1));
  // A base (what you and the gun are worth with nothing else going on), then what each thing adds or takes.
  const breakdown = (T, c) => {
    const list = factors(T, c), on = [], b = built(T, c);
    const value = () => {
      let x = b, range = 1, cover = 1;
      for (const f of on) { if (f.name === FAR) range = f.times; else if (f.name === COVER) cover = f.times; else x *= f.times; }
      return Math.round(Math.round(clamp(x * range, 0.01, T.cap / 100) * 100) * cover);
    };
    const base = value();
    let before = base;
    for (const sign of [-1, 1]) for (const f of list.filter(f => f.sign === sign)) { on.push(f); const after = value(); f.delta = after - before; before = after; }
    return { base, list };
  };
  return { parts, built, aim, chance, breakdown, bare, scopeReach };
})();
if (typeof module !== 'undefined') module.exports = Model;
