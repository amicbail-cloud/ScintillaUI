// One reticle per weapon type. Every mark starts at radius g and grows outwards, so the clear area
// inside the reticle is the spread: a bullet can land anywhere in it.
(function() {
  function arc(r, from, to) {
    var p = function(d) {
      var a = d * Math.PI / 180;
      return (r * Math.cos(a)).toFixed(1) + " " + (r * Math.sin(a)).toFixed(1);
    };
    return "M" + p(from) + "A" + r + " " + r + " 0 " + (to - from > 180 ? 1 : 0) + " 1 " + p(to);
  }
  // Angles are screen degrees: 0 right, 90 down, 180 left, 270 up.
  function tick(deg, r, len) {
    var a = deg * Math.PI / 180, c = Math.cos(a), s = Math.sin(a);
    return "M" + (c * r).toFixed(1) + " " + (s * r).toFixed(1) + "L" + (c * (r + len)).toFixed(1) + " " + (s * (r + len)).toFixed(1);
  }
  function ticks(degrees, r, len) {
    return degrees.map(function(d) { return tick(d, r, len); }).join("");
  }
  var SHAPES = {
    pistol: function(g) { return ticks([0, 90, 180], g, 8); },
    rifle: function(g) { return ticks([0, 90, 180, 270], g, 11); },
    automatic: function(g) {
      return arc(g, 25, 65) + arc(g, 115, 155) + arc(g, 205, 245) + arc(g, 295, 335) + ticks([0, 90, 180, 270], g, 7);
    },
    marksman: function(g) { return arc(g, 0, 180) + arc(g, 180, 360) + ticks([0, 90, 180, 270], g, 16); },
    shotgun: function(g) { return arc(g, -50, 50) + arc(g, 130, 230); },
    heavy: function(g) {
      var k = +(g * .7071).toFixed(1), l = 9;
      return [[-1, -1], [1, -1], [-1, 1], [1, 1]].map(function(s) {
        var x = s[0] * (k + 3), y = s[1] * (k + 3);
        return "M" + (x - s[0] * l) + " " + y + "H" + x + "V" + (y - s[1] * l);
      }).join("");
    },
    launcher: function(g) {
      return arc(g, 200, 340) + arc(g, 20, 160) + "M-7 " + (g + 9) + "H7M-5 " + (g + 16) + "H5M-3 " + (g + 23) + "H3";
    },
    // No spread to show: the centre dot is enough.
    melee: function() { return ""; },
    thrown: function() { return ""; }
  };
  window.ScintillaReticle = {
    types: Object.keys(SHAPES),
    path: function(type, g) { return SHAPES[type] ? SHAPES[type](g) : null; }
  };
})();
