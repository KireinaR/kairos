// Kairos site: the header logo, the clock trace and the terminal replay.
(function () {
  var reduce = window.matchMedia('(prefers-reduced-motion: reduce)').matches;

  // 0. Light / dark switch. The choice is kept for the next visit.
  var root = document.documentElement;
  document.querySelectorAll('.theme, .theme-row').forEach(function (b) {
    b.addEventListener('click', function () {
      var cur = root.getAttribute('data-theme') ||
        (window.matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light');
      var next = cur === 'dark' ? 'light' : 'dark';
      root.setAttribute('data-theme', next);
      try { localStorage.setItem('kairos-theme', next); } catch (e) {}
    });
  });

  // 0b. Mobile menu: the hamburger opens a full-screen panel with the
  //     links, the docs contents (on the docs page) and the download button.
  (function () {
    var btn = document.querySelector('.menu-btn'), d = document.getElementById('drawer');
    if (!btn || !d) return;
    var slot = d.querySelector('.drawer-toc'), toc = document.querySelector('.toc');
    if (slot && toc) slot.innerHTML = toc.innerHTML;
    function set(open) {
      btn.setAttribute('aria-expanded', open);
      btn.setAttribute('aria-label', open ? 'Close menu' : 'Open menu');
      document.body.classList.toggle('menu-open', open);
      if (open) { d.hidden = false; requestAnimationFrame(function () { d.classList.add('open'); }); }
      else { d.classList.remove('open'); setTimeout(function () { if (!d.classList.contains('open')) d.hidden = true; }, 300); }
    }
    btn.addEventListener('click', function () { set(btn.getAttribute('aria-expanded') !== 'true'); });
    d.addEventListener('click', function (e) { if (e.target.closest('a')) set(false); });
    document.addEventListener('keydown', function (e) { if (e.key === 'Escape') set(false); });
    window.matchMedia('(min-width: 761px)').addEventListener('change', function (m) { if (m.matches) set(false); });
  })();

  // 1. Header logo: the full wordmark at the top; scrolled down, the letters
  //    slide into the K and only the mark stays.
  var bar = document.getElementById('bar');
  var compact = false;
  function onScroll() {
    var c = window.scrollY > 48;
    if (c !== compact) { compact = c; bar.classList.toggle('compact', c); }
  }
  window.addEventListener('scroll', onScroll, { passive: true });
  onScroll();

  // 2a. Hover read-out for the trace: a vertical line, a dot on each line
  //     and a box with the values at that moment. Works with touch too.
  (function () {
    var fig = document.getElementById('trace');
    var raw = document.getElementById('trace-data');
    if (!fig || !raw) return;
    var D = JSON.parse(raw.textContent);
    var svg = fig.querySelector('svg'), hit = fig.querySelector('.hit');
    var plot = fig.querySelector('.plot');
    var vline = fig.querySelector('.vline'), tip = fig.querySelector('.tip');
    var dots = fig.querySelectorAll('.dot');
    function at(s, t) {
      for (var i = 1; i < s.length; i++) {
        if (t <= s[i][0]) {
          var a = s[i - 1], b = s[i], w = b[0] - a[0];
          return w > 0 ? a[1] + (b[1] - a[1]) * (t - a[0]) / w : b[1];
        }
      }
      return s[s.length - 1][1];
    }
    function sx(t) { return D.x0 + (D.x1 - D.x0) * t / D.tmax; }
    function sy(k, v) { var p = D.pan[k]; return p[1] - (p[1] - p[0]) * v / p[2]; }
    function phase(t) {
      if (t >= D.dend && t < D.kend) return 'Reply (Kairos still writing)';
      for (var i = 0; i < D.phases.length; i++) if (t < D.phases[i][1]) return D.phases[i][2];
      return 'Done';
    }
    function cell(cls, v, d, u) { return '<td class="' + cls + '">' + v.toFixed(d) + ' ' + u + '</td>'; }
    function show(evt) {
      var r = svg.getBoundingClientRect();
      var scale = 1000 / r.width;
      var vx = (evt.clientX - r.left) * scale;
      var t = Math.max(0, Math.min(D.tmax, (vx - D.x0) / (D.x1 - D.x0) * D.tmax));
      var X = sx(t), v = {};
      vline.setAttribute('x1', X); vline.setAttribute('x2', X);
      dots.forEach(function (d) {
        var key = d.getAttribute('data-s');
        v[key] = at(D.s[key], t);
        d.setAttribute('cx', X); d.setAttribute('cy', sy(key.split('_')[0], v[key]));
      });
      tip.innerHTML =
        '<div class="th"><span>' + t.toFixed(2) + ' s</span><span>' + phase(t) + '</span></div>' +
        '<table><tr class="hd"><td></td><td class="ck">Kairos</td><td class="cd">Driver</td></tr>' +
        '<tr><td>Clock</td>' + cell('ck', v.clk_k, 0, 'MHz') + cell('cd', v.clk_d, 0, 'MHz') + '</tr>' +
        '<tr><td>Power</td>' + cell('ck', v.pw_k, 1, 'W') + cell('cd', v.pw_d, 1, 'W') + '</tr>' +
        '<tr><td>Energy</td>' + cell('ck', v.en_k, 0, 'J') + cell('cd', v.en_d, 0, 'J') + '</tr></table>';
      var px = X / scale, w = tip.offsetWidth, left = px + 16;
      if (left + w > plot.clientWidth) left = px - w - 16;
      tip.style.left = Math.max(0, left) + 'px';
      tip.style.top = (sy('pw', 80) / scale) + 'px';
      fig.classList.add('hovering');
    }
    function hide() { fig.classList.remove('hovering'); }
    hit.addEventListener('pointermove', show);
    hit.addEventListener('pointerdown', show);
    hit.addEventListener('pointerleave', function (e) { if (e.pointerType === 'mouse') hide(); });
    document.addEventListener('pointerdown', function (e) { if (e.target !== hit) hide(); });
    window.__traceShow = show;
  })();

  if (reduce || !('IntersectionObserver' in window)) return;

  function whenSeen(el, fn) {
    var io = new IntersectionObserver(function (es) {
      es.forEach(function (e) { if (e.isIntersecting) { io.disconnect(); fn(); } });
    }, { threshold: 0.35 });
    io.observe(el);
  }

  // 2. The clock trace draws itself each time it comes into view, and
  //    resets when it has left the screen.
  var trace = document.getElementById('trace');
  if (trace) {
    trace.classList.add('armed');
    new IntersectionObserver(function (es) {
      es.forEach(function (e) {
        if (e.isIntersecting && e.intersectionRatio >= 0.4) {
          requestAnimationFrame(function () { trace.classList.add('play'); });
        } else if (!e.isIntersecting) {
          trace.classList.remove('play');
        }
      });
    }, { threshold: [0, 0.4] }).observe(trace);
  }

  // 3. Terminal replay: type the command, then show the lines one by one,
  //    pause, and start again.
  document.querySelectorAll('.replay').forEach(function (term) {
    var lines = Array.prototype.slice.call(term.querySelectorAll('.ln'));
    var typed = term.querySelector('.t-type');
    var full = typed ? typed.textContent : '';
    var caret = document.createElement('span');
    caret.className = 'caret';
    var timer = null;
    term.classList.add('armed');

    function reset() {
      lines.forEach(function (l) { l.classList.remove('on'); });
      if (typed) typed.textContent = '';
      lines[0].classList.add('on');
      lines[0].appendChild(caret);
      mark('1');
    }
    function type(i) {
      if (!typed || i > full.length) return setTimeout(function () { caret.remove(); show(1); }, 450);
      typed.textContent = full.slice(0, i);
      timer = setTimeout(function () { type(i + 1); }, 22 + Math.random() * 30);
    }
    var sec = term.closest('.run'), steps = sec ? sec.querySelectorAll('.steps li') : [];
    function mark(k) {
      if (!sec) return;
      sec.classList.add('playing');
      steps.forEach(function (li) { li.classList.toggle('on', li.getAttribute('data-step') === k); });
    }
    function show(n) {
      if (n >= lines.length) { timer = setTimeout(run, 5000); return; }
      lines[n].classList.add('on');
      if (lines[n].getAttribute('data-step')) mark(lines[n].getAttribute('data-step'));
      var t = lines[n].textContent;
      var wait = /^\s*\[\s*\d+\/\d+\]/.test(t) ? 260 : (t.trim() ? 70 : 40);
      timer = setTimeout(function () { show(n + 1); }, wait);
    }
    function run() { reset(); timer = setTimeout(function () { type(0); }, 600); }
    whenSeen(term, run);
  });
})();
