/* Weather: reads the werk/weather cache - never fetches by itself (the
 * phone bridge or net_svc pushes reports in). Shows its age honestly. */
var ui = jw.ui, wx = jw.weather;

/* Simple geometric icons per werk_weather_icon() key, drawn at (x,y)
 * center with size s. No bitmaps needed. */
function icon(key, x, y, s, color) {
  var c = color || KIT.C.fg;
  if (key === 'sun') {
    ui.circle(x, y, s * 0.45, KIT.C.accent);
  } else if (key === 'cloud' || key === 'fog' || key === 'drizzle' || key === 'rain' || key === 'snow' || key === 'storm') {
    ui.circle(x - s * 0.25, y, s * 0.28, c);
    ui.circle(x + s * 0.12, y - s * 0.1, s * 0.36, c);
    ui.rect(x - s * 0.5, y, s, s * 0.28, c);
    if (key === 'fog') { ui.rect(x - s * 0.5, y + s * 0.4, s, 4, c); ui.rect(x - s * 0.4, y + s * 0.55, s * 0.8, 4, c); }
    var drops = key === 'drizzle' ? 2 : (key === 'rain' ? 3 : 0);
    for (var i = 0; i < drops; i++) ui.rect(x - s * 0.3 + i * s * 0.3, y + s * 0.38, 4, s * 0.22, KIT.C.dim);
    if (key === 'snow') for (var j = 0; j < 3; j++) ui.circle(x - s * 0.3 + j * s * 0.3, y + s * 0.48, 4, c);
    if (key === 'storm') { ui.line(x, y + s * 0.3, x - s * 0.12, y + s * 0.55, KIT.C.accent); ui.line(x - s * 0.12, y + s * 0.55, x + s * 0.08, y + s * 0.55, KIT.C.accent); ui.line(x + s * 0.08, y + s * 0.55, x - s * 0.05, y + s * 0.8, KIT.C.accent); }
  } else {
    ui.text(x, y - 16, '?', { size: 'large', color: KIT.C.dim, align: 'center' });
  }
}

function deg(t) { return Math.round(t) + '\''; }   /* no degree glyph in the ASCII fonts */

App({
  onInit: function () {},
  onEvent: function (ev) { if (ev.type === 'tick') ui.invalidate(); },

  onRender: function () {
    KIT.begin();
    var w = wx.current();
    KIT.title(KIT.S('app.weather'));
    if (!w) { KIT.centered(KIT.S('wx.none'), 220, 'medium', KIT.C.dim); return; }

    icon(w.icon, 110, 150, 120);
    ui.text(KIT.W - KIT.M, 110, deg(w.temp), { size: 'large', scale: 2, color: KIT.C.fg, align: 'right' });
    ui.text(KIT.W - KIT.M, 186, KIT.S('wx.' + w.icon), { size: 'medium', color: KIT.C.fg, align: 'right' });
    ui.text(KIT.M, 236, KIT.fit(w.city, 220), { size: 'medium', color: KIT.C.dim });
    ui.text(KIT.W - KIT.M, 236, deg(w.lo) + ' / ' + deg(w.hi), { size: 'medium', color: KIT.C.dim, align: 'right' });
    if (w.stale) {
      var age = Math.floor((jw.clock.seconds() - w.updated) / 3600);
      ui.rect(KIT.M, 266, KIT.W - 2 * KIT.M, 28, KIT.C.accent);
      KIT.centered(KIT.S('wx.stale') + ' (' + age + 'h)', 272, 'medium', KIT.C.onAccent);
    }

    ui.rect(0, 306, KIT.W, 2, KIT.C.line);
    var wday = jw.clock.now()[6], n = Math.min(w.days.length, 5), cw = Math.floor(KIT.W / 5);
    for (var i = 0; i < n; i++) {
      var d = w.days[i], cx = i * cw + cw / 2;
      ui.text(cx, 322, KIT.S('day.' + ((wday + i) % 7)).substring(0, 2),
              { size: 'medium', color: i === 0 ? KIT.C.fg : KIT.C.dim, align: 'center' });
      icon(d.icon, cx, 384, 44);
      ui.text(cx, 430, deg(d.hi), { size: 'medium', color: KIT.C.fg, align: 'center' });
      ui.text(cx, 456, deg(d.lo), { size: 'medium', color: KIT.C.dim, align: 'center' });
    }
  },

  onSuspend: function () { return {}; }
});
