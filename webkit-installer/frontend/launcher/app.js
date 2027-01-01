// Vice Machine Launcher UI (VMCH00001 :18184) — Ultra-Light 5-Icon Minimalist Edition
// Author: @ThePajaXD (MIT License)
//
// Zero PNG bitmap decoding, pure inline SVG icons, 10 Hz gamepad polling (stopped on launch),
// no global fetch hook, and minimal DOM/log footprint to maximize PS5 WebKit RAM headroom.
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
      name: 'FSR4 Lite',
      tag: '120Hz · Base',
      desc: 'ViceFX FSR4 Lite (1080p→1440p, 120Hz, fg=0, Anti-Lag) → GTA VI',
      icon: [['path', { d: 'M12 3l2.2 6.8L21 12l-6.8 2.2L12 21l-2.2-6.8L3 12l6.8-2.2z' }]]
    },
    {
      id: '02_vicetuner_40fps.txt',
      name: '40 FPS',
      tag: '120Hz · 936p',
      desc: 'ViceTuner nativo (1664×936, 40 FPS, 120Hz LFC, fg=0) → GTA VI',
      icon: [
        ['path', { d: 'M4 17a8 8 0 1 1 16 0' }],
        ['path', { d: 'M12 17l4.2-4.8' }],
        ['circle', { cx: '12', cy: '17', r: '1.2' }]
      ]
    },
    {
      id: '03_vicefx_leonida.txt',
      name: 'Leonida',
      tag: 'FSR4 + Mod',
      desc: 'ViceFX FSR4 Lite (120Hz, fg=0) + @leonida auto-detect → GTA VI',
      icon: [
        ['path', { d: 'M4 7h3M11 7h9M4 12h9M17 12h3M4 17h5M13 17h7' }],
        ['circle', { cx: '9', cy: '7', r: '2' }],
        ['circle', { cx: '15', cy: '12', r: '2' }],
        ['circle', { cx: '11', cy: '17', r: '2' }]
      ]
    },
    {
      id: '04_orbis_clean.txt',
      name: 'Orbis OS',
      tag: 'Limpio',
      desc: 'ftpsrv → kstuff → OnionHEN → ps5debug-NG → vrr-on → pldmgr (vuelve al Home)',
      icon: [
        ['rect', { x: '4', y: '4', width: '6.5', height: '6.5', rx: '1.5' }],
        ['rect', { x: '13.5', y: '4', width: '6.5', height: '6.5', rx: '1.5' }],
        ['rect', { x: '4', y: '13.5', width: '6.5', height: '6.5', rx: '1.5' }],
        ['rect', { x: '13.5', y: '13.5', width: '6.5', height: '6.5', rx: '1.5' }]
      ]
    },
    {
      id: '05_fsr4_g29_wheel.txt',
      name: 'Conducción',
      tag: 'G29 · FFB',
      desc: 'FSR4 Lite + G29 FFB 100Hz (24 clases GTA VI, embrague R1, cockpit :26452) → GTA VI',
      icon: [
        ['circle', { cx: '12', cy: '12', r: '9' }],
        ['circle', { cx: '12', cy: '12', r: '2.2' }],
        ['path', { d: 'M3.5 11.5h6.3M14.2 11.5h6.3M12 14.2V21' }]
      ]
    },
    {
      id: '06_qssr_experimental.txt',
      name: 'QSSR',
      tag: 'Exp · Base',
      desc: 'VI.QSSR experimental (1080p→1440p, sin ViceFX, requiere tu PRX en /data/VI-QSSR/) → GTA VI',
      icon: [
        ['polygon', { points: '12 3 21 8 12 13 3 8 12 3' }],
        ['polyline', { points: '3 13 12 18 21 13' }],
        ['polyline', { points: '3 17.5 12 22 21 17.5' }]
      ]
    }
  ];

  var SVG_NS = 'http://www.w3.org/2000/svg';
  function el(tag, id, parent, text, className) {
    var node = document.createElement(tag);
    if (id) node.id = id;
    if (className) node.className = className;
    if (text) node.textContent = text;
    if (parent) parent.appendChild(node);
    return node;
  }

  function makeSvg(viewBox, specs, id, className, strokeMode) {
    var svg = document.createElementNS(SVG_NS, 'svg');
    if (id) svg.setAttribute('id', id);
    if (className) svg.setAttribute('class', className);
    svg.setAttribute('viewBox', viewBox);
    svg.setAttribute('aria-hidden', 'true');
    if (strokeMode) {
      svg.setAttribute('fill', 'none');
      svg.setAttribute('stroke', 'currentColor');
      svg.setAttribute('stroke-width', '1.75');
      svg.setAttribute('stroke-linecap', 'round');
      svg.setAttribute('stroke-linejoin', 'round');
    }
    for (var i = 0; i < specs.length; i++) {
      var shape = document.createElementNS(SVG_NS, specs[i][0]);
      var attrs = specs[i][1];
      for (var k in attrs) shape.setAttribute(k, String(attrs[k]));
      svg.appendChild(shape);
    }
    return svg;
  }

  var loader = el('main', 'loader', document.body);

  // Header — pure inline SVG monogram (zero PNG decode / zero bitmap RAM)
  var brandBar = el('header', 'brandBar', loader);
  var brandLeft = el('div', null, brandBar, null, 'brand-left');
  brandLeft.appendChild(makeSvg('0 0 1200 1200', [
    ['rect', { width: 1200, height: 1200, fill: '#000000' }],
    ['polygon', { points: '240,300 355,300 480,685 605,300 720,300 535,840 425,840', fill: '#ffffff' }],
    ['rect', { x: 775, y: 300, width: 120, height: 540, fill: '#ffffff' }],
    ['rect', { x: 240, y: 905, width: 655, height: 32, rx: 16, fill: '#ffffff' }]
  ], 'brandLogo', null, false));

  var brandText = el('div', null, brandLeft);
  var titleRow = el('div', 'brandTitle', brandText, 'Vice Machine');
  el('span', null, titleRow, PAGE.version ? 'v' + PAGE.version : 'BETA', 'beta-pill');
  el('div', 'brandMeta', brandText, 'VMCH00001 · :18184 · ' + DATA_DIR + '/');

  // 5-Icon Minimalist Profile Grid
  var profileSection = el('section', 'profileSection', loader);
  var sectionHead = el('div', null, profileSection, null, 'section-head');
  el('span', null, sectionHead, 'Perfiles (' + GAME_TITLE_ID + ')');
  var countdownBadge = el('span', 'countdownBadge', sectionHead, 'Arranque en ' + DEFAULT_COUNTDOWN + 's');
  var profileGrid = el('div', 'profileGrid', profileSection);
  var profileSummary = el('div', 'profileSummary', profileSection, '');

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
    var btn = el('button', null, profileGrid, null, 'profile-tile');
    btn.type = 'button';
    btn.appendChild(makeSvg('0 0 24 24', profile.icon, null, 'tile-icon', true));
    el('span', null, btn, profile.name, 'tile-name');
    el('span', null, btn, profile.tag, 'tile-tag');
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
    'kstuff/OnionHEN bloqueados · Ruta: ' + DATA_DIR + '/payloads/ · ' + GAME_TITLE_ID);
  var guardActions = el('div', 'guardActions', guardPanel);
  var btnLeonida = el('button', 'btnLeonida', guardActions, 'Lanzar solo Leonida', 'guard-btn primary');
  var btnLaunchGame = el('button', 'btnLaunchGame', guardActions, 'Abrir GTA VI (' + GAME_TITLE_ID + ')', 'guard-btn');
  var btnRestartGame = el('button', 'btnRestartGame', guardActions, 'Reiniciar GTA VI', 'guard-btn');
  var btnPldmgr = el('button', 'btnPldmgr', guardActions, 'Lanzar pldmgr', 'guard-btn');
  var btnReturnMenu = el('button', 'btnReturnMenu', guardActions, 'Logs', 'guard-btn');
  var guardButtons = [btnLeonida, btnLaunchGame, btnRestartGame, btnPldmgr, btnReturnMenu];
  for (var gb = 0; gb < guardButtons.length; gb++) guardButtons[gb].type = 'button';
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
  el('span', null, hints, '←/→ · L1/R1: Perfil');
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
      var cls = 'profile-tile';
      if (i === selectedIdx) cls += ' selected';
      if (mode === 'launching' && i === selectedIdx) cls += ' launching';
      profileCards[i].className = cls;
    }
    profileSummary.textContent = PROFILES[selectedIdx].desc;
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
      countdownBadge.textContent = 'Pausado · X para lanzar';
    } else {
      countdownBadge.className = '';
      countdownBadge.textContent = 'Arranque en ' + remaining + 's';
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
    update(Math.max(percent, 10), 'Perfil: ' + PROFILES[selectedIdx].name);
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
    update(24, 'Lanzando ' + chosen.name + ' (' + chosen.id + ')…', 'running');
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
      onPldmgr: incoming.onPldmgr || prevCallbacks.onPldmgr,
      onReturnMenu: incoming.onReturnMenu || prevCallbacks.onReturnMenu
    };
    if (incoming.message) guardText.textContent = incoming.message;
    if (incoming.telemetry) guardTelemetry.textContent = incoming.telemetry;
    btnLeonida.disabled = incoming.canLeonida === false;
    guardIdx = btnLeonida.disabled ? 1 : 0;
    renderGuardFocus();
    update(100, 'Arranque en caliente detectado — kstuff y OnionHEN bloqueados.', 'warn');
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
        update(92, 'Enviando ACTION:LEONIDA…', 'running');
      } else {
        btnLeonida.disabled = false;
        update(100, 'Reabre Vice Machine o usa Payload Manager.', 'warn');
      }
    } else if (idx === 1) {
      if (btnLaunchGame.disabled) return;
      btnLaunchGame.disabled = true;
      update(95, 'Abriendo GTA VI (' + GAME_TITLE_ID + ')…', 'running');
      if (typeof guardCallbacks.onLaunchGame === 'function') {
        Promise.resolve(guardCallbacks.onLaunchGame(GAME_TITLE_ID)).then(function () {
          update(100, 'GTA VI lanzado.', 'done');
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
          update(100, 'GTA VI reiniciado.', 'done');
        }, function (err) {
          btnRestartGame.disabled = false;
          update(90, 'Error reiniciando GTA VI: ' + (err && err.message ? err.message : err), 'error');
        });
      } else if (dispatchSlotAction('ACTION:RESTART_GAME')) {
        update(95, 'Enviando ACTION:RESTART_GAME…', 'running');
      } else {
        btnRestartGame.disabled = false;
        update(100, 'Reabre Vice Machine para reiniciar GTA VI.', 'warn');
      }
    } else if (idx === 3) {
      if (btnPldmgr.disabled) return;
      btnPldmgr.disabled = true;
      update(92, 'Inyectando Payload Manager (pldmgr)…', 'running');
      if (typeof guardCallbacks.onPldmgr === 'function') {
        Promise.resolve(guardCallbacks.onPldmgr()).then(function () {
          update(100, 'pldmgr activo (:8084).', 'done');
        }, function (err) {
          btnPldmgr.disabled = false;
          update(92, 'Error lanzando pldmgr: ' + (err && err.message ? err.message : err), 'error');
        });
      } else if (dispatchSlotAction('ACTION:PLDMGR')) {
        update(95, 'Enviando ACTION:PLDMGR…', 'running');
      } else {
        btnPldmgr.disabled = false;
        update(100, 'Reabre Vice Machine para lanzar pldmgr.', 'warn');
      }
    } else if (idx === 4) {
      toggleLogs();
      if (typeof guardCallbacks.onReturnMenu === 'function') {
        guardCallbacks.onReturnMenu();
      }
    }
  }

  btnLeonida.onclick = function () { guardIdx = 0; renderGuardFocus(); runGuardAction(0); };
  btnLaunchGame.onclick = function () { guardIdx = 1; renderGuardFocus(); runGuardAction(1); };
  btnRestartGame.onclick = function () { guardIdx = 2; renderGuardFocus(); runGuardAction(2); };
  btnPldmgr.onclick = function () { guardIdx = 3; renderGuardFocus(); runGuardAction(3); };
  btnReturnMenu.onclick = function () { guardIdx = 4; renderGuardFocus(); runGuardAction(4); };

  window.addEventListener('keydown', function (ev) {
    var key = ev.key || '';
    if (key === 'l' || key === 'L') { toggleLogs(); return; }
    if (mode === 'select') {
      if (key === 'ArrowLeft' || key === 'ArrowUp') { ev.preventDefault(); selectProfile(selectedIdx - 1, true); }
      else if (key === 'ArrowRight' || key === 'ArrowDown') { ev.preventDefault(); selectProfile(selectedIdx + 1, true); }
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

  // DualSense Gamepad polling at 10 Hz (100 ms) only during interactive states ('select' / 'guard').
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

        var prev = buttonEdge(b, 14) || buttonEdge(b, 12) || buttonEdge(b, 4) || stickLeft || stickUp;
        var next = buttonEdge(b, 15) || buttonEdge(b, 13) || buttonEdge(b, 5) || stickRight || stickDown;
        var cross = buttonEdge(b, 0);
        var circle = buttonEdge(b, 1);
        var triangle = buttonEdge(b, 3);
        var l2 = buttonEdge(b, 6);
        var r2 = buttonEdge(b, 7);

        if (triangle) toggleLogs();
        if (mode === 'select') {
          if (prev) selectProfile(selectedIdx - 1, true);
          else if (next) selectProfile(selectedIdx + 1, true);
          else if (l2) cycleCountdown(-1);
          else if (r2) cycleCountdown(1);
          else if (cross) commitProfile();
          else if (circle) togglePause();
        } else if (mode === 'guard') {
          if (prev) {
            guardIdx = (guardIdx - 1 + guardButtons.length) % guardButtons.length;
            renderGuardFocus();
          } else if (next) {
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
    if (gamepadTimerId || (mode !== 'select' && mode !== 'guard')) return;
    gamepadTimerId = setInterval(pollGamepad, 100);
  }
  window.addEventListener('gamepadconnected', startGamepad);
  window.addEventListener('pagehide', function () {
    stopCountdown();
    stopGamepad();
  });
  document.addEventListener('visibilitychange', function () {
    if (document.hidden) {
      stopCountdown();
      stopGamepad();
    } else if (mode === 'select' || mode === 'guard') {
      startGamepad();
      if (mode === 'select' && !paused) startCountdown();
    }
  });
  startGamepad();

  // Patch VMCH_PROFILE_SLOT in-place inside vice-runner ELF ArrayBuffer (zero extra copies).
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
    if (found < 0) return buffer;
    var text = SLOT_PREFIX + String(slotValue || 'DEFAULT');
    var maxChars = SLOT_TOTAL - 1;
    for (var k = 0; k < SLOT_TOTAL; k++) {
      bytes[found + k] = k < text.length && k < maxChars ? (text.charCodeAt(k) & 0xff) : 0;
    }
    return buffer;
  }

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
        update(100, 'Runner activo — cargando cadena…', 'done');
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
    if (/Autoload: sent \d+ bytes/.test(text)) update(94, 'Payload enviado…');
    else if (/Staging and sending|Autoload: staging/i.test(text)) update(82, 'Enviando payloads…');
    else if (/completed|Created bin thread|we are root/i.test(text)) update(68, 'Entorno listo en :9021…');
    else if (/userland ready/i.test(text)) update(35, 'Motor listo…');
  }

  var observer = new MutationObserver(function (records) {
    var changed = [];
    function remember(node) {
      if (node.nodeType !== 1) node = node.parentNode;
      while (node && node.parentNode !== output) node = node.parentNode;
      if (node && changed.indexOf(node) < 0) changed.push(node);
    }
    for (var r = 0; r < records.length; r++) {
      var rec = records[r];
      if (rec.target === output) {
        for (var i = 0; i < rec.addedNodes.length; i++) remember(rec.addedNodes[i]);
      } else remember(rec.target);
    }
    for (var c = 0; c < changed.length; c++) readLine(changed[c]);
    while (output.children.length > 8) output.removeChild(output.firstElementChild);
    if (loader.className.indexOf('show-log') >= 0) wrapper.scrollTop = wrapper.scrollHeight;
  });
  observer.observe(output, {
    childList: true, subtree: true, attributes: true, attributeFilter: ['class']
  });

  renderSelection();
  update(12, 'Listo — ' + PROFILES[selectedIdx].name);
  startCountdown();
})();
