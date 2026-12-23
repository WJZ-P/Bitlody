// The page works without this file, except for the step grid. No libraries, nothing is sent anywhere; the only
// request goes to GitHub, to find the newest download.
(() => {
  'use strict';
  const $ = id => document.getElementById(id);
  const words = JSON.parse($('words').textContent);
  const calmMotion = matchMedia('(prefers-reduced-motion: reduce)');
  const say = (text, values) => text.replace(/\{(\w+)\}/g, (_, key) => values[key]);

  // ---- language
  $('language').addEventListener('change', event => {
    const option = event.target.selectedOptions[0];
    try { localStorage.setItem('language', option.value); } catch { /* private window: just go there */ }
    location.href = option.dataset.href + location.hash;
  });

  // ---- step grid
  const STEPS = 16, BPM = 112;
  const colours = { kick: '#e99a8b', snare: '#e798b9', hat: '#9da5eb', bass: '#eab27d', lead: '#95d19b' };
  const names = Object.keys(colours);
  const pattern = lines => Object.fromEntries(names.map((name, i) => [name, [...lines[i]].map(c => c === 'x')]));
  const ideas = {
    start: pattern(['x-------x-x-----', '----x-------x---', 'x-x-x-x-x-x-x-x-', 'x--x--x-x--x--x-', 'x-----x---x-----']),
    busy: { kick: 'x--x----x-x--x--', snare: '----x--x----x-xx', hat: 'xxxxxxxxxxxxxxxx' },
    tune: { lead: 'x-xx-xx-x-xx-xx-' },
    calm: { kick: 'x-------x-------', snare: '------------x---', hat: '--x---x---x---x-', bass: 'x-------x-------', lead: 'x-----x-----x---' },
  };
  const bassNotes = [45, 45, 45, 45, 45, 45, 45, 45, 41, 41, 41, 41, 43, 43, 43, 43];
  const leadNotes = [69, 72, 76, 74, 72, 74, 72, 69, 77, 76, 72, 69, 74, 71, 74, 79];

  let song = ideas.start, offer = null, undo = null;
  const cells = {};
  for (const name of names) {
    const row = document.createElement('div');
    row.className = 'row';
    row.style.setProperty('--c', colours[name]);
    const label = document.createElement('span');
    label.textContent = words.rows[name];
    row.append(label);
    cells[name] = Array.from({ length: STEPS }, (_, step) => {
      const cell = document.createElement('button');
      cell.type = 'button';
      cell.className = 'cell';
      cell.tabIndex = name === names[0] && step === 0 ? 0 : -1;
      cell.dataset.row = name;
      cell.dataset.step = step;
      cell.setAttribute('aria-label', say(words.demo.cell, { row: words.rows[name], step: step + 1 }));
      row.append(cell);
      return cell;
    });
    $('grid').append(row);
  }

  const copyOf = from => Object.fromEntries(names.map(name => [name, [...from[name]]]));
  const show = () => {
    for (const name of names) cells[name].forEach((cell, step) => {
      const now = song[name][step], then = offer ? offer[name][step] : now;
      cell.setAttribute('aria-pressed', now && then);
      cell.classList.toggle('added', !now && then);
      cell.classList.toggle('removed', now && !then);
    });
    document.querySelector('.answer').hidden = !offer;
    document.querySelector('.after').hidden = !!offer || !undo;
  };
  const tell = text => { $('said').textContent = text; };

  // A click throws off a few square pixels, as the buttons of the application do.
  const burst = cell => {
    if (calmMotion.matches) return;
    for (let i = 0; i < 6; i++) {
      const bit = document.createElement('i');
      bit.className = 'bit';
      bit.style.left = 'calc(50% - 2px)';
      bit.style.top = 'calc(50% - 2px)';
      cell.append(bit);
      const angle = (i + Math.random() * .6) / 6 * Math.PI * 2, far = 18 + Math.random() * 12;
      const x = Math.round(Math.cos(angle) * far / 5) * 5, y = Math.round(Math.sin(angle) * far / 5) * 5;
      bit.animate([{ transform: 'none', opacity: 1 }, { transform: `translate(${x}px,${y}px)`, opacity: 0 }],
        { duration: 340, easing: 'cubic-bezier(.2,.8,.4,1)' }).onfinish = () => bit.remove();
    }
  };

  let painting = null;
  const paint = cell => {
    const { row, step } = cell.dataset;
    if (offer) { offer = null; tell(words.demo.rejected); }
    undo = null;
    if (song[row][step] !== painting) {
      song = copyOf(song);
      song[row][step] = painting;
      if (painting) { burst(cell); if (!playing) sound(row, +step, audio().currentTime + .01); }
    }
    show();
  };
  const grid = $('grid');
  const cellOf = target => target instanceof Element ? target.closest('.cell') : null;
  grid.addEventListener('pointerdown', event => {
    const cell = cellOf(event.target);
    if (!cell || event.button || event.pointerType === 'touch') return;
    painting = !song[cell.dataset.row][cell.dataset.step];
    paint(cell);
  });
  addEventListener('pointermove', event => {
    if (painting === null || !event.buttons) return;
    const cell = cellOf(document.elementFromPoint(event.clientX, event.clientY));
    if (cell && song[cell.dataset.row][cell.dataset.step] !== painting) paint(cell);
  });
  addEventListener('pointerup', () => { painting = null; });
  // Fingers and keys arrive as clicks; the mouse was handled above.
  let mouse = false;
  grid.addEventListener('pointerdown', event => { mouse = event.pointerType !== 'touch'; }, true);
  grid.addEventListener('click', event => {
    const cell = cellOf(event.target);
    if (!cell || (mouse && event.detail)) return;
    painting = !song[cell.dataset.row][cell.dataset.step];
    paint(cell);
    painting = null;
  });
  grid.addEventListener('keydown', event => {
    const cell = cellOf(event.target);
    const move = { ArrowLeft: [0, -1], ArrowRight: [0, 1], ArrowUp: [-1, 0], ArrowDown: [1, 0] }[event.key];
    if (!cell || !move) return;
    event.preventDefault();
    const row = (names.indexOf(cell.dataset.row) + move[0] + names.length) % names.length;
    const next = cells[names[row]][(+cell.dataset.step + move[1] + STEPS) % STEPS];
    cell.tabIndex = -1;
    next.tabIndex = 0;
    next.focus();
  });

  for (const chip of document.querySelectorAll('[data-idea]')) chip.addEventListener('click', () => {
    const next = copyOf(song), wanted = ideas[chip.dataset.idea];
    for (const name in wanted) next[name] = [...wanted[name]].map(c => c === 'x');
    let added = 0, removed = 0;
    for (const name of names) next[name].forEach((on, i) => { if (on && !song[name][i]) added++; if (!on && song[name][i]) removed++; });
    offer = added || removed ? next : null;
    undo = null;
    tell(offer ? say(words.demo.offered, { added, removed }) : words.demo.same);
    show();
    if (offer && !playing) start();
  });
  $('accept').addEventListener('click', () => { undo = song; song = offer; offer = null; tell(words.demo.accepted); show(); $('undo').focus({ preventScroll: true }); mood('happy', 1200); });
  $('reject').addEventListener('click', () => { offer = null; tell(words.demo.rejected); show(); $('play').focus({ preventScroll: true }); });
  $('undo').addEventListener('click', () => { song = undo; undo = null; tell(words.demo.undone); show(); $('play').focus({ preventScroll: true }); });

  // ---- sound
  let context = null, out = null, noise = null;
  const audio = () => {
    if (!context) {
      context = new (window.AudioContext || window.webkitAudioContext)();
      out = context.createDynamicsCompressor();
      const level = context.createGain();
      level.gain.value = .5;
      out.connect(level).connect(context.destination);
      noise = context.createBuffer(1, context.sampleRate / 2, context.sampleRate);
      const data = noise.getChannelData(0);
      for (let i = 0; i < data.length; i++) data[i] = Math.random() * 2 - 1;
    }
    if (context.state === 'suspended') context.resume();
    return context;
  };
  const envelope = (time, peak, length) => {
    const gain = context.createGain();
    gain.gain.setValueAtTime(.0001, time);
    gain.gain.exponentialRampToValueAtTime(peak, time + .004);
    gain.gain.exponentialRampToValueAtTime(.0001, time + length);
    return gain;
  };
  const tone = (time, type, from, to, peak, length, cutoff) => {
    const wave = context.createOscillator();
    wave.type = type;
    wave.frequency.setValueAtTime(from, time);
    if (to !== from) wave.frequency.exponentialRampToValueAtTime(to, time + .09);
    let node = wave;
    if (cutoff) {
      const filter = context.createBiquadFilter();
      filter.frequency.setValueAtTime(cutoff, time);
      filter.frequency.exponentialRampToValueAtTime(cutoff / 3, time + length);
      node = wave.connect(filter);
    }
    node.connect(envelope(time, peak, length)).connect(out);
    wave.start(time);
    wave.stop(time + length + .02);
  };
  const hiss = (time, type, frequency, peak, length) => {
    const source = context.createBufferSource(), filter = context.createBiquadFilter();
    source.buffer = noise;
    filter.type = type;
    filter.frequency.value = frequency;
    source.connect(filter).connect(envelope(time, peak, length)).connect(out);
    source.start(time);
    source.stop(time + length + .02);
  };
  const pitch = note => 440 * 2 ** ((note - 69) / 12);
  function sound(row, step, time) {
    audio();
    if (row === 'kick') tone(time, 'sine', 150, 48, .95, .3);
    if (row === 'snare') { hiss(time, 'bandpass', 1900, .6, .17); tone(time, 'triangle', 210, 160, .3, .1); }
    if (row === 'hat') hiss(time, 'highpass', 8200, step % 4 === 2 ? .2 : .11, .05);
    if (row === 'bass') tone(time, 'sawtooth', pitch(bassNotes[step] - 12), pitch(bassNotes[step] - 12), .4, .24, 900);
    if (row === 'lead') { tone(time, 'square', pitch(leadNotes[step]), pitch(leadNotes[step]), .13, .26, 4200); tone(time + .27, 'square', pitch(leadNotes[step]), pitch(leadNotes[step]), .035, .2, 2600); }
  }

  let playing = false, timer = 0, step = 0, nextTime = 0, queue = [], shown = -1;
  const length = 60 / BPM / 4;
  const schedule = () => {
    // After a pause of the timers (hidden tab) go on from now instead of playing everything that was missed.
    if (nextTime < context.currentTime) nextTime = context.currentTime + .02;
    while (nextTime < context.currentTime + .14) {
      const heard = offer || song;
      for (const name of names) if (heard[name][step]) sound(name, step, nextTime);
      queue.push({ step, time: nextTime });
      nextTime += length * (step % 2 ? .94 : 1.06);
      step = (step + 1) % STEPS;
    }
  };
  const mark = now => {
    for (const name of names) {
      if (shown >= 0) cells[name][shown].classList.remove('now', 'hit');
      if (now >= 0) cells[name][now].classList.add('now', ...((offer || song)[name][now] ? ['hit'] : []));
    }
    shown = now;
    if (now >= 0) $('step').textContent = `${(now >> 2) + 1}.${(now & 3) + 1}`;
  };
  const follow = () => {
    if (!playing) return;
    let now = shown;
    while (queue.length && queue[0].time <= context.currentTime) now = queue.shift().step;
    if (now !== shown) { mark(now); if (now % 2 === 0) dance(now); }
    requestAnimationFrame(follow);
  };
  function start() {
    audio();
    playing = true; step = 0; queue = []; nextTime = context.currentTime + .06;
    schedule();
    timer = setInterval(schedule, 40);
    $('play').setAttribute('aria-label', words.demo.stop);
    $('play').setAttribute('aria-pressed', true);
    requestAnimationFrame(follow);
  }
  function stop() {
    playing = false;
    clearInterval(timer);
    mark(-1);
    $('step').textContent = '1.1';
    $('play').setAttribute('aria-label', words.demo.play);
    $('play').setAttribute('aria-pressed', false);
    rest();
  }
  $('play').addEventListener('click', () => playing ? stop() : start());

  // ---- the cat: frames in img/cat.png are idle 0-2, listening 3-5, working 6-8, happy 9-10, sleeping 11-13
  const frame = index => { $('cat').style.backgroundPositionX = `${-72 * index}px`; };
  let happyUntil = 0;
  const mood = (name, time) => { happyUntil = performance.now() + time; if (!playing) { frame(9); setTimeout(rest, time); } };
  const dance = now => {
    if (calmMotion.matches) return;
    frame(performance.now() < happyUntil || offer ? 9 + (now / 2) % 2 : [3, 4][(now / 2) % 2]);
  };
  function rest() { if (!playing) frame(0); }
  setInterval(() => {
    if (playing || document.hidden || calmMotion.matches || performance.now() < happyUntil) return;
    frame(1);
    setTimeout(rest, 140);
  }, 3800);

  // ---- pictures
  const tabs = [...document.querySelectorAll('[role=tab]')];
  const choose = tab => {
    for (const other of tabs) { other.setAttribute('aria-selected', other === tab); other.tabIndex = other === tab ? 0 : -1; }
    const image = $('shot-image'), path = image.getAttribute('src').replace(/[^/]*$/, '') + `${tab.dataset.shot}-${document.body.dataset.shots}`;
    const text = words.look[`${tab.dataset.shot}_text`];
    image.classList.add('loading');
    image.onload = image.onerror = () => image.classList.remove('loading');
    image.srcset = `${path}-small.webp 960w, ${path}.webp 1920w`;
    image.src = `${path}.webp`;
    image.alt = $('shot-text').textContent = text;
    $('shot-link').href = `${path}.webp`;
    $('shot').setAttribute('aria-labelledby', tab.id);
  };
  tabs.forEach((tab, i) => {
    tab.addEventListener('click', () => choose(tab));
    tab.addEventListener('keydown', event => {
      const by = { ArrowRight: 1, ArrowLeft: -1 }[event.key];
      if (!by) return;
      const next = tabs[(i + by + tabs.length) % tabs.length];
      next.focus();
      choose(next);
    });
  });

  // ---- copy
  $('copy').addEventListener('click', async event => {
    const button = event.currentTarget, before = words.copy || button.textContent;
    try { await navigator.clipboard.writeText($('command').textContent); } catch { getSelection().selectAllChildren($('command')); return; }
    words.copy = before;
    button.textContent = button.dataset.done;
    setTimeout(() => { button.textContent = before; }, 1600);
  });

  // ---- downloads: straight to the file for this system
  const system = /Windows/.test(navigator.userAgent) ? 'windows' : /Macintosh/.test(navigator.userAgent) && navigator.maxTouchPoints < 2 ? 'macos' : '';
  const main = document.querySelector('[data-download=main]');
  if (system) {
    main.textContent = words.hero[`download_${system}`];
    main.dataset.download = system === 'windows' ? 'Bitlody-windows-x64-setup.exe' : 'Bitlody-macos-arm64.dmg';
    main.href = document.querySelector(`.systems [data-download="${main.dataset.download}"]`).href;
  }
  (async () => {
    const answer = await fetch('https://api.github.com/repos/WJZ-P/Bitlody/releases?per_page=10');
    if (!answer.ok) return;
    const releases = (await answer.json()).filter(release => !release.draft && release.assets.length);
    const release = releases.find(r => !r.prerelease) || releases.find(r => r.tag_name === 'nightly') || releases[0];
    if (!release) return;
    for (const link of document.querySelectorAll('[data-download]')) {
      const file = release.assets.find(asset => asset.name === link.dataset.download);
      if (file) link.href = file.browser_download_url;
    }
    const newest = release.assets.map(asset => asset.updated_at).sort().pop() || release.published_at;
    const date = new Date(newest).toLocaleDateString(document.documentElement.lang, { year: 'numeric', month: 'long', day: 'numeric' });
    const line = $('build');
    line.textContent = say(release.prerelease ? line.dataset.nightly : line.dataset.version, { date, version: release.tag_name });
  })().catch(() => { /* offline or rate limited: the links lead to the newest automatic build */ });

  show();
})();
