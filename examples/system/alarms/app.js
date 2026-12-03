/* Alarms: list, edit, ring. werk/alarm owns the alarms and decides when
 * they ring; this app is only their face. */
var ui = jw.ui, al = jw.alarm;

function daysText(m) {
  if (m === 0) return KIT.S('alarm.once');
  if (m === al.DAILY) return KIT.S('alarm.daily');
  if (m === al.WEEKDAYS) return KIT.S('day.0') + '-' + KIT.S('day.4');
  if (m === al.WEEKEND) return KIT.S('day.5') + '+' + KIT.S('day.6');
  var s = '';
  for (var d = 0; d < 7; d++) if (m & (1 << d)) s += (s ? ' ' : '') + KIT.S('day.' + d).substring(0, 2);
  return s;
}

function hm(h, m) { return KIT.pad2(h) + ':' + KIT.pad2(m); }

App({
  onInit: function () { this.view = 'list'; this.top = 0; this.edit = null; this.ring = -1; },
  onResume: function () { this.onInit(); },

  buzz: function () {
    if (!jw.device) return;
    var v = jw.device.Vibrator();
    v.start();
    setTimeout(function () { v.stop(); }, 1500);
  },

  openEdit: function (a) {
    this.edit = a ? { id: a.id, hour: a.hour, minute: a.minute, days: a.days, label: a.label }
                  : { id: -1, hour: 7, minute: 0, days: al.WEEKDAYS, label: '' };
    this.view = 'edit';
  },

  onEvent: function (ev) {
    if (ev.type === 'alarm') { this.ring = ev.id; this.view = 'ring'; this.buzz(); ui.invalidate(); return; }
    if (ev.type === 'swipe' && this.view === 'list') {
      var n = al.list().length, vis = KIT.visibleRows(true);
      if (ev.dir === 'up' && this.top + vis < n) this.top++;
      if (ev.dir === 'down' && this.top > 0) this.top--;
      ui.invalidate();
      return;
    }
    if (ev.type !== 'tap') return;
    var id = KIT.find(ev.x, ev.y);
    if (id === null) return;
    var e = this.edit;

    if (this.view === 'ring') {
      if (id === 'snooze') al.snooze(this.ring, 0); else al.dismiss(this.ring);
      this.view = 'list';
    } else if (this.view === 'list') {
      if (id === 'add') this.openEdit(null);
      else if (id.indexOf('toggle:') === 0) { var t = al.get(+id.substring(7)); al.enable(t.id, !t.enabled); }
      else if (id.indexOf('row:') === 0) this.openEdit(al.get(+id.substring(4)));
    } else if (this.view === 'edit') {
      if (id === 'h+') e.hour = (e.hour + 1) % 24;
      else if (id === 'h-') e.hour = (e.hour + 23) % 24;
      else if (id === 'm+') e.minute = (e.minute + 5) % 60;
      else if (id === 'm-') e.minute = (e.minute + 55) % 60;
      else if (id.indexOf('day:') === 0) e.days ^= 1 << +id.substring(4);
      else if (id === 'save') {
        if (e.id < 0) al.add(e.hour, e.minute, e.days, e.label);
        else al.update(e.id, e.hour, e.minute, e.days, e.label);
        this.view = 'list';
      } else if (id === 'delete') {
        if (e.id >= 0) al.remove(e.id);
        this.view = 'list';
      }
    }
    ui.invalidate();
  },

  renderList: function () {
    KIT.title(KIT.S('app.alarms'));
    var list = al.list(), vis = KIT.visibleRows(true);
    if (!list.length) KIT.centered(KIT.S('alarm.none'), 200, 'medium', KIT.C.dim);
    for (var i = this.top; i < list.length && i < this.top + vis; i++) {
      var a = list[i], y = KIT.TOP + (i - this.top) * KIT.ROW;
      var fg = a.enabled ? KIT.C.fg : KIT.C.dim;
      ui.text(KIT.M, y + 14, hm(a.hour, a.minute), { size: 'large', color: fg });
      ui.text(KIT.M + 180, y + 25, KIT.fit(daysText(a.days), 120), { size: 'medium', color: KIT.C.dim });
      /* switch: outline when off, filled when on */
      var sx = KIT.W - KIT.M - 56, sy = y + 18;
      ui.rect(sx, sy, 56, 28, a.enabled ? KIT.C.fg : KIT.C.dim, a.enabled);
      ui.rect(a.enabled ? sx + 30 : sx + 4, sy + 4, 22, 20, a.enabled ? KIT.C.bg : KIT.C.dim);
      ui.rect(0, y + KIT.ROW - 2, KIT.W, 2, KIT.C.line);
      KIT.hit('row:' + a.id, 0, y, sx - 8, KIT.ROW);
      KIT.hit('toggle:' + a.id, sx - 8, y, KIT.W - sx + 8, KIT.ROW);
    }
    if (list.length < al.MAX) KIT.bar({ id: 'add', label: '+ ' + KIT.S('add') });
  },

  renderEdit: function () {
    var e = this.edit;
    KIT.title(KIT.S('app.alarms'));
    KIT.big(hm(e.hour, e.minute), 120);
    /* +/- above and below hours (left half) and minutes (right half) */
    var bw = 72, bh = 40, lx = KIT.W / 2 - 128 - bw / 2 + 64, rx = KIT.W / 2 + 64 - bw / 2 + 64;
    KIT.button('h+', lx, 72, bw, bh, '+');
    KIT.button('h-', lx, 222, bw, bh, '-');
    KIT.button('m+', rx, 72, bw, bh, '+');
    KIT.button('m-', rx, 222, bw, bh, '-');
    /* day toggles */
    var dw = Math.floor((KIT.W - 2 * KIT.M) / 7);
    for (var d = 0; d < 7; d++) {
      var x = KIT.M + d * dw, on = (e.days & (1 << d)) !== 0;
      ui.rect(x + 2, 290, dw - 4, 56, on ? KIT.C.fg : KIT.C.line, on);
      ui.text(x + dw / 2, 310, KIT.S('day.' + d).substring(0, 2),
              { size: 'medium', color: on ? KIT.C.bg : KIT.C.dim, align: 'center' });
      KIT.hit('day:' + d, x, 290, dw, 56);
    }
    KIT.centered(daysText(e.days), 372, 'medium', KIT.C.dim);
    KIT.bar({ id: 'save', label: KIT.S('save') }, { id: 'delete', label: KIT.S('delete') });
  },

  renderRing: function () {
    var a = al.get(this.ring);
    KIT.title(KIT.S('alarm.ringing'));
    KIT.big(a ? hm(a.hour, a.minute) : KIT.clock(), 140, KIT.C.accent);
    if (a && a.label) KIT.centered(a.label, 270, 'large');
    KIT.bar({ id: 'dismiss', label: KIT.S('dismiss') }, { id: 'snooze', label: KIT.S('snooze') });
  },

  onRender: function () {
    KIT.begin();
    if (this.view === 'edit') this.renderEdit();
    else if (this.view === 'ring') this.renderRing();
    else this.renderList();
  },

  onSuspend: function () { return {}; }
});
