// Events: persistent event countdown / count-up backed by Ollee.databank().
// Add entries from the phone app in Databank slots (0-9) or in EXTRA below:
//   YYYYMMDD LABEL       -> day precision (e.g. "20270315 TRIP")
//   YYYYMMDDHHMM LABEL   -> minute precision (e.g. "202703151430 FLT")
// Future dates count down (LAP off); past dates count up / since (LAP on).
//
// Controls:
//   L (short) - Cycle events (briefly shows/scrolls label, then time).
//   L (long)  - Jump to event 1 and re-read databank.
//   A (short) - Cycle view: time left/since -> label (scrolls once) -> date (YYMMDD).
//   A (long)  - Re-read databank (picks up live phone edits).
//
// Low power: updates on RTC clock_minute() only. Scroll timer runs for a
// single pass when showing a label > 6 chars, then stops automatically.

const subscribe = E_BUTTONS + E_A_LONG + E_L_LONG + E_CLOCK_MINUTE;

// Optional hardcoded events in the same format, appended after Databank entries.
var EXTRA = [];

var DB_SLOTS = 10;
var SCROLL_MS = 350;
var LABEL_HOLD_MS = 1200;

var V_TIME = 0;
var V_LABEL = 1;
var V_DATE = 2;

var events = [];
var idx = 0;
var view = V_TIME;
var autoReturn = false;

var scrollOff = 0;
var scrollTimer = -1;
var holdTimer = -1;
var aLongFired = false;
var lLongFired = false;

function now() {
  return new Date().getTime();
}

function pad(n) {
  return (n < 10 ? '0' : '') + n;
}

function isDigits(s, start, len) {
  if (s.length < start + len) return false;
  for (var i = 0; i < len; i++) {
    var c = s.charCodeAt(start + i);
    if (c < 48 || c > 57) return false;
  }
  return true;
}

function parseEntry(raw) {
  if (!raw) return null;
  var s = String(raw).trim();
  if (!isDigits(s, 0, 8)) return null;

  var y = parseInt(s.slice(0, 4), 10);
  var mo = parseInt(s.slice(4, 6), 10);
  var d = parseInt(s.slice(6, 8), 10);
  if (mo < 1 || mo > 12 || d < 1 || d > 31) return null;

  var hasTime = isDigits(s, 8, 4);
  var h = 0;
  var mi = 0;
  var rest = 8;

  if (hasTime) {
    h = parseInt(s.slice(8, 10), 10);
    mi = parseInt(s.slice(10, 12), 10);
    if (h > 23 || mi > 59) return null;
    rest = 12;
  }

  // Must end or be followed by a separator (space, -, :, /)
  if (s.length > rest) {
    var sep = s.charAt(rest);
    if (sep >= '0' && sep <= '9') return null;
  }

  var label = s.slice(rest).trim();
  var t = new Date(y, mo - 1, d, h, mi, 0).getTime();
  return {
    t: t,
    y: y,
    mo: mo,
    d: d,
    h: h,
    mi: mi,
    hasTime: hasTime,
    label: label
  };
}

function loadEvents() {
  events = [];
  var i, ev;
  for (i = 0; i < DB_SLOTS; i++) {
    ev = parseEntry(Ollee.databank(i));
    if (ev) events.push(ev);
  }
  for (i = 0; i < EXTRA.length; i++) {
    ev = parseEntry(EXTRA[i]);
    if (ev) events.push(ev);
  }
  if (idx >= events.length) idx = 0;
}

function stopTimers() {
  if (scrollTimer !== -1) {
    Ollee.clearInterval(scrollTimer);
    scrollTimer = -1;
  }
  if (holdTimer !== -1) {
    Ollee.clearTimeout(holdTimer);
    holdTimer = -1;
  }
}

function windowAt(txt, off) {
  var loop = txt + ' ';
  var w = '';
  for (var k = 0; k < 6; k++) w += loop.charAt((off + k) % loop.length);
  return w;
}

function drawLabelText(txt) {
  Ollee.drawColon(0);
  Ollee.drawHR(0);
  Ollee.drawPM(0);
  if (!txt) {
    Ollee.drawMain('no Lbl');
  } else if (txt.length <= 6) {
    Ollee.drawMain((txt + '      ').slice(0, 6));
  } else {
    Ollee.drawMain(windowAt(txt, scrollOff));
  }
}

function drawTime(ev) {
  var curMs = now();
  Ollee.drawHR(0);
  Ollee.drawPM(0);

  if (!ev.hasTime) {
    var today = new Date(curMs);
    var todayMid = new Date(today.getFullYear(), today.getMonth(), today.getDate()).getTime();
    var diffDays = Math.round((ev.t - todayMid) / 86400000);
    var past = diffDays < 0;
    var absDays = past ? -diffDays : diffDays;
    Ollee.drawLap(past ? 1 : 0);
    Ollee.drawColon(0);
    if (absDays === 0) {
      Ollee.drawMain(' todAy');
    } else {
      Ollee.drawMain((absDays > 9999 ? 9999 : absDays) + 'd ');
    }
    return;
  }

  var diffMs = ev.t - curMs;
  var pastT = diffMs < 0;
  var absMs = pastT ? -diffMs : diffMs;
  var diffMin = pastT ? Math.floor(absMs / 60000) : Math.ceil(absMs / 60000);

  Ollee.drawLap(pastT ? 1 : 0);
  var days = Math.floor(diffMin / 1440);
  var eh = Math.floor((diffMin % 1440) / 60);
  var em = diffMin % 60;

  if (days >= 100) {
    Ollee.drawMain((days > 999 ? 999 : days) + 'd ');
    Ollee.drawColon(0);
  } else {
    var tail = days === 0 ? '  ' : (days < 10 ? 'd' + days : pad(days));
    Ollee.drawMain(pad(eh) + pad(em) + tail);
    Ollee.drawColon(1);
  }
}

function drawDate(ev) {
  Ollee.drawLap(0);
  Ollee.drawHR(0);
  Ollee.drawPM(0);
  Ollee.drawColon(0);
  Ollee.drawMain(pad(ev.y % 100) + pad(ev.mo) + pad(ev.d));
}

function draw() {
  if (!Ollee.active()) return;

  if (events.length === 0) {
    Ollee.drawLap(0);
    Ollee.drawHR(0);
    Ollee.drawPM(0);
    Ollee.drawColon(0);
    Ollee.drawMain('no Evt');
    Ollee.drawDay(' 0');
    return;
  }

  var ev = events[idx];
  Ollee.drawDay(idx + 1);

  if (view === V_LABEL) {
    Ollee.drawLap(0);
    drawLabelText(ev.label);
  } else if (view === V_DATE) {
    drawDate(ev);
  } else {
    drawTime(ev);
  }
}

function finishPreview() {
  holdTimer = -1;
  if (autoReturn) {
    autoReturn = false;
    view = V_TIME;
    draw();
  }
}

function scrollStep() {
  if (events.length === 0) { stopTimers(); return; }
  var txt = events[idx].label;
  if (!txt || txt.length <= 6) { stopTimers(); finishPreview(); return; }
  scrollOff = (scrollOff + 1) % (txt.length + 1);
  draw();
  if (scrollOff === 0) {
    stopTimers();
    if (autoReturn) holdTimer = Ollee.setTimeout(finishPreview, 600);
  }
}

function showLabel(returnToTime) {
  stopTimers();
  var txt = events[idx].label;
  if (returnToTime && !txt) {
    autoReturn = false;
    view = V_TIME;
    draw();
    return;
  }
  autoReturn = returnToTime;
  view = V_LABEL;
  scrollOff = 0;
  draw();
  if (txt.length > 6) {
    scrollTimer = Ollee.setInterval(scrollStep, SCROLL_MS);
  } else if (returnToTime) {
    holdTimer = Ollee.setTimeout(finishPreview, LABEL_HOLD_MS);
  }
}

function selectEvent(i, previewLabel) {
  stopTimers();
  autoReturn = false;
  if (events.length === 0) { draw(); return; }
  idx = i % events.length;
  if (previewLabel && events[idx].label) {
    showLabel(true);
  } else {
    view = V_TIME;
    draw();
  }
}

function cycleView() {
  if (events.length === 0) return;
  if (autoReturn) {
    stopTimers();
    autoReturn = false;
    view = V_TIME;
    draw();
    return;
  }
  stopTimers();
  if (view === V_TIME) {
    if (events[idx].label) {
      showLabel(false);
    } else {
      view = V_DATE;
      draw();
    }
  } else if (view === V_LABEL) {
    view = V_DATE;
    draw();
  } else {
    view = V_TIME;
    draw();
  }
}

function init() {
  idx = 0;
  view = V_TIME;
}

function enter() {
  Ollee.clear();
  stopTimers();
  aLongFired = false;
  lLongFired = false;
  autoReturn = false;
  loadEvents();
  selectEvent(idx, true);
}

function exit() {
  stopTimers();
  autoReturn = false;
  aLongFired = false;
  lLongFired = false;
}

function clock_minute() {
  if (events.length > 0 && view === V_TIME) draw();
}

function a_long() {
  aLongFired = true;
  loadEvents();
  selectEvent(idx, true);
}

function l_long() {
  lLongFired = true;
  loadEvents();
  selectEvent(0, true);
}

function button(btn, ev) {
  if (ev === E_DOWN) {
    if (btn === B_A) aLongFired = false;
    else if (btn === B_L) lLongFired = false;
    return;
  }
  if (ev !== E_UP) return;
  if (btn === B_A) {
    if (aLongFired) { aLongFired = false; return; }
    cycleView();
  } else if (btn === B_L) {
    if (lLongFired) { lLongFired = false; return; }
    if (events.length > 0) selectEvent(idx + 1, true);
  }
}
