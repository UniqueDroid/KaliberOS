/* Countdown timer. Presets start a werk/chrono countdown; the countdown
 * keeps running in Werk when this app closes, and werk_tick() reports it
 * finishing as a {"type":"timer"} event (to this app if it's open, as a
 * system overlay otherwise - launcher's job, wave B). */
var ui = jw.ui, ch = jw.chrono;
var PRESETS = [1, 3, 5, 10, 15, 30];   /* minutes */

function current() {
  var t = ch.timers();
  for (var i = 0; i < t.length; i++) if (t[i].state !== 'done') return t[i];
  return t.length ? t[0] : null;
}

function mmss(ms) {
  var s = Math.ceil(ms / 1000);
  if (s >= 3600) return Math.floor(s / 3600) + ':' + KIT.pad2(Math.floor(s / 60) % 60);
  return KIT.pad2(Math.floor(s / 60)) + ':' + KIT.pad2(s % 60);
}

App({
  onInit: function () { this.tick = 0; this.ringing = false; this.sync(); },
  onResume: function () { this.onInit(); },

  sync: function () {
    var t = current(), running = t && t.state === 'running';
    if (running && !this.tick) this.tick = setInterval(function () { ui.invalidate(); }, 250);
    if (!running && this.tick) { clearInterval(this.tick); this.tick = 0; }
    ui.invalidate();
  },

  buzz: function () {
    if (!jw.device) return;
    var v = jw.device.Vibrator();
    v.start();
    setTimeout(function () { v.stop(); }, 600);
  },

  onEvent: function (ev) {
    if (ev.type === 'timer') { this.ringing = true; this.buzz(); this.sync(); return; }
    if (ev.type !== 'tap') return;
    var id = KIT.find(ev.x, ev.y), t = current();
    if (id === null) return;
    if (id === 'ok') { this.ringing = false; if (t) ch.timerCancel(t.id); }
    else if (id.indexOf('preset:') === 0) ch.timerStart(PRESETS[+id.substring(7)] * 60000);
    else if (id === 'pause' && t) ch.timerPause(t.id);
    else if (id === 'resume' && t) ch.timerResume(t.id);
    else if (id === 'cancel' && t) ch.timerCancel(t.id);
    this.sync();
  },

  onRender: function () {
    KIT.begin();
    KIT.title(KIT.S('app.timer'));
    var t = current();

    if (this.ringing || (t && t.state === 'done')) {
      KIT.big('00:00', 120, KIT.C.accent);
      KIT.centered(KIT.S('timer.done'), 250, 'medium');
      KIT.bar({ id: 'ok', label: KIT.S('dismiss') });
      return;
    }

    if (!t) {   /* preset grid, 2 columns x 3 rows */
      var cw = (KIT.W - 2 * KIT.M - 12) / 2, chh = 96;
      for (var i = 0; i < PRESETS.length; i++) {
        var x = KIT.M + (i % 2) * (cw + 12), y = 84 + Math.floor(i / 2) * (chh + 12);
        ui.rect(x, y, cw, chh, KIT.C.surface);
        ui.rect(x, y, cw, 2, KIT.C.line);
        KIT.hit('preset:' + i, x, y, cw, chh);
        ui.text(x + cw / 2, y + 26, String(PRESETS[i]), { size: 'large', color: KIT.C.fg, align: 'center' });
        ui.text(x + cw / 2, y + 66, 'min', { size: 'medium', color: KIT.C.dim, align: 'center' });
      }
      return;
    }

    /* running / paused: progress ring + remaining */
    var cx = KIT.W / 2, cy = 254, r = 174;
    var frac = t.duration ? t.remaining / t.duration : 0;
    ui.arc(cx, cy, r, 8, 0, 360, KIT.C.line);
    if (frac > 0) ui.arc(cx, cy, r, 8, 360 - Math.round(frac * 360), 360, KIT.C.accent);
    KIT.big(mmss(t.remaining), cy - 48, t.state === 'paused' ? KIT.C.dim : KIT.C.fg);
    if (t.state === 'running') KIT.bar({ id: 'pause', label: KIT.S('pause') }, { id: 'cancel', label: KIT.S('cancel') });
    else KIT.bar({ id: 'resume', label: KIT.S('resume') }, { id: 'cancel', label: KIT.S('cancel') });
  },

  onSuspend: function () { if (this.tick) clearInterval(this.tick); this.tick = 0; return {}; }
});
