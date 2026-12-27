// Vice Machine Beta Launcher UI (VMCH00001 :18184)
// Author: @ThePajaXD (MIT License)
//
// Features:
// - 3-second zero-input default profile countdown (DualSense D-Pad / L1-R1 / Cross / Circle)
// - /data/vice_machine/ isolated profile selection (strictly standalone)
// - Anti-Double-kstuff Warm Boot Guard: blocks kstuff/OnionHEN re-injection and shows
//   safe action menu (Lanzar solo Leonida / Abrir GTA VI PPSA38500 / Volver al menu)
(function () {
  'use strict';
  var output = document.getElementById('console');
  if (!output || document.getElementById('loader')) return;

  var PAGE = window.VMCH_PAGE || {};
  var DATA_DIR = PAGE.dataDir || '/data/vice_machine';
  var GAME_TITLE_ID = PAGE.gameTitleId || 'PPSA38500';
  var STORAGE_KEY = 'vmch_selected_profile';
  var COUNTDOWN_KEY = 'vmch_countdown_sec';
  var COUNTDOWN_PRESETS = [1, 2, 3, 0]; // 0 = Manual (paused)
  var DEFAULT_COUNTDOWN = typeof PAGE.countdownSec === 'number' ? PAGE.countdownSec : 2;
  try {
    var savedCd = window.localStorage.getItem(COUNTDOWN_KEY);
    if (savedCd !== null) {
      var parsedCd = parseInt(savedCd, 10);
      if (COUNTDOWN_PRESETS.indexOf(parsedCd) >= 0) DEFAULT_COUNTDOWN = parsedCd;
    }
  } catch (e) { }

  var PROFILES = [
    {
      id: '01_vicefx_fsr4_lite.txt',
      name: 'ViceFX FSR4 Lite (sin FG)',
      tag: '120Hz · DEFAULT',
      desc: 'Base Orbis + ViceFX FSR4 (1080p→1440p, 120Hz, fg=0, Anti-Lag) → GTA VI'
    },
    {
      id: '02_vicetuner_40fps.txt',
      name: 'ViceTuner 40 FPS nativo',
      tag: '120Hz · 936p',
      desc: 'Base Orbis + ViceTuner (1664×936, 40 FPS, 120Hz LFC, fg=0) → GTA VI'
    },
    {
      id: '03_vicefx_leonida.txt',
      name: 'ViceFX FSR4 Lite + Leonida',
      tag: '120Hz · MOD MENU',
      desc: 'Base Orbis + ViceFX FSR4 (120Hz, fg=0) + @leonida (auto-detect) → GTA VI'
    },
    {
      id: '04_orbis_clean.txt',
      name: 'Orbis OS limpio (otros juegos)',
      tag: 'ORBIS OS',
      desc: 'ftpsrv → kstuff → OnionHEN → ps5debug-NG → vrr-on → pldmgr (vuelve al Home)'
    }
  ];

  function el(tag, id, parent, text, className) {
    var node = document.createElement(tag);
    if (id) node.id = id;
    if (className) node.className = className;
    if (text) node.textContent = text;
    if (parent) parent.appendChild(node);
    return node;
  }

  var loader = el('main', 'loader', document.body);

  // Header (uses AppCache-cached /brand-icon.png — mirrors /data/vice_machine/icon0.png on PS5,
  // with clean monochrome SVG fallback if unavailable)
  var brandBar = el('header', 'brandBar', loader);
  var brandLeft = el('div', null, brandBar, null, 'brand-left');
  function createFallbackSvg() {
    var svgNS = 'http://www.w3.org/2000/svg';
    var svg = document.createElementNS(svgNS, 'svg');
    svg.setAttribute('id', 'brandLogo');
    svg.setAttribute('viewBox', '0 0 1200 1200');
    svg.setAttribute('aria-hidden', 'true');
    [
      ['rect', { width: 1200, height: 1200, fill: '#000000' }],
      ['rect', { x: 96, y: 96, width: 1008, height: 1008, rx: 140, fill: 'none', stroke: '#ffffff', 'stroke-width': 28 }],
      ['polygon', { points: '240,320 355,320 480,695 605,320 720,320 535,830 425,830', fill: '#ffffff' }],
      ['rect', { x: 775, y: 320, width: 120, height: 510, fill: '#ffffff' }],
      ['rect', { x: 240, y: 900, width: 655, height: 28, rx: 14, fill: '#ffffff' }]
    ].forEach(function (spec) {
      var shape = document.createElementNS(svgNS, spec[0]);
      for (var k in spec[1]) shape.setAttribute(k, String(spec[1][k]));
      svg.appendChild(shape);
    });
    return svg;
  }
  var logoImg = document.createElement('img');
  logoImg.id = 'brandLogo';
  logoImg.width = 56;
  logoImg.height = 56;
  logoImg.decoding = 'async';
  logoImg.src = '/brand-icon.png';
  logoImg.alt = 'Vice Machine';
  logoImg.onerror = function () {
    if (logoImg.parentNode) logoImg.parentNode.replaceChild(createFallbackSvg(), logoImg);
  };
  brandLeft.appendChild(logoImg);

  var brandText = el('div', null, brandLeft);
  var titleRow = el('div', 'brandTitle', brandText, 'Vice Machine');
  el('span', null, titleRow, 'BETA', 'beta-pill');
  el('div', 'brandMeta', brandText,
    'VMCH00001 · :18184 · ' + DATA_DIR + '/ · @ThePajaXD' +
    (PAGE.version ? ' · v' + PAGE.version : ''));

  // Profile selector
  var profileSection = el('section', 'profileSection', loader);
  var sectionHead = el('div', null, profileSection, null, 'section-head');
  el('span', null, sectionHead, 'Perfiles GTA VI (' + GAME_TITLE_ID + ')');
  var countdownBadge = el('span', 'countdownBadge', sectionHead, 'Arranque en ' + DEFAULT_COUNTDOWN + 's');
  var profileList = el('div', 'profileList', profileSection);

  // Restore last selected profile
  var selectedIdx = 0;
  try {
    var savedId = window.localStorage.getItem(STORAGE_KEY);
    if (savedId) {
      for (var s = 0; s < PROFILES.length; s++) {
        if (PROFILES[s].id === savedId) { selectedIdx = s; break; }
      }
    }
  } catch (e) { }

  var profileCards = PROFILES.map(function (profile, idx) {
    var btn = el('button', null, profileList, null, 'profile-card');
    btn.type = 'button';
    var info = el('div', null, btn);
    el('div', null, info, profile.name, 'profile-name');
    el('div', null, info, profile.desc, 'profile-desc');
    el('span', null, btn, profile.tag, 'profile-tag');
    btn.onclick = function () {
      if (mode !== 'select') return;
      selectProfile(idx, true);
    };
    btn.ondblclick = function () {
      if (mode !== 'select') return;
      selectProfile(idx, true);
      commitProfile();
    };
    return btn;
  });

  // Anti-Double-kstuff Warm Boot Guard panel
  var guardPanel = el('section', 'guardPanel', loader);
  el('div', 'guardTitle', guardPanel, 'Guardia Anti-Doble-kstuff activa (Arranque en caliente)');
  var guardText = el('div', 'guardText', guardPanel,
    'Entorno ya activo en la consola. Se bloquearon kstuff.elf y OnionHEN.elf para evitar kernel panic.');
  var guardTelemetry = el('div', 'guardTelemetry', guardPanel,
    'Estado: kstuff/OnionHEN bloqueados · Ruta segura: ' + DATA_DIR + '/payloads/ · Objetivo: ' + GAME_TITLE_ID);
  var guardActions = el('div', 'guardActions', guardPanel);
  var btnLeonida = el('button', 'btnLeonida', guardActions, 'Lanzar solo Leonida', 'guard-btn primary');
  var btnLaunchGame = el('button', 'btnLaunchGame', guardActions, 'Abrir GTA VI (' + GAME_TITLE_ID + ')', 'guard-btn');
  var btnRestartGame = el('button', 'btnRestartGame', guardActions, 'Reiniciar GTA VI', 'guard-btn');
  var btnReturnMenu = el('button', 'btnReturnMenu', guardActions, 'Volver al menú / Logs', 'guard-btn');
  [btnLeonida, btnLaunchGame, btnRestartGame, btnReturnMenu].forEach(function (b) { b.type = 'button'; });
  var guardButtons = [btnLeonida, btnLaunchGame, btnRestartGame, btnReturnMenu];
  var guardIdx = 0;

  // Progress bar
  var progress = el('div', 'progressContainer', loader);
  progress.setAttribute('role', 'progressbar');
  progress.setAttribute('aria-valuemin', '0');
  progress.setAttribute('aria-valuemax', '100');
  var track = el('div', 'progressTrack', progress);
  var bar = el('div', 'progressBar', track);
  var label = el('div', 'progressLabel', progress);

  // Controls hint bar
  var hints = el('div', 'controlsHint', loader);
  el('span', null, hints, 'Stick / D-Pad / L1-R1: Perfil');
  el('span', null, hints, 'L2/R2: Cuenta');
  el('span', null, hints, 'X: Lanzar');
  el('span', null, hints, 'O: Pausar');
  el('span', null, hints, '△: Log');

  // Log container
  var wrapper = el('div', 'logWrapper', loader);
  wrapper.appendChild(output);

  var mode = 'select'; // 'select' | 'launching' | 'guard' | 'done' | 'error'
  var paused = DEFAULT_COUNTDOWN === 0;
  var remaining = DEFAULT_COUNTDOWN > 0 ? DEFAULT_COUNTDOWN : 2;
  var countdownTimer = null;
  var percent = 0;
  var lastMessage = '';
  var lastState = '';
  var finished = false;
  var selectionResolve = null;
  var pendingSlotOverride = null;
  var runnerDispatched = false;
  var guardCallbacks = {};
  var gamepadTimerId = 0;

  function update(next, message, state) {
    var nextPct = Math.max(percent, next);
    var nextState = state || 'running';
    if (nextPct !== percent) {
      percent = nextPct;
      bar.style.width = percent + '%';
      progress.setAttribute('aria-valuenow', String(percent));
    }
    if (message !== lastMessage) {
      lastMessage = message;
      label.textContent = message;
      progress.setAttribute('aria-valuetext', message);
    }
    if (nextState !== lastState) {
      lastState = nextState;
      progress.setAttribute('data-state', nextState);
    }
    if (nextState === 'error' && loader.className.indexOf('show-log') < 0) {
      loader.className += ' show-log';
    }
  }

  function renderSelection() {
    for (var i = 0; i < profileCards.length; i++) {
      var cls = 'profile-card';
      if (i === selectedIdx) cls += ' selected';
      if (mode === 'launching' && i === selectedIdx) cls += ' launching';
      profileCards[i].className = cls;
    }
  }

  function renderGuardFocus() {
    for (var i = 0; i < guardButtons.length; i++) {
      var base = i === 0 ? 'guard-btn primary' : 'guard-btn';
      guardButtons[i].className = i === guardIdx ? base + ' selected' : base;
    }
  }

  function renderCountdown() {
    if (mode !== 'select') return;
    if (paused) {
      countdownBadge.className = 'paused';
      countdownBadge.textContent = 'Pausado · Pulsa X para lanzar';
    } else {
      countdownBadge.className = '';
      countdownBadge.textContent = 'Arranque automático en ' + remaining + 's';
    }
  }

  function stopCountdown() {
    if (countdownTimer) {
      clearInterval(countdownTimer);
      countdownTimer = null;
    }
  }

  function startCountdown() {
    stopCountdown();
    if (mode !== 'select' || paused) return;
    renderCountdown();
    countdownTimer = setInterval(function () {
      if (mode !== 'select' || paused) { stopCountdown(); return; }
      remaining -= 1;
      if (remaining <= 0) {
        stopCountdown();
        commitProfile();
      } else {
        renderCountdown();
      }
    }, 1000);
  }

  function selectProfile(idx, pauseOnChange) {
    selectedIdx = (idx + PROFILES.length) % PROFILES.length;
    try { window.localStorage.setItem(STORAGE_KEY, PROFILES[selectedIdx].id); } catch (e) { }
    if (pauseOnChange) {
      paused = true;
      stopCountdown();
    }
    renderSelection();
    renderCountdown();
    update(Math.max(percent, 10), 'Perfil seleccionado: ' + PROFILES[selectedIdx].name);
  }

  function cycleCountdown(delta) {
    if (mode !== 'select') return;
    var curIdx = COUNTDOWN_PRESETS.indexOf(DEFAULT_COUNTDOWN);
    if (curIdx < 0) curIdx = 1;
    var nextIdx = (curIdx + delta + COUNTDOWN_PRESETS.length) % COUNTDOWN_PRESETS.length;
    DEFAULT_COUNTDOWN = COUNTDOWN_PRESETS[nextIdx];
    try { window.localStorage.setItem(COUNTDOWN_KEY, String(DEFAULT_COUNTDOWN)); } catch (e) { }
    if (DEFAULT_COUNTDOWN === 0) {
      paused = true;
      stopCountdown();
      renderCountdown();
    } else {
      paused = false;
      remaining = DEFAULT_COUNTDOWN;
      startCountdown();
    }
  }

  function togglePause() {
    if (mode !== 'select') return;
    paused = !paused;
    if (paused) {
      stopCountdown();
    } else {
      if (remaining <= 0) remaining = DEFAULT_COUNTDOWN > 0 ? DEFAULT_COUNTDOWN : 2;
      startCountdown();
    }
    renderCountdown();
  }

  function toggleLogs() {
    if (loader.className.indexOf('show-log') >= 0) {
      loader.className = loader.className.replace(/\bshow-log\b/g, '').trim();
    } else {
      loader.className = (loader.className + ' show-log').trim();
    }
  }

  function commitProfile() {
    if (mode !== 'select') return;
    mode = 'launching';
    stopCountdown();
    stopGamepad();
    countdownBadge.className = '';
    countdownBadge.textContent = 'Ejecutando…';
    renderSelection();
    var chosen = PROFILES[selectedIdx];
    update(24, 'Lanzando perfil: ' + chosen.name + ' (' + DATA_DIR + '/profiles/' + chosen.id + ')…', 'running');
    if (typeof selectionResolve === 'function') {
      var cb = selectionResolve;
      selectionResolve = null;
      cb(chosen);
    }
  }

  function enterWarmBootGuard(opts) {
    var incoming = opts || {};
    var prevCallbacks = mode === 'guard' ? guardCallbacks : {};
    mode = 'guard';
    stopCountdown();
    startGamepad();
    profileSection.style.display = 'none';
    guardPanel.className = 'visible';
    guardCallbacks = {
      onLeonida: incoming.onLeonida || prevCallbacks.onLeonida,
      onLaunchGame: incoming.onLaunchGame || prevCallbacks.onLaunchGame,
      onRestartGame: incoming.onRestartGame || prevCallbacks.onRestartGame,
      onReturnMenu: incoming.onReturnMenu || prevCallbacks.onReturnMenu
    };
    if (incoming.message) guardText.textContent = incoming.message;
    if (incoming.telemetry) guardTelemetry.textContent = incoming.telemetry;
    btnLeonida.disabled = incoming.canLeonida === false;
    guardIdx = btnLeonida.disabled ? 1 : 0;
    renderGuardFocus();
    update(100, 'Arranque en caliente detectado — kstuff y OnionHEN bloqueados por seguridad.', 'warn');
  }

  function dispatchSlotAction(slotId) {
    if (typeof selectionResolve === 'function') {
      var cb = selectionResolve;
      selectionResolve = null;
      runnerDispatched = true;
      cb({ id: slotId, name: slotId });
      return true;
    }
    if (!runnerDispatched) {
      pendingSlotOverride = slotId;
      return true;
    }
    return false;
  }

  function runGuardAction(idx) {
    if (mode !== 'guard') return;
    if (idx === 0) {
      if (btnLeonida.disabled) return;
      btnLeonida.disabled = true;
      update(85, 'Inyectando Leonida desde ' + DATA_DIR + '/payloads/…', 'running');
      if (typeof guardCallbacks.onLeonida === 'function') {
        Promise.resolve(guardCallbacks.onLeonida()).then(function () {
          update(100, 'Leonida lanzado.', 'done');
        }, function (err) {
          btnLeonida.disabled = false;
          update(85, 'Error lanzando Leonida: ' + (err && err.message ? err.message : err), 'error');
        });
      } else if (dispatchSlotAction('ACTION:LEONIDA')) {
        update(92, 'Enviando ACTION:LEONIDA a vice_runner.elf (:9021)…', 'running');
      } else {
        btnLeonida.disabled = false;
        update(100, 'Reabre Vice Machine o usa Payload Manager para lanzar Leonida.', 'warn');
      }
    } else if (idx === 1) {
      if (btnLaunchGame.disabled) return;
      btnLaunchGame.disabled = true;
      update(95, 'Abriendo GTA VI (' + GAME_TITLE_ID + ')…', 'running');
      if (typeof guardCallbacks.onLaunchGame === 'function') {
        Promise.resolve(guardCallbacks.onLaunchGame(GAME_TITLE_ID)).then(function () {
          update(100, 'GTA VI (' + GAME_TITLE_ID + ') lanzado.', 'done');
        }, function (err) {
          btnLaunchGame.disabled = false;
          update(95, 'Error abriendo GTA VI: ' + (err && err.message ? err.message : err), 'error');
        });
      } else if (!dispatchSlotAction('ACTION:LAUNCH_GAME')) {
        btnLaunchGame.disabled = false;
        try { window.location.href = 'psgm:play?titleid=' + encodeURIComponent(GAME_TITLE_ID); } catch (e) { }
      }
    } else if (idx === 2) {
      if (btnRestartGame.disabled) return;
      btnRestartGame.disabled = true;
      update(90, 'Reiniciando GTA VI (' + GAME_TITLE_ID + ')…', 'running');
      if (typeof guardCallbacks.onRestartGame === 'function') {
        Promise.resolve(guardCallbacks.onRestartGame(GAME_TITLE_ID)).then(function () {
          update(100, 'GTA VI (' + GAME_TITLE_ID + ') reiniciado.', 'done');
        }, function (err) {
          btnRestartGame.disabled = false;
          update(90, 'Error reiniciando GTA VI: ' + (err && err.message ? err.message : err), 'error');
        });
      } else if (dispatchSlotAction('ACTION:RESTART_GAME')) {
        update(95, 'Enviando ACTION:RESTART_GAME a vice_runner.elf (:9021)…', 'running');
      } else {
        btnRestartGame.disabled = false;
        update(100, 'Reabre Vice Machine para reiniciar GTA VI.', 'warn');
      }
    } else if (idx === 3) {
      toggleLogs();
      if (typeof guardCallbacks.onReturnMenu === 'function') {
        guardCallbacks.onReturnMenu();
      }
    }
  }

  btnLeonida.onclick = function () { guardIdx = 0; renderGuardFocus(); runGuardAction(0); };
  btnLaunchGame.onclick = function () { guardIdx = 1; renderGuardFocus(); runGuardAction(1); };
  btnRestartGame.onclick = function () { guardIdx = 2; renderGuardFocus(); runGuardAction(2); };
  btnReturnMenu.onclick = function () { guardIdx = 3; renderGuardFocus(); runGuardAction(3); };

  // Keyboard support (for desktop testing + USB keyboard on PS5)
  window.addEventListener('keydown', function (ev) {
    var key = ev.key || '';
    if (key === 'l' || key === 'L') { toggleLogs(); return; }
    if (mode === 'select') {
      if (key === 'ArrowUp' || key === 'ArrowLeft') { ev.preventDefault(); selectProfile(selectedIdx - 1, true); }
      else if (key === 'ArrowDown' || key === 'ArrowRight') { ev.preventDefault(); selectProfile(selectedIdx + 1, true); }
      else if (key === 'Enter' || key === ' ') { ev.preventDefault(); commitProfile(); }
      else if (key === 'Escape') { ev.preventDefault(); togglePause(); }
    } else if (mode === 'guard') {
      if (key === 'ArrowLeft' || key === 'ArrowUp') {
        ev.preventDefault();
        guardIdx = (guardIdx - 1 + guardButtons.length) % guardButtons.length;
        renderGuardFocus();
      } else if (key === 'ArrowRight' || key === 'ArrowDown') {
        ev.preventDefault();
        guardIdx = (guardIdx + 1) % guardButtons.length;
        renderGuardFocus();
      } else if (key === 'Enter' || key === ' ') {
        ev.preventDefault();
        runGuardAction(guardIdx);
      }
    }
  });

  // DualSense Gamepad polling (standard W3C Gamepad mapping on PS5 WebKit).
  // Polls at 20 Hz via setInterval only during interactive states ('select' / 'guard')
  // so WebKit GC churn is minimized on cold boot and 0% CPU is spent during exploit/ELF handoff.
  var prevButtons = new Uint8Array(18);
  var prevStickX = 0;
  var prevStickY = 0;
  function buttonEdge(buttons, idx) {
    var now = (buttons[idx] && buttons[idx].pressed) ? 1 : 0;
    var edge = now && !prevButtons[idx];
    prevButtons[idx] = now;
    return edge;
  }
  function axisDir(val) {
    if (typeof val !== 'number') return 0;
    if (val < -0.6) return -1;
    if (val > 0.6) return 1;
    return 0;
  }
  function stopGamepad() {
    if (gamepadTimerId) {
      clearInterval(gamepadTimerId);
      gamepadTimerId = 0;
    }
  }
  function pollGamepad() {
    if (mode !== 'select' && mode !== 'guard') {
      stopGamepad();
      return;
    }
    try {
      var pads = navigator.getGamepads ? navigator.getGamepads() : null;
      var pad = pads && pads[0];
      if (pad && pad.buttons) {
        var b = pad.buttons;
        var ax = pad.axes || [];
        var sx = axisDir(ax[0]);
        var sy = axisDir(ax[1]);
        var stickLeft = sx < 0 && prevStickX >= 0;
        var stickRight = sx > 0 && prevStickX <= 0;
        var stickUp = sy < 0 && prevStickY >= 0;
        var stickDown = sy > 0 && prevStickY <= 0;
        prevStickX = sx;
        prevStickY = sy;

        var up = buttonEdge(b, 12) || buttonEdge(b, 4) || stickUp;      // D-Pad Up, L1, Left Stick Up
        var down = buttonEdge(b, 13) || buttonEdge(b, 5) || stickDown;  // D-Pad Down, R1, Left Stick Down
        var left = buttonEdge(b, 14) || stickLeft;                      // D-Pad Left, Left Stick Left
        var right = buttonEdge(b, 15) || stickRight;                    // D-Pad Right, Left Stick Right
        var cross = buttonEdge(b, 0);                                   // Cross
        var circle = buttonEdge(b, 1);                                  // Circle
        var triangle = buttonEdge(b, 3);                                // Triangle
        var l2 = buttonEdge(b, 6);                                      // L2
        var r2 = buttonEdge(b, 7);                                      // R2

        if (triangle) toggleLogs();
        if (mode === 'select') {
          if (up || left) selectProfile(selectedIdx - 1, true);
          else if (down || right) selectProfile(selectedIdx + 1, true);
          else if (l2) cycleCountdown(-1);
          else if (r2) cycleCountdown(1);
          else if (cross) commitProfile();
          else if (circle) togglePause();
        } else if (mode === 'guard') {
          if (up || left) {
            guardIdx = (guardIdx - 1 + guardButtons.length) % guardButtons.length;
            renderGuardFocus();
          } else if (down || right) {
            guardIdx = (guardIdx + 1) % guardButtons.length;
            renderGuardFocus();
          } else if (cross) {
            runGuardAction(guardIdx);
          }
        }
      }
    } catch (e) { }
  }
  function startGamepad() {
    if (gamepadTimerId) return;
    if (mode !== 'select' && mode !== 'guard') return;
    gamepadTimerId = setInterval(pollGamepad, 50);
  }
  window.addEventListener('gamepadconnected', startGamepad);
  startGamepad();

  // Patch VMCH_PROFILE_SLOT in-place inside vice-runner ELF ArrayBuffer with
  // the chosen profile (used directly by autoloader.js without extra Response copy).
  var SLOT_PREFIX = 'VMCH_PROFILE_SLOT:';
  var SLOT_TOTAL = 128;
  var SLOT_NEEDLE = new Uint8Array(SLOT_PREFIX.length);
  for (var n = 0; n < SLOT_PREFIX.length; n++) SLOT_NEEDLE[n] = SLOT_PREFIX.charCodeAt(n);

  function patchRunnerSlot(buffer, slotValue) {
    var bytes = new Uint8Array(buffer);
    var limit = bytes.length - SLOT_TOTAL;
    var found = -1;
    var pos = 0;
    while (pos <= limit) {
      pos = bytes.indexOf(SLOT_NEEDLE[0], pos);
      if (pos < 0 || pos > limit) break;
      var match = true;
      for (var j = 1; j < SLOT_NEEDLE.length; j++) {
        if (bytes[pos + j] !== SLOT_NEEDLE[j]) { match = false; break; }
      }
      if (match) { found = pos; break; }
      pos += 1;
    }
    if (found < 0) {
      el('div', null, output, '[VMCH] Aviso: VMCH_PROFILE_SLOT no encontrado; usando DEFAULT', 'log-line log-warn');
      return buffer;
    }
    var text = SLOT_PREFIX + String(slotValue || 'DEFAULT');
    var maxChars = SLOT_TOTAL - 1;
    for (var k = 0; k < SLOT_TOTAL; k++) {
      bytes[found + k] = k < text.length && k < maxChars ? (text.charCodeAt(k) & 0xff) : 0;
    }
    return buffer;
  }

  // Public runtime bridge consumed by payload runner
  window.ViceMachineUI = {
    dataDir: DATA_DIR,
    gameTitleId: GAME_TITLE_ID,
    profiles: PROFILES,
    getSelectedProfile: function () { return PROFILES[selectedIdx]; },
    waitForProfileSelection: function () {
      if (pendingSlotOverride) {
        var overrideId = pendingSlotOverride;
        pendingSlotOverride = null;
        runnerDispatched = true;
        return Promise.resolve({ id: overrideId, name: overrideId });
      }
      if (mode === 'launching') {
        runnerDispatched = true;
        return Promise.resolve(PROFILES[selectedIdx]);
      }
      return new Promise(function (resolve) { selectionResolve = resolve; });
    },
    patchRunnerSlot: patchRunnerSlot,
    enterWarmBootGuard: enterWarmBootGuard,
    setProgress: update
  };

  // Compatibility fallback ONLY for legacy callers passing ?slot=... on vice-runner ELF.
  if (typeof window.fetch === 'function') {
    var nativeFetch = window.fetch.bind(window);
    window.fetch = function (input, init) {
      var url = typeof input === 'string' ? input : (input && input.url) || '';
      if (/vice-runner(?:-[^/]*)?\.elf\?/.test(url)) {
        var slotMatch = /[?&]slot=([^&]+)/.exec(url);
        var cleanUrl = url.replace(/\?.*$/, '');
        var slotVal = slotMatch ? decodeURIComponent(slotMatch[1]) : 'DEFAULT';
        return nativeFetch(cleanUrl, init).then(function (resp) {
          if (!resp.ok) return resp;
          return resp.arrayBuffer().then(function (buf) {
            var patched = patchRunnerSlot(buf, slotVal);
            return new Response(patched, {
              status: resp.status,
              statusText: resp.statusText,
              headers: resp.headers
            });
          });
        });
      }
      return nativeFetch(input, init);
    };
  }

  function readLine(line) {
    var text = line.textContent || '';
    var error = /(?:^|\s)log-(?:error|minus)(?:\s|$)/.test(line.className);
    var summary = /queue finished: \d+\/\d+ completed, (\d+) failed/.exec(text);
    if (summary) {
      finished = true;
      if (Number(summary[1]) !== 0) {
        mode = 'error';
        stopGamepad();
        update(percent, 'Error en arranque. Revisa el log.', 'error');
      } else if (mode !== 'guard') {
        mode = 'done';
        stopGamepad();
        update(100, 'Runner activo — cargando cadena y cerrando al terminar…', 'done');
      }
      observer.disconnect();
      return;
    }
    if (/Warm session detected|already active on 127\.0\.0\.1:9021|already jailbroken \(uid 0\)/i.test(text)) {
      if (mode !== 'guard') {
        enterWarmBootGuard({
          canLeonida: true,
          telemetry: 'Detectado: ' + text.trim() + ' · kstuff/OnionHEN bloqueados'
        });
      }
      return;
    }
    if (error) {
      update(percent, 'Ocurrió un error. Revisa el log.', 'error');
      return;
    }
    if (finished || mode === 'guard') return;
    if (/Autoload: sent \d+ bytes/.test(text)) update(94, 'Payload enviado correctamente…');
    else if (/Staging and sending|Autoload: staging/i.test(text)) update(82, 'Enviando payloads desde ' + DATA_DIR + '/…');
    else if (/completed|Created bin thread|we are root/i.test(text)) update(68, 'Entorno listo en :9021…');
    else if (/userland ready/i.test(text)) update(35, 'Motor WebKit listo…');
  }

  var observer = new MutationObserver(function (records) {
    var changed = [];
    function remember(node) {
      if (node.nodeType !== 1) node = node.parentNode;
      while (node && node.parentNode !== output) node = node.parentNode;
      if (node && changed.indexOf(node) < 0) changed.push(node);
    }
    records.forEach(function (record) {
      if (record.target === output) {
        for (var i = 0; i < record.addedNodes.length; i++) remember(record.addedNodes[i]);
      } else remember(record.target);
    });
    changed.forEach(readLine);
    while (output.children.length > 20) output.removeChild(output.firstElementChild);
    wrapper.scrollTop = wrapper.scrollHeight;
  });
  observer.observe(output, {
    childList: true, subtree: true, attributes: true, attributeFilter: ['class']
  });

  renderSelection();
  update(12, 'Vice Machine listo — perfil: ' + PROFILES[selectedIdx].name);
  startCountdown();
})();
