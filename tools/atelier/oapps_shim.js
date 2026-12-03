/* openWatchOS compatibility layer - lets an unmodified .oapps watch app
 * (hellowatch3, development/js/APP-FORMAT.md §4) run as a KaliberOS
 * Complication. Inserted by `atelier import-oapps` between the generated
 * __OAPPS meta block and the app's own app.js. ES5 only.
 *
 * Mapping:
 *   fillRect(x1,y1,x2,y2,0xRRGGBB)  -> jw.ui.rect, corners inclusive
 *   drawText(x,y,text)              -> jw.ui.text, white, centered on x
 *   t(key) / APP                    -> strings and meta from app.json/i18n
 *   time()                          -> jw.clock.now(), wday 1 = Monday
 *   setTimer(ms) + tick()           -> setInterval
 *   vibrate(ms)                     -> jw.device Vibrator (10..2000 ms)
 *   save(text) / load()             -> app state (onSuspend/onResume)
 *   send(text) / message(text)      -> jw.phone over the Brücke (KaliberLink);
 *                                      false without a connection, which
 *                                      openWatchOS apps already handle
 *   draw() / tap(x,y)               -> onRender / onEvent "tap"
 *
 * The importer wraps the app's own code in __oapps_main(), which runs in
 * onInit/onResume *after* the saved state is back - an openWatchOS app
 * calls load() at top level (sokoban does), and on the M78 its storage
 * is already there at that point. __oapps_main returns the app's
 * draw/tap/tick functions.
 *
 * Coordinates: the M78 panel is 368 x 448; everything is scaled to this
 * panel, so layouts keep their proportions. The system header (app name
 * and time over the top ~60 px) is drawn after draw(), like on the M78.
 */
var __kb = (function () {
  var ui = jw.ui;
  var SX = ui.width() / 368, SY = ui.height() / 448;
  var store = '';
  var timer = 0;

  function lang() {
    var l = jw.i18n.language();
    return __OAPPS.i18n[l] ? l : __OAPPS.defaultLanguage;
  }

  return {
    SX: SX, SY: SY, hooks: {},
    rect: function (x1, y1, x2, y2, c) {
      var a = Math.round(x1 * SX), b = Math.round(y1 * SY);
      ui.rect(a, b, Math.round((x2 + 1) * SX) - a, Math.round((y2 + 1) * SY) - b, c & 0xFFFFFF);
    },
    text: function (x, y, s) {
      s = String(s);
      if (s.length > 47) s = s.substring(0, 47);
      ui.text(Math.round(x * SX), Math.round(y * SY), s, { size: 'medium', color: 0xFFFFFF, align: 'center' });
    },
    t: function (key) {
      var tab = __OAPPS.i18n[lang()] || {}, def = __OAPPS.i18n[__OAPPS.defaultLanguage] || {};
      return tab[key] !== undefined ? tab[key] : (def[key] !== undefined ? def[key] : key);
    },
    lang: lang,
    setTimer: function (ms) {
      if (timer) { clearInterval(timer); timer = 0; }
      if (!ms) return;
      if (ms < 100) ms = 100;
      if (ms > 60000) ms = 60000;
      timer = setInterval(function () {
        if (__kb.hooks.tick) __kb.hooks.tick();
        ui.invalidate();
      }, ms);
    },
    vibrate: function (ms) {
      if (!jw.device) throw new TypeError('vibrate: permission "vibrate" missing');
      ms = Math.max(10, Math.min(2000, ms | 0));
      var v = jw.device.Vibrator();
      v.start();
      setTimeout(function () { v.stop(); }, ms);
    },
    save: function (s) { s = String(s); if (s.length > 1024) return false; store = s; return true; },
    load: function () { return store; },
    restore: function (s) { store = typeof s === 'string' ? s : ''; },
    header: function () {
      /* openWatchOS draws the app name and the time over the app */
      var name = __kb.t('name');
      if (name === 'name') name = __OAPPS.name;
      var n = jw.clock.now();
      ui.text(24, 22, name, { size: 'medium', color: 0xFFFFFF });
      ui.text(ui.width() - 24, 22, (n[3] < 10 ? '0' : '') + n[3] + ':' + (n[4] < 10 ? '0' : '') + n[4],
              { size: 'medium', color: 0xFFFFFF, align: 'right' });
    }
  };
})();

var APP = { id: __OAPPS.id, version: __OAPPS.version, language: __kb.lang() };
function fillRect(x1, y1, x2, y2, c) { __kb.rect(x1, y1, x2, y2, c); }
function drawText(x, y, s) { __kb.text(x, y, s); }
function t(key) { return __kb.t(key); }
function time() { var n = jw.clock.now(); return [n[0], n[1], n[2], n[3], n[4], n[5], n[6] + 1]; }
function setTimer(ms) { __kb.setTimer(ms); }
function vibrate(ms) { __kb.vibrate(ms); }
function save(s) { return __kb.save(s); }
function load() { return __kb.load(); }
function send(s) { return jw.phone ? jw.phone.send(String(s)) : false; }

App({
  onInit: function () { __kb.hooks = __oapps_main(); },
  onResume: function (st) { __kb.restore(st && st.store); __kb.hooks = __oapps_main(); },
  onEvent: function (ev) {
    if (ev.type === 'message' && __kb.hooks.message) {
      __kb.hooks.message(String(ev.body));
      jw.ui.invalidate();
      return;
    }
    if (ev.type === 'tap' && __kb.hooks.tap) {
      __kb.hooks.tap(Math.floor(ev.x / __kb.SX), Math.floor(ev.y / __kb.SY));
      jw.ui.invalidate();
    }
  },
  onRender: function () {
    jw.ui.fill(0x000000);
    if (__kb.hooks.draw) __kb.hooks.draw();
    __kb.header();
  },
  onSuspend: function () { return { store: __kb.load() }; }
});
