// Pomodoro timer for Ollee Watch Forge.
// Presets: 1, 3, 5, 25, 50 minutes (defaults to 25 when opened).
//
// Controls:
//   L (short) - Idle/Done: cycle preset (1, 3, 5, 25, 50 min).
//               Running/Paused: brief backlight peek (1.5 s).
//   L (long)  - Idle: jump back to 25 min.
//   A (short) - Idle: start normal (beep + 1x flash).
//               Running/Paused: pause / resume.
//               Done: dismiss.
//   A (long)  - Idle: start silent (no beep, 4x backlight flash, shows "SL").
//               Running/Paused: reset to current preset.
//   A + L     - Running/Paused: toggle silent mode ("SL") mid-session.
//
// Completion:
//   Normal -> single 2 kHz beep() + brief 350 ms backlight flash.
//   Silent -> no beep, 4x backlight flash (300 ms on / 200 ms off).
//
// Low power: driven by RTC clock_second() while active and clock_minute()
// in the background only while a timer is running.

const subscribe = E_BUTTONS + E_A_LONG + E_L_LONG + E_CLOCK_SECOND + E_CLOCK_MINUTE;

var PRESETS = [1, 3, 5, 25, 50];
var DEFAULT_IDX = 3; // 25 min

var S_IDLE = 0;
var S_RUN = 1;
var S_PAUSE = 2;
var S_DONE = 3;

var FLASH_MS = 350;
var PULSE_ON_MS = 300;
var PULSE_OFF_MS = 200;
var SILENT_FLASHES = 4;
var PEEK_MS = 1500;

var idx = DEFAULT_IDX;
var state = S_IDLE;
var silent = false;
var remMs = PRESETS[DEFAULT_IDX] * 60000;
var endAt = 0;
var doneCount = 0;

var ledTimer = -1;
var ledIsOn = false;
var flashRem = 0;

var aDown = false;
var lDown = false;
var aLongFired = false;
var lLongFired = false;
var combo = false;

function now() {
  return new Date().getTime();
}

function pad(n) {
  return (n < 10 ? '0' : '') + n;
}

function stopLed() {
  if (ledTimer !== -1) {
    Ollee.clearTimeout(ledTimer);
    ledTimer = -1;
  }
  flashRem = 0;
  ledIsOn = false;
  Ollee.led_off();
}

function pulseStep() {
  ledTimer = -1;
  if (ledIsOn) {
    ledIsOn = false;
    Ollee.led_off();
    if (flashRem > 0) {
      ledTimer = Ollee.setTimeout(pulseStep, PULSE_OFF_MS);
    }
  } else if (flashRem > 0) {
    flashRem--;
    ledIsOn = true;
    Ollee.led_on();
    ledTimer = Ollee.setTimeout(pulseStep, PULSE_ON_MS);
    if (ledTimer === -1) {
      flashRem = 0;
      ledIsOn = false;
      Ollee.led_off();
    }
  }
}

function startFlashes(count, onMs) {
  stopLed();
  if (count <= 0) return;
  flashRem = count - 1;
  ledIsOn = true;
  Ollee.led_on();
  ledTimer = Ollee.setTimeout(pulseStep, onMs);
  if (ledTimer === -1) {
    flashRem = 0;
    ledIsOn = false;
    Ollee.led_off();
  }
}

function draw() {
  if (!Ollee.active()) return;

  var ms = remMs;
  if (state === S_RUN) {
    ms = endAt - now();
    if (ms < 0) ms = 0;
  } else if (state === S_DONE) {
    ms = 0;
  }

  var secs = Math.ceil(ms / 1000);
  var m = Math.floor(secs / 60);
  var s = secs % 60;
  var tail = silent && state !== S_IDLE ? 'SL' : '  ';

  Ollee.drawMain(pad(m) + pad(s) + tail);
  Ollee.drawColon(state === S_RUN ? (secs % 2 === 0) : 1);

  if (state === S_PAUSE) {
    Ollee.drawDay(' P');
  } else if (state === S_DONE) {
    Ollee.drawDay(' d');
  } else {
    Ollee.drawDay(doneCount > 0 ? doneCount : '  ');
  }
}

function startRun(isSilent) {
  silent = isSilent;
  state = S_RUN;
  remMs = PRESETS[idx] * 60000;
  endAt = now() + remMs;
  Ollee.subscribe(E_CLOCK_MINUTE);
  if (isSilent) startFlashes(1, 150);
  draw();
}

function finish() {
  state = S_DONE;
  remMs = 0;
  if (doneCount < 39) doneCount++;
  Ollee.unsubscribe(E_CLOCK_MINUTE);
  if (!silent) Ollee.beep();
  if (Ollee.active()) {
    if (silent) startFlashes(SILENT_FLASHES, PULSE_ON_MS);
    else startFlashes(1, FLASH_MS);
    draw();
  }
}

function resetToPreset() {
  stopLed();
  state = S_IDLE;
  silent = false;
  remMs = PRESETS[idx] * 60000;
  Ollee.unsubscribe(E_CLOCK_MINUTE);
  draw();
}

function init() {
  idx = DEFAULT_IDX;
  state = S_IDLE;
  silent = false;
  remMs = PRESETS[DEFAULT_IDX] * 60000;
  doneCount = 0;
}

function enter() {
  Ollee.clear();
  stopLed();
  aDown = false;
  lDown = false;
  aLongFired = false;
  lLongFired = false;
  combo = false;
  if (state === S_RUN) {
    if (now() >= endAt) {
      finish();
      return;
    }
  } else if (state !== S_PAUSE) {
    idx = DEFAULT_IDX;
    state = S_IDLE;
    silent = false;
    remMs = PRESETS[idx] * 60000;
  }
  draw();
}

function exit() {
  stopLed();
  aDown = false;
  lDown = false;
  aLongFired = false;
  lLongFired = false;
  combo = false;
}

function clock_second() {
  if (state !== S_RUN) return;
  if (now() >= endAt) {
    finish();
    return;
  }
  draw();
}

function clock_minute() {
  if (state !== S_RUN) return;
  if (now() >= endAt) finish();
}

function aShortAction() {
  if (state === S_IDLE) {
    startRun(false);
  } else if (state === S_RUN) {
    remMs = endAt - now();
    Ollee.unsubscribe(E_CLOCK_MINUTE);
    if (remMs <= 0) {
      finish();
      return;
    }
    state = S_PAUSE;
    draw();
  } else if (state === S_PAUSE) {
    state = S_RUN;
    endAt = now() + remMs;
    Ollee.subscribe(E_CLOCK_MINUTE);
    draw();
  } else if (state === S_DONE) {
    resetToPreset();
  }
}

function lShortAction() {
  if (state === S_IDLE || state === S_DONE) {
    stopLed();
    state = S_IDLE;
    silent = false;
    idx = (idx + 1) % PRESETS.length;
    remMs = PRESETS[idx] * 60000;
    draw();
  } else {
    startFlashes(1, PEEK_MS);
  }
}

function a_long() {
  if (combo) return;
  aLongFired = true;
  if (state === S_IDLE) {
    startRun(true);
  } else {
    resetToPreset();
  }
}

function l_long() {
  if (combo) return;
  lLongFired = true;
  if (state === S_IDLE) {
    idx = DEFAULT_IDX;
    remMs = PRESETS[idx] * 60000;
    draw();
  }
}

function button(btn, ev) {
  if (ev === E_DOWN) {
    if (btn === B_A) { aDown = true; aLongFired = false; }
    else if (btn === B_L) { lDown = true; lLongFired = false; }
    if (aDown && lDown && !combo) {
      combo = true;
      if (state === S_RUN || state === S_PAUSE) {
        silent = !silent;
        draw();
      }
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
    aShortAction();
  } else if (btn === B_L) {
    if (lLongFired) { lLongFired = false; return; }
    lShortAction();
  }
}
