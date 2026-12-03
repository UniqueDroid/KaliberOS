/* KIT - the shared look of the system Complications (ES5, MQuickJS-safe).
 *
 * Pulled into each app by atelier via the manifest's "include" list - no
 * runtime module system, one source file per package as before.
 *
 * Follows docs/design/smartwatch-system ("Modernist - Wearable"): black/
 * white plus ONE red accent (#ec3013) for the single focus element of a
 * screen, no corner radius, 2 px hairlines, 24 px side margin, 66 px list
 * rows, 70 px action bar. Dark on color panels (AMOLED: black pixels are
 * off), light on e-ink.
 *
 * Rendering runs once per display stripe, so everything here is
 * stateless per call: begin() resets the hit list, the drawing code
 * re-registers it, and after the last stripe it is complete.
 */
var KIT = (function () {
  var ui = jw.ui;
  var W = ui.width(), H = ui.height();
  var C = ui.isColor()
    ? { bg: 0x000000, fg: 0xFFFFFF, dim: 0x9B9797, line: 0x444141, surface: 0x1A1919,
        accent: 0xEC3013, onAccent: 0xFFFFFF }
    : { bg: 0xFFFFFF, fg: 0x000000, dim: 0x000000, line: 0x000000, surface: 0xFFFFFF,
        accent: 0x000000, onAccent: 0xFFFFFF };
  var M = 24, ROW = 66, BAR = 70, TOP = 74;
  var hits = [];

  function S(key) { return jw.i18n.sys(key); }

  function begin() { hits = []; ui.fill(C.bg); }

  function hit(id, x, y, w, h) { hits.push([id, x, y, w, h]); }

  function find(x, y) {
    for (var i = hits.length - 1; i >= 0; i--) {
      var h = hits[i];
      if (x >= h[1] && x < h[1] + h[3] && y >= h[2] && y < h[2] + h[4]) return h[0];
    }
    return null;
  }

  function pad2(n) { return (n < 10 ? '0' : '') + n; }

  function clock() {
    var t = jw.clock.now();
    var h = t[3];
    if (!jw.i18n.hour24()) { h = h % 12; if (h === 0) h = 12; }
    return pad2(h) + ':' + pad2(t[4]);
  }

  /* Screen title + hairline, with the time on the right (every system
   * screen shows the time - it's a watch). */
  function title(text) {
    ui.text(M, 30, fit(text, W - 2 * M - 96), { size: 'medium', color: C.fg });
    ui.text(W - M, 30, clock(), { size: 'medium', color: C.dim, align: 'right' });
    ui.rect(M, 58, W - 2 * M, 2, C.line);
  }

  /* Full-bleed list row: label left, value right, hairline below.
   * focus = the one accent-filled element of the screen. */
  function row(id, y, label, value, focus) {
    if (focus) ui.rect(0, y, W, ROW - 2, C.accent);
    var fg = focus ? C.onAccent : C.fg;
    ui.text(M, y + 25, label, { size: 'medium', color: fg });
    if (value !== undefined && value !== null && value !== '')
      ui.text(W - M, y + 25, String(value), { size: 'medium', color: focus ? C.onAccent : C.dim, align: 'right' });
    ui.rect(0, y + ROW - 2, W, 2, C.line);
    if (id !== null) hit(id, 0, y, W, ROW);
  }

  /* Bottom action bar, one or two actions; the first is the primary
   * (accent), the second plain. */
  function bar(a, b) {
    var y = H - BAR;
    ui.rect(0, y, W, 2, C.line);
    var w = b ? Math.floor(W / 2) : W;
    ui.rect(0, y + 2, w, BAR - 2, C.accent);
    ui.text(w / 2, y + 28, a.label, { size: 'medium', color: C.onAccent, align: 'center' });
    hit(a.id, 0, y, w, BAR);
    if (b) {
      ui.rect(w, y + 2, 2, BAR - 2, C.line);
      ui.text(w + (W - w) / 2, y + 28, b.label, { size: 'medium', color: C.fg, align: 'center' });
      hit(b.id, w, y, W - w, BAR);
    }
  }

  /* Small square button (+/-), outline only. */
  function button(id, x, y, w, h, label) {
    ui.rect(x, y, w, h, C.fg, false);
    ui.rect(x + 1, y + 1, w - 2, h - 2, C.fg, false);
    ui.text(x + w / 2, y + h / 2 - 16, label, { size: 'large', color: C.fg, align: 'center' });
    hit(id, x, y, w, h);
  }

  /* Big digits (0-9 and ':' only - the digits font has nothing else),
   * centered; falls back to the large font for anything else. */
  function big(text, y, color) {
    var digitsOnly = text.length > 0;   /* no regex: MQuickJS baseline */
    for (var i = 0; i < text.length; i++) {
      var c = text.charAt(i);
      if ((c < '0' || c > '9') && c !== ':') { digitsOnly = false; break; }
    }
    ui.text(W / 2, y, text, { size: digitsOnly ? 'digits' : 'large', color: color || C.fg, align: 'center' });
  }

  function centered(text, y, size, color) {
    ui.text(W / 2, y, text, { size: size || 'medium', color: color || C.fg, align: 'center' });
  }

  /* Vertical scroll helper for lists: rows that fit between the title
   * and the action bar (or the bottom edge). */
  function visibleRows(hasBar) { return Math.floor((H - TOP - (hasBar ? BAR : 0)) / ROW); }

  /* Truncate to what fits in `px` at the medium font. */
  function fit(text, px) {
    var max = Math.floor(px / 16);
    return text.length > max ? text.substring(0, max - 1) + '.' : text;
  }

  return { W: W, H: H, C: C, M: M, ROW: ROW, BAR: BAR, TOP: TOP, S: S, begin: begin,
           hit: hit, find: find, pad2: pad2, clock: clock, title: title, row: row,
           bar: bar, button: button, big: big, centered: centered,
           visibleRows: visibleRows, fit: fit };
})();
