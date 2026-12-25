/* EmberUI's placement: each movable part sits in one of eight zones and stacks in the player's order (1 is highest).
   With every part at its starting place the HUD is left exactly as it was. */
(function () {
  if (!window.hudUpdate) return;
  var draw = window.hudUpdate, stage = document.getElementById("stage");
  /* zones: top left, top centre, top right, left centre, right centre, bottom left, bottom centre, bottom right */
  var START = { compass: [1, 1], enemy: [1, 2], banner: [1, 3], notifications: [2, 1], tracker: [2, 2],
    location: [5, 1], level: [5, 2], bars: [5, 4], limbs: [7, 1], equipment: [7, 2] };
  var PART = { compass: "#compass", enemy: "#target", banner: "#lvlup, #quest", notifications: "#feed", tracker: "#rcol",
    location: "#vitals .loc", level: "#xp", bars: "#cores", limbs: "#limbBox", equipment: "#kit" };
  var zones = null, home = [];
  function restore() {
    for (var i = home.length - 1; i >= 0; i--) {
      var h = home[i];
      h.el.classList.remove("zoned");
      h.el.style.order = "";
      h.parent.insertBefore(h.el, h.next);
    }
    home = [];
    if (zones) zones.forEach(function (z) { z.remove(); });
    zones = null;
  }
  function place(chosen) {
    restore();
    var moved = Object.keys(START).some(function (k) {
      var p = chosen[k];
      return p && (p[0] !== START[k][0] || p[1] !== START[k][1]);
    });
    if (!moved) return;
    zones = ["T L", "T C", "T R", "M L", "M R", "B L", "B C", "B R"].map(function (c) {
      var z = document.createElement("div");
      z.className = "zone " + c;
      stage.appendChild(z);
      return z;
    });
    Object.keys(PART).forEach(function (k) {
      var p = chosen[k] || START[k];
      Array.prototype.forEach.call(stage.querySelectorAll(PART[k]), function (el) {
        /* keep the wrapper that hides a part in menus and aiming */
        var node = el.parentElement && el.parentElement.classList.contains("cg") ? el.parentElement : el;
        home.push({ el: node, parent: node.parentNode, next: node.nextSibling });
        node.classList.add("zoned");
        node.style.order = p[1];
        zones[Math.max(0, Math.min(7, p[0]))].appendChild(node);
      });
    });
  }
  window.hudUpdate = function (json) {
    var out = draw.apply(this, arguments), m;
    try { m = JSON.parse(json); } catch (e) { return out; }
    var s = m.settings;
    if (s) {
      if (s.layout) place(s.layout);
      if (s.enemyLevel !== undefined) stage.classList.toggle("no-enemy-level", !s.enemyLevel);
    }
    return out;
  };
})();
