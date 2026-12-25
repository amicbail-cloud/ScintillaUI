/* EmberUI's effect rules on the Fallout HUD: weapon names play for a few seconds after a change (or always),
   bars react for a moment when something hits. Settings arrive as settings.fx = {style, weapons, bars}. */
(function () {
  if (!window.ScintillaFx || !window.hudUpdate) return;
  var draw = window.hudUpdate, stage = document.getElementById("stage");
  var set = { style: 1, weapons: "dynamic", bars: "dynamic" }, calm = 5;
  var weapon = "", armed = "", seen = null, made = null, hurt = {}, last = {}, timer = 0;
  var PAD = 16, ABOVE = 20, BELOW = 14, HOLD = 2500;
  /* Legendary and damage-type words in the weapon's name. English names only, as in EmberUI. */
  var NAMES = [
    [/incendiary|flamer|molotov/i, "fire"], [/freez|cryo/i, "frost"], [/electrif|tesla|shock/i, "shock"],
    [/poison/i, "poison"], [/wounding|ripper/i, "bleed"], [/lifegiving/i, "absorb"], [/relentless/i, "drainmp"],
    [/crippling/i, "drainsp"], [/plasma/i, "plasma"], [/irradiat|gamma|radium/i, "radiation"],
    [/explosive|fat man|launcher/i, "blast"], [/two shot/i, "conjure"], [/v\.?a\.?t\.?s/i, "soul"],
    [/nocturnal/i, "fear"], [/staggering/i, "paralyse"], [/lucky/i, "heal"], [/slayer|hunter's|exterminator|assassin|troubleshooter|mutant/i, "sun"],
    [/quickdraw/i, "illusion"], [/penetrating/i, "alter"], [/furious/i, "chaos"], [/laser/i, "laser"],
    [/kremvh|deliverer|spray n|lorenzo|overseer's guardian/i, "arcane"]
  ];
  function lookFor(text) {
    for (var i = 0; i < NAMES.length; i++) if (NAMES[i][0].test(text)) return NAMES[i][1];
    return "";
  }
  function hidden(el) {
    for (; el && el !== stage; el = el.parentElement) {
      var cs = getComputedStyle(el);
      if (cs.display === "none" || cs.visibility === "hidden" || parseFloat(cs.opacity) < 0.5) return true;
    }
    return false;
  }
  function plain(el) {
    var c = el.querySelector("canvas");
    if (c) el.removeChild(c);
    el.style.textShadow = el.style.zIndex = "";
  }
  function nameEffect() {
    var el = document.getElementById("wName");
    if (!el) return null;
    var text = (el.textContent || "").trim(), now = Date.now(), leg = document.getElementById("wLegTxt");
    var fx = lookFor(text + " " + (leg && leg.offsetWidth ? leg.textContent : ""));
    if (!seen || seen.key !== text) seen = { key: text, until: now + calm * 1000 };
    var on = set.style === 1 && fx && set.weapons !== "off" && (set.weapons === "on" || now < seen.until) && !hidden(el);
    if (!on || !el.offsetWidth) { plain(el); made = null; return null; }
    var cs = getComputedStyle(el), w = el.offsetWidth + PAD * 2, h = el.offsetHeight + ABOVE + BELOW;
    var key = [text, fx, w, h].join("|");
    if (!made || made.key !== key) {
      plain(el);
      var shown = cs.textTransform === "uppercase" ? text.toUpperCase() : text;
      made = { key: key, fx: window.ScintillaFx.make({ fx: fx, text: shown, font: cs.fontWeight + " " + cs.fontSize + " " + cs.fontFamily,
        gap: parseFloat(cs.letterSpacing) || 0, w: w, h: h, x: PAD, y: ABOVE + el.offsetHeight / 2 + 1, seed: 11 + shown.length }) };
      made.fx.el.style.cssText = "position:absolute;z-index:-1;left:" + -PAD + "px;top:" + -ABOVE + "px;width:" + w + "px;height:" + h + "px;max-width:none;pointer-events:none";
    }
    if (made.fx.el.parentNode !== el) { el.style.position = "relative"; el.appendChild(made.fx.el); }
    el.style.display = "inline-block";
    el.style.zIndex = "0";
    el.style.textShadow = "0 1px 2px rgba(0,0,0,.9),0 0 3px rgba(0,0,0,.7)";
    return made.fx;
  }
  /* The filled part of a bar, in stage pixels. */
  var BARS = {
    hp: function () { return filled("#k-hp.bar svg", last.hp, last.hpMax); },
    ap: function () { return filled("#k-ap.bar svg", last.ap, last.apMax); },
    enemy: function () { return filled("#target .t-bar", null, null, "#tFill"); },
    xp: function () { return filled("#xp .xpbar", null, null, "#xpFill"); }
  };
  function filled(track, value, max, fill) {
    var t = stage.querySelector(track);
    if (!t || hidden(t)) return null;
    var s = stage.getBoundingClientRect(), r = t.getBoundingClientRect(), k = s.width / stage.offsetWidth || 1;
    var w = r.width;
    if (fill) w = stage.querySelector(fill).getBoundingClientRect().width;
    else if (max > 0) w = r.width * Math.max(0, Math.min(1, value / max));
    if (w < 8 || r.width < 8) return null;
    return { x: (r.left - s.left) / k, y: (r.top - s.top) / k, w: Math.round(w / k), h: Math.max(4, Math.round(r.height / k)) };
  }
  function barEffects(live) {
    var now = Date.now();
    Object.keys(hurt).forEach(function (k) {
      var hit = hurt[k], box = now < hit.until && set.style === 1 && set.bars !== "off" ? BARS[k]() : null;
      if (!box) { if (hit.fx) hit.fx.el.remove(); delete hurt[k]; return; }
      var key = [hit.look, box.w, box.h].join("|");
      if (hit.key !== key) {
        if (hit.fx) hit.fx.el.remove();
        hit.key = key;
        hit.fx = window.ScintillaFx.make({ fx: hit.look, bar: [box.w, box.h], w: box.w + PAD * 2, h: box.h + ABOVE + BELOW, x: PAD, y: ABOVE, seed: 5 + k.length * 13 });
        stage.appendChild(hit.fx.el);
      }
      hit.fx.el.style.cssText = "position:absolute;left:" + (box.x - PAD) + "px;top:" + (box.y - ABOVE) + "px;width:" + (box.w + PAD * 2) + "px;height:" + (box.h + ABOVE + BELOW) + "px;max-width:none;pointer-events:none;z-index:4";
      live.push(hit.fx);
    });
  }
  function sync() {
    var live = [], name = nameEffect();
    if (name) live.push(name);
    barEffects(live);
    return live;
  }
  function frame() {
    var live = sync();
    live.forEach(function (f) { f.step(); });
    if (!live.length) { clearInterval(timer); timer = 0; }
  }
  function wake() { if (sync().length && !timer) timer = setInterval(frame, 55); }
  function react(bar, look) {
    if (set.style !== 1 || set.bars === "off" || !look) return;
    var was = hurt[bar];
    if (was && was.look === look) { was.until = Date.now() + HOLD; return; }
    if (was && was.fx) was.fx.el.remove();
    hurt[bar] = { look: look, until: Date.now() + HOLD };
  }
  function clear() {
    Object.keys(hurt).forEach(function (k) { if (hurt[k].fx) hurt[k].fx.el.remove(); });
    hurt = {}; last = {}; seen = null; made = null;
  }
  window.hudUpdate = function (json) {
    var m;
    try { m = JSON.parse(json); } catch (e) { return draw.apply(this, arguments); }
    var fresh = m.snapshot || m.reset;
    if (fresh) clear();
    var out = draw.apply(this, arguments);
    if (m.settings) {
      if (m.settings.fx) set = m.settings.fx;
      if (m.settings.calmDelay) calm = m.settings.calmDelay;
    }
    var icon = document.getElementById("wIcon"), name = document.getElementById("wName");
    if (m.weapon !== undefined) armed = m.weapon;
    if (icon && (m.weapon !== undefined || m.settings)) {
      var picture = armed && window.ScintillaIcon ? window.ScintillaIcon({ n: armed }) : "";
      icon.innerHTML = picture;
      if (picture) icon.removeAttribute("hidden"); else icon.setAttribute("hidden", "");
    }
    if (!fresh) {
      if (m.struck) m.struck.forEach(function (s) { react(s.bar, s.fx); });
      if (m.radsGain > 0 || (last.rads !== undefined && m.rads > last.rads)) react("hp", "radiation");
      /* a stimpak or food, not the slow trickle of rest */
      if (m.hp !== undefined && last.hp !== undefined && m.hp - last.hp >= Math.max(8, (last.hpMax || 100) * 0.05)) react("hp", "heal");
      if (m.xpGain > 0) react("xp", "sun");
      if (m.hit) react("enemy", lookFor(document.getElementById("wName").textContent));
    }
    ["hp", "hpMax", "ap", "apMax", "rads"].forEach(function (k) { if (m[k] !== undefined) last[k] = m[k]; });
    wake();
    return out;
  };
  if (document.fonts && document.fonts.ready) document.fonts.ready.then(function () { made = null; wake(); });
})();
