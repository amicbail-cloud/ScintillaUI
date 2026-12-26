/* Options ported from EmberUI. Wraps hudUpdate and only adjusts the page; every option is inert until its setting arrives. */
(function () {
  "use strict";
  var stage = document.getElementById("stage"), base = window.hudUpdate;
  if (!stage || !base) return;
  var $ = function (id) { return document.getElementById(id); };
  var set = {
    dialogueSide: "right", dialogueName: true, subtitlePlace: 0, talkSubtitlePlace: 0, font: "standard",
    favouritesView: "wheel", favouritesDetail: false
  };
  var favourites = null;

  function esc(s) {
    return String(s).replace(/[&<>"]/g, function (c) { return { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]; });
  }

  /* What something does, judged from its name, ammo and legendary effects (English names only). */
  var ELEMENTS = [
    ["cryo", /cryo|freez|frost/i], ["fire", /incendiary|flamer|flaming|inferno|molotov|ignit|burning/i],
    ["radiation", /radiation|irradiat|gamma/i], ["poison", /poison|toxic|venom|acid|syringer/i],
    ["plasma", /plasma/i], ["energy", /laser|tesla|electri|shock|pulse|gauss|fusion cell/i]
  ];
  function element(text) {
    for (var i = 0; i < ELEMENTS.length; i++) if (ELEMENTS[i][1].test(text)) return ELEMENTS[i][0];
    return "";
  }
  var COLOUR = { cryo: "#8fd4ff", fire: "#ff8a3d", radiation: "#b8e04a", poison: "#5fc878", plasma: "#7dffb0", energy: "#b0a8ff" };

  function slotText(s) {
    var mods = (s.m || []).map(function (m) { return m[1]; }).join(" ");
    return [s.n, s.d, mods].join(" ");
  }

  /* ---- favourites ---- */
  var listEl = document.createElement("div");
  listEl.className = "favx-list";
  var favIn = document.querySelector("#fav .fav-in");
  if (favIn) favIn.appendChild(listEl);

  var ORDER = ["rifle", "pistol", "shotgun", "heavy", "melee", "grenade", "mine", "aid", "apparel", "other"];
  function drawFavourites() {
    var svg = $("favSvg");
    if (!svg) return;
    var old = svg.querySelector("#favxMid");
    if (old) old.parentNode.removeChild(old);
    var listing = set.favouritesView === "list";
    $("fav").classList.toggle("favx-aslist", listing);
    listEl.textContent = "";
    if (!favourites) return;
    var slots = favourites.slots || [];
    var sel = slots.filter(function (s) { return s.k === favourites.selected; })[0];
    if (listing) {
      var rank = function (s) { var i = ORDER.indexOf(s.g); return i < 0 ? ORDER.length - 1 : i; };
      var rows = slots.slice().sort(function (a, b) { return rank(a) - rank(b) || a.k - b.k; });
      var group = "";
      listEl.innerHTML = rows.map(function (s) {
        var head = s.g !== group ? "<h4>" + esc(group = s.g) + "</h4>" : "";
        var el = set.favouritesDetail ? element(slotText(s)) : "";
        return head + '<div class="favx-row' + (s === sel ? " sel" : "") + '"><em>' + (s.k + 1) + "</em><span" +
          (el ? ' style="color:' + COLOUR[el] + '"' : "") + ">" + esc(s.n) + (s.eq ? " ◆" : "") + "</span><b>" + esc(s.c || "") + "</b></div>";
      }).join("");
      return;
    }
    if (!set.favouritesDetail || !sel) return;
    var stat = (sel.s || []).filter(function (r) { return r[0] === "DAMAGE" || r[0] === "ARMOUR"; })[0];
    var legendary = (sel.m || []).filter(function (m) { return m[0] === "LEGENDARY"; })[0];
    var el = element(slotText(sel));
    var fit = function (text, max) { return text.length > max ? text.slice(0, max - 1) + "…" : text; };
    var line = function (y, size, fill, text) {
      return '<text x="640" y="' + y + '" text-anchor="middle" font-size="' + size + '" fill="' + fill + '">' + esc(text) + "</text>";
    };
    var html = '<circle cx="640" cy="380" r="94" fill="#090908"/>' +
      line(322, 12, "#9b968a", sel.eq ? "EQUIPPED" : "SELECTED") + line(345, 17, "#f0e9d8", fit(sel.n, 22)) +
      (stat ? line(392, 42, el ? COLOUR[el] : "#f0b04a", stat[1]) + line(408, 11, "#9b968a", stat[0]) : line(390, 16, "#d8d2c2", fit(sel.d || "", 24))) +
      (sel.c ? line(430, 17, "#f0b04a", sel.c + " " + (sel.cl || "")) : "") +
      (legendary ? line(449, 12, "#e3c23c", fit("★ " + legendary[1], 24)) : "");
    if (el) {
      html += '<circle class="favx-ring ' + el + '" cx="640" cy="380" r="98" fill="none" stroke="' + COLOUR[el] + '" stroke-width="5"/>' +
        '<circle class="favx-sparks ' + el + '" cx="640" cy="380" r="98" fill="none" stroke="#fff" stroke-width="2"/>';
    }
    var g = document.createElementNS("http://www.w3.org/2000/svg", "g");
    g.id = "favxMid";
    g.innerHTML = html;
    svg.appendChild(g);
  }

  /* ---- dialogue and subtitles ---- */
  /* 0 leaves the built-in place; 1-8 run top left to bottom right; 9 is above the speaker. */
  var PLACES = [null, [0, 0], [1, 0], [2, 0], [0, 1], [2, 1], [0, 2], [1, 2], [2, 2]];
  function place(node, choice, at, width) {
    if (!node) return;
    ["left", "right", "top", "bottom", "width", "transform", "textAlign"].forEach(function (k) { node.style[k] = ""; });
    if (choice === 9 && at) {
      var x = Math.max(width / 2, Math.min(1920 - width / 2, at[0] * 1920));
      var y = Math.max(160, Math.min(1000, at[1] * 1080));
      Object.assign(node.style, { left: x + "px", top: y + "px", right: "auto", bottom: "auto", width: width + "px", transform: "translate(-50%,-100%)", textAlign: "center" });
      return;
    }
    var p = PLACES[choice];
    if (!p) return;
    var s = node.style;
    s.width = width + "px";
    s.right = "auto";
    s.bottom = "auto";
    s.left = p[0] === 0 ? "48px" : p[0] === 1 ? (1920 - width) / 2 + "px" : 1872 - width + "px";
    s.textAlign = p[0] === 0 ? "left" : p[0] === 1 ? "center" : "right";
    if (p[1] === 0) s.top = "130px";
    else if (p[1] === 1) { s.top = "540px"; s.transform = "translateY(-50%)"; }
    else { s.top = "auto"; s.bottom = "150px"; }
  }

  var speakerAt = null;
  function drawDialogue() {
    stage.classList.toggle("dlg-left", set.dialogueSide === "left");
    stage.classList.toggle("no-speaker", !set.dialogueName);
    stage.setAttribute("data-font", set.font);
    place($("dlgLine"), set.talkSubtitlePlace, speakerAt, 760);
    place($("subs"), set.subtitlePlace === 9 ? 0 : set.subtitlePlace, null, 760);
  }

  window.hudUpdate = function (data) {
    base(data);
    try {
      var d = typeof data === "string" ? JSON.parse(data) : (data || {});
      var changed = false;
      if (d.settings) {
        Object.keys(set).forEach(function (k) { if (d.settings[k] !== undefined) { set[k] = d.settings[k]; changed = true; } });
      }
      if (d.favourites !== undefined) favourites = d.favourites;
      if (d.favourites !== undefined || changed) drawFavourites();
      if (d.dialogue !== undefined) speakerAt = (d.dialogue && d.dialogue.lineAt) || null;
      if (d.dialogue !== undefined || d.subtitle !== undefined || changed) drawDialogue();
    } catch (e) {
      console.error("hudUpdate", e);
    }
  };
})();
