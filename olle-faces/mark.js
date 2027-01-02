// Mark: silent timestamp logger & non-intrusive elapsed-time watch face.
// Keeps up to 12 timestamps (with optional 2-char labels) in RAM across
// face switches (resets on reboot).
//
// Controls:
//   A (short) - Stamp a new mark now (brief 150 ms LED flash, silent).
//   A (long)  - Clear all marks (brief 150 ms LED flash).
//   L (short) - Step through saved marks (1 = newest .. 12 = oldest).
//   L (long)  - Toggle view: elapsed time since mark (LAP) vs. wall-clock time.
//   A + L     - Edit 2-char label for the current mark (Tetris high-score style):
//               A = next char, L = prev char, hold A or L = accept char / save,
//               A + L = cancel.
//
// Elapsed display:
//   < 24h   -> HH:MM + 2-char label in small digits
//   1-9d    -> HH:MM + d1..d9 in small digits
//   10-99d  -> HH:MM + 10..99 in small digits
//   >= 100d -> NNNd
// Wall-clock display always shows HH:MM + the 2-char label in small digits.
//
// Low power: updates on RTC clock_minute() only. Blink timer runs only
// during label editing and stops immediately on save, cancel, or exit.

const subscribe = E_BUTTONS + E_A_LONG + E_L_LONG + E_CLOCK_MINUTE;

var MAX_MARKS = 12;
var FLASH_MS = 150;
var BLINK_MS = 450;
var CHARS = ' AbCdEFGHIJLnOPrStUy0123456789';

var marks = [];       // newest first: { t: ms, l: '  ' }
var cur = 0;
var showClock = false;

var aDown = false;
var lDown = false;
var aLongFired = false;
var lLongFired = false;
var combo = false;

var editing = false;
var editPos = 0;
var ec0 = 0;
var ec1 = 0;
var blinkOn = true;
var blinkTimer = -1;
var ledTimer = -1;

function now() {
  return new Date().getTime();
}

function pad(n) {
  return (n < 10 ? '0' : '') + n;
}

function ledOff() {
  ledTimer = -1;
  Ollee.led_off();
}

function stopLed() {
  if (ledTimer !== -1) {
    Ollee.clearTimeout(ledTimer);
    ledTimer = -1;
  }
  Ollee.led_off();
}

function flashLed(ms) {
  if (ledTimer !== -1) {
    Ollee.clearTimeout(ledTimer);
    ledTimer = -1;
  }
  Ollee.led_on();
  ledTimer = Ollee.setTimeout(ledOff, ms);
  if (ledTimer === -1) Ollee.led_off();
}

function stopBlink() {
  if (blinkTimer !== -1) {
    Ollee.clearInterval(blinkTimer);
    blinkTimer = -1;
  }
}

function blinkTick() {
  blinkOn = !blinkOn;
  draw();
}

function draw() {
  if (!Ollee.active()) return;

  if (marks.length === 0) {
    Ollee.drawLap(0);
    Ollee.drawHR(0);
    Ollee.drawPM(0);
    Ollee.drawColon(1);
    Ollee.drawMain('----  ');
    Ollee.drawDay(' 0');
    return;
  }

  var m = marks[cur];
  Ollee.drawDay(cur + 1);

  if (editing) {
    var c0 = editPos === 0 && !blinkOn ? ' ' : CHARS.charAt(ec0);
    var c1 = editPos === 1 && !blinkOn ? ' ' : CHARS.charAt(ec1);
    Ollee.drawLap(0);
    Ollee.drawHR(0);
    Ollee.drawPM(0);
    Ollee.drawColon(0);
    Ollee.drawMain(' ' + c0 + ' ' + c1 + '  ');
    return;
  }

  if (showClock) {
    var d = new Date(m.t);
    var h = d.getHours();
    var min = d.getMinutes();
    var ampm = Ollee.clockFormat() === 12;
    Ollee.drawLap(0);
    Ollee.drawHR(!ampm);
    Ollee.drawPM(ampm && h >= 12);
    if (ampm) h = h % 12 || 12;
    Ollee.drawMain((ampm && h < 10 ? ' ' + h : pad(h)) + pad(min) + m.l);
    Ollee.drawColon(1);
  } else {
    var diffMin = Math.floor((now() - m.t) / 60000);
    if (diffMin < 0) diffMin = 0;
    var days = Math.floor(diffMin / 1440);
    var eh = Math.floor((diffMin % 1440) / 60);
    var em = diffMin % 60;
    Ollee.drawLap(1);
    Ollee.drawHR(0);
    Ollee.drawPM(0);
    if (days >= 100) {
      Ollee.drawMain((days > 999 ? 999 : days) + 'd ');
      Ollee.drawColon(0);
    } else {
      var tail = days === 0 ? m.l : (days < 10 ? 'd' + days : pad(days));
      Ollee.drawMain(pad(eh) + pad(em) + tail);
      Ollee.drawColon(1);
    }
  }
}

function charIndex(ch) {
  var i = CHARS.indexOf(ch);
  return i >= 0 ? i : 0;
}

function startEdit() {
  if (marks.length === 0) return;
  editing = true;
  editPos = 0;
  ec0 = charIndex(marks[cur].l.charAt(0));
  ec1 = charIndex(marks[cur].l.charAt(1));
  blinkOn = true;
  stopBlink();
  blinkTimer = Ollee.setInterval(blinkTick, BLINK_MS);
  draw();
}

function cancelEdit() {
  editing = false;
  stopBlink();
  draw();
}

function stepEditChar(delta) {
  var len = CHARS.length;
  if (editPos === 0) ec0 = (ec0 + delta + len) % len;
  else ec1 = (ec1 + delta + len) % len;
  blinkOn = true;
  draw();
}

function acceptEdit() {
  if (editPos === 0) {
    editPos = 1;
    blinkOn = true;
    draw();
  } else {
    marks[cur].l = CHARS.charAt(ec0) + CHARS.charAt(ec1);
    editing = false;
    stopBlink();
    flashLed(FLASH_MS);
    draw();
  }
}

function stamp() {
  marks.unshift({ t: now(), l: '  ' });
  if (marks.length > MAX_MARKS) marks.pop();
  cur = 0;
  showClock = false;
  flashLed(FLASH_MS);
  draw();
}

function clearMarks() {
  marks = [];
  cur = 0;
  showClock = false;
  flashLed(FLASH_MS);
  draw();
}

function toggleView() {
  if (marks.length === 0) return;
  showClock = !showClock;
  draw();
}

function nextMark() {
  if (marks.length === 0) return;
  cur = (cur + 1) % marks.length;
  draw();
}

function init() {
  marks = [];
  cur = 0;
  showClock = false;
}

function enter() {
  Ollee.clear();
  stopLed();
  stopBlink();
  editing = false;
  aDown = false;
  lDown = false;
  aLongFired = false;
  lLongFired = false;
  combo = false;
  cur = 0;
  showClock = false;
  draw();
}

function exit() {
  stopLed();
  stopBlink();
  editing = false;
  aDown = false;
  lDown = false;
  aLongFired = false;
  lLongFired = false;
  combo = false;
}

function clock_minute() {
  if (!editing && !showClock && marks.length > 0) draw();
}

function a_long() {
  if (combo) return;
  aLongFired = true;
  if (editing) acceptEdit();
  else clearMarks();
}

function l_long() {
  if (combo) return;
  lLongFired = true;
  if (editing) acceptEdit();
  else toggleView();
}

function button(btn, ev) {
  if (ev === E_DOWN) {
    if (btn === B_A) { aDown = true; aLongFired = false; }
    else if (btn === B_L) { lDown = true; lLongFired = false; }
    if (aDown && lDown && !combo) {
      combo = true;
      if (editing) cancelEdit();
      else startEdit();
    }
    return;
  }
  if (ev !== E_UP) return;
  if (btn === B_A) aDown = false;
  else if (btn === B_L) lDown = false;
  if (combo) {
    if (!aDown && !lDown) combo = false;
    return;
  }
  if (btn === B_A) {
    if (aLongFired) { aLongFired = false; return; }
    if (editing) stepEditChar(1);
    else stamp();
  } else if (btn === B_L) {
    if (lLongFired) { lLongFired = false; return; }
    if (editing) stepEditChar(-1);
    else nextMark();
  }
}
