// Test fixture in openWatchOS .oapps format (hellowatch3 APP-FORMAT.md):
// exercises every call the KaliberOS shim maps. Written for this repo.
var n = parseInt(load(), 10) || 0;
var secs = 0;
var online = send('hello');

function draw() {
  fillRect(0, 0, 367, 447, 0x101820);
  drawText(184, 100, t('count') + ': ' + n);
  var z = time();
  drawText(184, 160, (z[3] < 10 ? '0' : '') + z[3] + ':' + (z[4] < 10 ? '0' : '') + z[4]);
  fillRect(34, 220, 333, 240, 0x303840);
  fillRect(34, 220, 34 + secs % 300, 240, 0x00c8ff);
  if (!online) drawText(184, 300, t('phone'));
}

function tap(x, y) { n++; save('' + n); vibrate(30); }
function tick() { secs += 10; }

setTimer(500);
