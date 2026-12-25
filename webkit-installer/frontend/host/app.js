// Vice Machine PC Setup Host UI — installs ViceMachine_WebKit.elf via User's Guide.
// Author: @ThePajaXD (MIT License)
(function () {
  'use strict';
  var output = document.getElementById('console');
  if (!output || document.getElementById('loader')) return;

  function el(tag, id, parent, text) {
    var node = document.createElement(tag);
    if (id) node.id = id;
    if (text) node.textContent = text;
    if (parent) parent.appendChild(node);
    return node;
  }

  var loader = el('main', 'loader', document.body);
  var brandBar = el('header', 'brandBar', loader);
  var svgNS = 'http://www.w3.org/2000/svg';
  var svg = document.createElementNS(svgNS, 'svg');
  svg.setAttribute('id', 'brandLogo');
  svg.setAttribute('viewBox', '0 0 1200 1200');
  svg.setAttribute('aria-hidden', 'true');
  [
    ['rect', { width: 1200, height: 1200, rx: 220, fill: '#0b0816' }],
    ['rect', { x: 84, y: 84, width: 1032, height: 1032, rx: 164, fill: 'none', stroke: '#ff2a85', 'stroke-width': 28 }],
    ['polygon', { points: '220,310 335,310 465,680 595,310 710,310 520,810 410,810', fill: '#f7f4ff' }],
    ['polygon', { points: '625,810 625,310 720,310 805,540 890,310 985,310 985,810 895,810 895,495 805,715 715,495 715,810', fill: '#00f0ff' }],
    ['rect', { x: 220, y: 882, width: 765, height: 38, rx: 19, fill: '#ff2a85' }]
  ].forEach(function (spec) {
    var shape = document.createElementNS(svgNS, spec[0]);
    for (var k in spec[1]) shape.setAttribute(k, String(spec[1][k]));
    svg.appendChild(shape);
  });
  brandBar.appendChild(svg);

  var brandText = el('div', null, brandBar);
  el('div', 'brandTitle', brandText, 'Vice Machine Beta — PC Setup Host');
  el('div', 'brandSub', brandText, 'Instalando VMCH00001 (:18184) vía Guía del Usuario');

  var progress = el('div', 'progressContainer', loader);
  var track = el('div', 'progressTrack', progress);
  var bar = el('div', 'progressBar', track);
  var label = el('div', 'progressLabel', progress);

  var wrapper = el('div', 'logWrapper', loader);
  wrapper.appendChild(output);

  var config = window.VMCH_PAGE || {};
  var footer = el('footer', 'footer', document.body);
  el('div', 'buildInfo', footer, 'Vice Machine Host' +
    (config.version ? ' v' + config.version : '') +
    (config.buildTime ? ' · ' + config.buildTime : ''));
  el('div', 'sourceInfo', footer, '@ThePajaXD (MIT) · VMCH00001 :18184');

  var percent = 0;
  var finished = false;
  var sent = false;

  function update(next, message, state) {
    percent = Math.max(percent, next);
    bar.style.width = percent + '%';
    label.textContent = message;
    progress.setAttribute('data-state', state || 'running');
  }
  update(5, 'Iniciando instalador Vice Machine…');

  function readLine(line) {
    var text = line.textContent || '';
    var error = /(?:^|\s)log-(?:error|minus)(?:\s|$)/.test(line.className);
    var summary = /queue finished: \d+\/\d+ completed, (\d+) failed/.exec(text);
    if (summary) {
      finished = true;
      if (Number(summary[1]) !== 0) update(percent, 'Instalación fallida. Revisa el log.', 'error');
      else update(100, sent ? 'Instalador lanzado — sigue el progreso en :18184.' : 'Listo.', 'done');
      return;
    }
    if (error) { update(percent, 'Error en instalación. Revisa el log.', 'error'); return; }
    if (finished) return;
    if (/Autoload: sent \d+ bytes/.test(text)) { sent = true; update(98, 'Abriendo instalador offline en :18184…'); }
    else if (/Staging and sending|Autoload: staging/i.test(text)) update(90, 'Enviando ViceMachine_WebKit.elf…');
    else if (/completed|we are root/i.test(text)) update(75, 'Servicio local listo…');
    else if (/userland ready/i.test(text)) update(30, 'Motor WebKit listo…');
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
    while (output.children.length > 60) output.removeChild(output.firstElementChild);
    wrapper.scrollTop = wrapper.scrollHeight;
  });
  observer.observe(output, {
    childList: true, subtree: true, characterData: true, attributes: true, attributeFilter: ['class']
  });
})();
