/* Settings: one row per werk/settings key worth exposing; tapping a row
 * steps its value (cycles at the end of its range). jw.settings.set()
 * only exists for kaliber.system.* packages (js_werk.c), so this app is
 * the one place the user changes system settings on the watch itself. */
var ui = jw.ui, st = jw.settings;

/* key, i18n label, steps (values cycled through), formatter */
var LANGS = ['en', 'de'];
var ROWS = [
  { key: 'brightness', steps: [20, 40, 60, 80, 100], fmt: function (v) { return v + '%'; } },
  { key: 'screen_timeout', steps: [5, 10, 15, 30, 60], fmt: function (v) { return v + ' s'; } },
  { key: 'aod', steps: [0, 1, 2], fmt: function (v) { return [KIT.S('off'), 'Face', 'Time'][v]; } },
  { key: 'wake_on_raise', steps: [0, 1], fmt: onoff },
  { key: 'hour24', steps: [0, 1], fmt: onoff },
  { key: 'dnd', steps: [0, 1], fmt: onoff },
  { key: 'notify_wake', steps: [0, 1], fmt: onoff },
  { key: 'vibration', steps: [0, 1, 2, 3], fmt: function (v) { return v ? String(v) : KIT.S('off'); } },
  { key: 'step_goal', steps: [4000, 6000, 8000, 10000, 12000, 15000], fmt: function (v) { return String(v); } },
  { key: 'language', steps: LANGS, fmt: function (v) { return v.toUpperCase(); } }
];

function onoff(v) { return v ? KIT.S('on') : KIT.S('off'); }

function next(row) {
  var cur = st.get(row.key), i = 0;
  for (var k = 0; k < row.steps.length; k++) if (row.steps[k] === cur) i = k + 1;
  return row.steps[i % row.steps.length];
}

App({
  onInit: function () { this.top = 0; this.flash = -1; },
  onResume: function () { this.onInit(); },

  onEvent: function (ev) {
    var vis = KIT.visibleRows(false);
    if (ev.type === 'swipe') {
      if (ev.dir === 'up' && this.top + vis < ROWS.length) this.top++;
      if (ev.dir === 'down' && this.top > 0) this.top--;
      ui.invalidate();
      return;
    }
    if (ev.type !== 'tap') return;
    var id = KIT.find(ev.x, ev.y);
    if (id === null) return;
    var row = ROWS[+id];
    if (row && st.set(row.key, next(row))) { this.flash = +id; ui.invalidate(); }
  },

  onRender: function () {
    KIT.begin();
    KIT.title(KIT.S('app.settings'));
    var vis = KIT.visibleRows(false);
    for (var i = this.top; i < ROWS.length && i < this.top + vis; i++) {
      var r = ROWS[i], y = KIT.TOP + (i - this.top) * KIT.ROW;
      KIT.row(String(i), y, KIT.S('set.' + r.key), r.fmt(st.get(r.key)), i === this.flash);
    }
    /* scroll hint */
    if (this.top + vis < ROWS.length) ui.rect(KIT.W / 2 - 20, KIT.H - 8, 40, 4, KIT.C.dim);
  },

  onSuspend: function () { return {}; }
});
