/* Notifications: the newest first; tap opens one (and marks it read),
 * swipe up/down scrolls. Reading every app's notifications is a
 * system-only capability - jw.notify.list() only exists for packages in
 * the kaliber.system.* namespace (js_werk.c). */
var ui = jw.ui, nt = jw.notify;

function ago(ts) {
  var d = jw.clock.seconds() - ts;
  if (d < 60) return 'now';
  if (d < 3600) return Math.floor(d / 60) + 'm';
  if (d < 86400) return Math.floor(d / 3600) + 'h';
  return Math.floor(d / 86400) + 'd';
}

/* Greedy word wrap for the medium font. */
function wrap(text, px) {
  var max = Math.floor(px / 16), out = [], line = '';
  var parts = text.split(' ');
  for (var i = 0; i < parts.length; i++) {
    var w = parts[i];
    while (w.length > max) { if (line) { out.push(line); line = ''; } out.push(w.substring(0, max)); w = w.substring(max); }
    if (!line) line = w;
    else if (line.length + 1 + w.length <= max) line += ' ' + w;
    else { out.push(line); line = w; }
  }
  if (line) out.push(line);
  return out;
}

App({
  onInit: function () { this.top = 0; this.open = 0; },
  onResume: function () { this.onInit(); },

  onEvent: function (ev) {
    if (ev.type === 'swipe' && !this.open) {
      var vis = KIT.visibleRows(true), n = nt.list().length;
      if (ev.dir === 'up' && this.top + vis < n) this.top++;
      if (ev.dir === 'down' && this.top > 0) this.top--;
    } else if (ev.type === 'swipe' && this.open && ev.dir === 'right') {
      this.open = 0;
    } else if (ev.type === 'tap') {
      var id = KIT.find(ev.x, ev.y);
      if (id === null) return;
      if (id === 'clear') { nt.clear(); this.top = 0; }
      else if (id === 'back') this.open = 0;
      else if (id === 'dismiss') { nt.dismiss(this.open); this.open = 0; }
      else if (id.indexOf('n:') === 0) { this.open = +id.substring(2); nt.markRead(this.open); }
    } else {
      return;
    }
    ui.invalidate();
  },

  renderList: function () {
    var list = nt.list();
    KIT.title(KIT.S('app.notifications'));
    if (nt.unread()) ui.rect(KIT.M + 4 + KIT.S('app.notifications').length * 16, 34, 10, 10, KIT.C.accent);
    if (!list.length) { KIT.centered(KIT.S('notify.empty'), 220, 'medium', KIT.C.dim); return; }
    var vis = KIT.visibleRows(true);
    for (var i = this.top; i < list.length && i < this.top + vis; i++) {
      var n = list[i], y = KIT.TOP + (i - this.top) * KIT.ROW;
      if (!n.read) ui.rect(0, y + 8, 6, KIT.ROW - 18, KIT.C.accent);
      ui.text(KIT.M, y + 8, KIT.fit(n.app, 220), { size: 'small', scale: 2, color: KIT.C.dim });
      ui.text(KIT.W - KIT.M, y + 8, ago(n.ts), { size: 'small', scale: 2, color: KIT.C.dim, align: 'right' });
      ui.text(KIT.M, y + 34, KIT.fit(n.title || n.body, KIT.W - 2 * KIT.M),
              { size: 'medium', color: n.read ? KIT.C.dim : KIT.C.fg });
      ui.rect(0, y + KIT.ROW - 2, KIT.W, 2, KIT.C.line);
      KIT.hit('n:' + n.id, 0, y, KIT.W, KIT.ROW);
    }
    KIT.bar({ id: 'clear', label: KIT.S('notify.clear_all') });
  },

  renderOne: function () {
    var all = nt.list(), n = null;
    for (var i = 0; i < all.length; i++) if (all[i].id === this.open) n = all[i];
    if (!n) { this.open = 0; this.renderList(); return; }
    KIT.title(KIT.fit(n.app, 200));
    ui.text(KIT.M, 80, KIT.fit(n.title, KIT.W - 2 * KIT.M), { size: 'large', color: KIT.C.fg });
    var lines = wrap(n.body, KIT.W - 2 * KIT.M);
    for (var j = 0; j < lines.length && j < 9; j++)
      ui.text(KIT.M, 132 + j * 28, lines[j], { size: 'medium', color: KIT.C.fg });
    KIT.bar({ id: 'dismiss', label: KIT.S('delete') }, { id: 'back', label: KIT.S('back') });
  },

  onRender: function () {
    KIT.begin();
    if (this.open) this.renderOne(); else this.renderList();
  },

  onSuspend: function () { return {}; }
});
