/* Stopwatch - werk/chrono keeps the time, this only draws it. Laps are
 * splits (time since the previous lap), newest first. */
var ui = jw.ui, ch = jw.chrono;

function splitTime(ms) {
  var s = Math.floor(ms / 1000);
  return { mmss: KIT.pad2(Math.floor(s / 60) % 100) + ':' + KIT.pad2(s % 60),
           cc: '.' + KIT.pad2(Math.floor(ms % 1000 / 10)) };
}

App({
  onInit: function () { this.tick = 0; this.sync(); },
  onResume: function () { this.tick = 0; this.sync(); },

  /* Redraw ten times a second while running, not at all while stopped. */
  sync: function () {
    var self = this;
    if (ch.swRunning() && !this.tick) this.tick = setInterval(function () { ui.invalidate(); }, 100);
    if (!ch.swRunning() && this.tick) { clearInterval(this.tick); this.tick = 0; }
    ui.invalidate();
  },

  onEvent: function (ev) {
    if (ev.type !== 'tap') return;
    var id = KIT.find(ev.x, ev.y);
    if (id === 'start') ch.swStart();
    else if (id === 'stop') ch.swStop();
    else if (id === 'lap') ch.swLap();
    else if (id === 'reset') ch.swReset();
    else return;
    this.sync();
  },

  onRender: function () {
    KIT.begin();
    KIT.title(KIT.S('app.stopwatch'));
    var ms = ch.swElapsed(), t = splitTime(ms), running = ch.swRunning();
    KIT.big(t.mmss, 96, running ? KIT.C.fg : KIT.C.dim);
    KIT.centered(t.cc, 200, 'large', running ? KIT.C.fg : KIT.C.dim);

    var laps = ch.swLaps();
    var y = 252;
    for (var i = laps.length - 1, shown = 0; i >= 0 && shown < 3; i--, shown++) {
      var l = splitTime(laps[i]);
      ui.text(KIT.M, y, KIT.S('lap') + ' ' + (i + 1), { size: 'medium', color: KIT.C.dim });
      ui.text(KIT.W - KIT.M, y, l.mmss + l.cc, { size: 'medium', color: KIT.C.fg, align: 'right' });
      ui.rect(KIT.M, y + 30, KIT.W - 2 * KIT.M, 2, KIT.C.line);
      y += 44;
    }

    if (running) KIT.bar({ id: 'stop', label: KIT.S('stop') }, { id: 'lap', label: KIT.S('lap') });
    else if (ms > 0) KIT.bar({ id: 'start', label: KIT.S('resume') }, { id: 'reset', label: KIT.S('reset') });
    else KIT.bar({ id: 'start', label: KIT.S('start') });
  },

  onSuspend: function () { if (this.tick) clearInterval(this.tick); this.tick = 0; return {}; }
});
