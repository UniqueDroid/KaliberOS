/* Activity: today's steps against the goal (ring), hourly bars, and the
 * last 7 days. Distance and energy are estimates from the step count and
 * labeled as such - the reference board has no GPS or heart-rate sensor. */
var ui = jw.ui, hl = jw.health;

function fmt(n) {   /* 12345 -> "12,345" */
  var s = String(Math.round(n)), out = '';
  while (s.length > 3) { out = ',' + s.substring(s.length - 3) + out; s = s.substring(0, s.length - 3); }
  return s + out;
}

App({
  onInit: function () { this.page = 0; },
  onResume: function () { this.page = 0; },

  onEvent: function (ev) {
    if (ev.type === 'swipe' && (ev.dir === 'up' || ev.dir === 'down')) {
      this.page = ev.dir === 'up' ? 1 : 0;
      ui.invalidate();
    } else if (ev.type === 'tick' || ev.type === 'goal' || ev.type === 'day') {
      ui.invalidate();
    }
  },

  renderToday: function () {
    var t = hl.today(), frac = t.goal ? Math.min(1, t.steps / t.goal) : 0;
    KIT.title(KIT.S('app.activity'));
    var cx = KIT.W / 2, cy = 196, r = 112;
    ui.arc(cx, cy, r, 16, 0, 360, KIT.C.line);
    if (frac > 0) ui.arc(cx, cy, r, 16, 0, Math.max(2, Math.round(frac * 360)), KIT.C.accent);
    KIT.centered(fmt(t.steps), cy - 30, 'large');
    KIT.centered(KIT.S('act.steps'), cy + 12, 'medium', KIT.C.dim);
    KIT.centered(KIT.S('act.goal') + ' ' + fmt(t.goal), cy + 40, 'small', KIT.C.dim);

    /* hourly bars 0..23 */
    var max = 1, i;
    for (i = 0; i < 24; i++) if (t.hours[i] > max) max = t.hours[i];
    var bx = KIT.M, bw = Math.floor((KIT.W - 2 * KIT.M) / 24), by = 452, bh = 64;
    for (i = 0; i < 24; i++) {
      var h = Math.round(t.hours[i] / max * bh);
      if (h > 0) ui.rect(bx + i * bw + 1, by - h, bw - 2, h, i === jw.clock.now()[3] ? KIT.C.accent : KIT.C.fg);
    }
    ui.rect(KIT.M, by, KIT.W - 2 * KIT.M, 2, KIT.C.line);
    ui.text(KIT.M, by + 8, '0', { size: 'small', scale: 2, color: KIT.C.dim });
    ui.text(KIT.W / 2, by + 8, '12', { size: 'small', scale: 2, color: KIT.C.dim, align: 'center' });
    ui.text(KIT.W - KIT.M, by + 8, '24', { size: 'small', scale: 2, color: KIT.C.dim, align: 'right' });

    var km = (t.distance / 1000).toFixed(1) + ' km', kc = fmt(t.kcal) + ' ' + KIT.S('act.kcal');
    ui.text(KIT.M, 330, km, { size: 'medium', color: KIT.C.fg });
    ui.text(KIT.W - KIT.M, 330, kc, { size: 'medium', color: KIT.C.fg, align: 'right' });
    KIT.centered('(' + KIT.S('act.estimate') + ')', 354, 'small', KIT.C.dim);
  },

  renderWeek: function () {
    var hist = hl.history(), t = hl.today();
    KIT.title(KIT.S('act.history'));
    var days = [{ steps: t.steps, back: 0 }].concat(hist).slice(0, 7).reverse();
    var max = t.goal;
    for (var i = 0; i < days.length; i++) if (days[i].steps > max) max = days[i].steps;
    var wday = jw.clock.now()[6];
    var cw = Math.floor((KIT.W - 2 * KIT.M) / 7), base = 400, bh = 260;
    var gy = base - Math.round(t.goal / max * bh);
    ui.rect(KIT.M, gy, KIT.W - 2 * KIT.M, 2, KIT.C.dim);
    for (i = 0; i < days.length; i++) {
      var d = days[i], x = KIT.M + i * cw;
      var dn = ((wday - d.back) % 7 + 7) % 7;
      if (d.steps !== null) {
        var h = Math.max(2, Math.round(d.steps / max * bh));
        ui.rect(x + 8, base - h, cw - 16, h, d.back === 0 ? KIT.C.accent : (d.steps >= t.goal ? KIT.C.fg : KIT.C.dim));
      }
      ui.text(x + cw / 2, base + 14, KIT.S('day.' + dn).substring(0, 2), { size: 'medium', color: KIT.C.dim, align: 'center' });
    }
  },

  onRender: function () {
    KIT.begin();
    if (this.page) this.renderWeek(); else this.renderToday();
  },

  onSuspend: function () { return {}; }
});
