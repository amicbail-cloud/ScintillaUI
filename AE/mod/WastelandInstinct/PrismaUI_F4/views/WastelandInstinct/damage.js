/* Floating damage numbers. ScintillaUI and Wasteland Instinct carry the same file; a test keeps the two copies the same.
   A number rises from where the shot landed, one for each hit, with the weapon's effect behind it. */
(function () {
  var LIFE = 1500, MOST = 24, MOST_EFFECTS = 6;
  // Past the most effects at once (a flamer or a minigun), a number keeps its effect's colour without the animation.
  var TINT = { fire: "#ffb43a", frost: "#9fd8ff", shock: "#b9b2ff", poison: "#a6e04a", bleed: "#ff7a7a",
    plasma: "#8dff74", radiation: "#e4f55a", laser: "#ff8a7a", blast: "#ffa95a", sun: "#ffd666" };
  var layer = null, live = [], timer = 0, seed = 3;

  function outlined(text, px, colour, w, h) {
    var at = '<text x="' + w / 2 + '" y="' + h * .84 + '" text-anchor="middle" font-family="Segoe UI, sans-serif" '
      + 'font-weight="700" font-size="' + px + '" ';
    return '<svg width="' + w + '" height="' + h + '" style="position:absolute;left:0;top:0;overflow:visible">'
      + at + 'fill="#10141a" stroke="#10141a" stroke-width="' + Math.max(2, px * .14).toFixed(1)
      + '" stroke-linejoin="round">' + text + '</text>' + at + 'fill="' + colour + '">' + text + '</text></svg>';
  }

  function make(text, look, px) {
    var w = Math.ceil(px * .62 * text.length) + 4, h = Math.ceil(px * 1.1), k = px / 32;
    var node = document.createElement("div"), painter = null;
    node.style.cssText = "position:absolute;width:" + w + "px;height:" + h + "px;opacity:0";
    var effects = 0;
    for (var i = 0; i < live.length; i++) if (live[i].painter) effects++;
    if (look && window.ScintillaFx && effects < MOST_EFFECTS) {
      var pad = Math.round(18 * k), above = Math.round(26 * k), below = Math.round(18 * k);
      var font = "700 " + px + 'px "Segoe UI", sans-serif';
      var measure = document.createElement("canvas").getContext("2d");
      measure.font = font;
      var wide = Math.ceil(measure.measureText(text).width);
      painter = window.ScintillaFx.make({ fx: look, text: text, font: font, gap: 0, w: wide + pad * 2,
        h: px + above + below, x: pad, y: above + px / 2 + 1, seed: seed++ });
      painter.el.style.cssText = "position:absolute;left:" + ((w - wide) / 2 - pad) + "px;top:" + ((h - px) / 2 - above)
        + "px;width:" + (wide + pad * 2) + "px;height:" + (px + above + below) + "px";
      node.appendChild(painter.el);
    }
    var face = document.createElement("div");
    face.innerHTML = outlined(text, px, !painter && look ? TINT[look] || "#fff" : "#fff", w, h);
    node.appendChild(face);
    return { node: node, painter: painter, w: w, h: h };
  }

  function drop(i) {
    var item = live[i];
    if (item.node.parentNode) item.node.parentNode.removeChild(item.node);
    live.splice(i, 1);
  }

  // Pops up past full size, settles, then drifts up and fades.
  function move(item, now) {
    var t = (now - item.born) / LIFE, pop = Math.min(1, t / .12);
    var size = t < .12 ? .6 + .58 * pop : t < .3 ? 1.18 - (t - .12) : 1;
    var up = 8 * (1 - pop) - 70 * item.k * (1 - (1 - t) * (1 - t));
    item.node.style.transform = "translate(" + (item.drift * t).toFixed(1) + "px," + up.toFixed(1) + "px) scale("
      + size.toFixed(3) + ")";
    item.node.style.opacity = t < .12 ? pop : t > .55 ? Math.max(0, 1 - (t - .55) / .45) : 1;
  }

  function step() {
    var now = Date.now();
    for (var i = live.length - 1; i >= 0; i--) {
      var item = live[i];
      if (now - item.born >= LIFE) { drop(i); continue; }
      move(item, now);
      if (item.painter && now - item.painted >= 55) { item.painted = now; item.painter.step(); }
    }
    if (!live.length) { clearInterval(timer); timer = 0; }
  }

  window.hudDamage = function (data) {
    var hit = typeof data === "string" ? JSON.parse(data) : data;
    if (!hit) {
      while (live.length) drop(0);
      step();
      return;
    }
    if (!layer) {
      layer = document.createElement("div");
      layer.id = "damageNumbers";
      layer.style.cssText = "position:fixed;left:0;top:0;width:100%;height:100%;overflow:hidden;pointer-events:none;z-index:60";
      document.body.appendChild(layer);
    }
    var wide = window.innerWidth || 1920, tall = window.innerHeight || 1080, unit = tall / 1080;
    var scale = (hit.s || 100) / 100, px = Math.max(8, Math.round((hit.crit ? 42 : 32) * scale * unit));
    var x = hit.x * wide, y = hit.y * tall, now = Date.now();
    // Hits landing together, as a shotgun's pellets do, fan out so each can be read.
    var together = 0;
    for (var i = 0; i < live.length; i++)
      if (now - live[i].born < 150 && Math.abs(live[i].x - x) < 120 * unit && Math.abs(live[i].y - y) < 120 * unit) together++;
    var side = together ? (together % 2 ? -1 : 1) * Math.ceil(together / 2) * 46 * Math.max(.8, scale) * unit
      : (Math.random() - .5) * 24 * unit;
    while (live.length >= MOST) drop(0);
    var made = make(String(hit.n), hit.fx || (hit.crit ? "sun" : ""), px);
    made.node.style.left = (x + side - made.w / 2) + "px";
    made.node.style.top = (y - made.h / 2 + (together ? (Math.random() - .5) * 26 * unit : 0)) + "px";
    layer.appendChild(made.node);
    live.push({ node: made.node, painter: made.painter, born: now, painted: now, x: x, y: y, k: unit,
      drift: side * .5 + (Math.random() - .5) * 24 * unit });
    move(live[live.length - 1], now);
    if (!timer) timer = setInterval(step, 33);
  };
})();
