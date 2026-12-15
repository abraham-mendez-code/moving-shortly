// demo.js : a scripted demo for recording the video. Open the page with
// ?demo in the address (http://localhost:8080/?demo) and press Play demo.
//
// It only presses the same buttons a person would press, on a fixed
// timeline, and shows a caption for each step. It does not change any
// measurement: every decision still comes from the referee on QNX.

const DEMO_STEPS = [
  // [seconds from Play, caption, action]
  [0,   'MovingShortly: a QNX safety referee for subway track alerts', () => resetCounters()],
  [32,  'A rat runs across the tracks', () => spawn('rat')],
  [48,  'A person steps off the platform', () => spawn('person')],
  [74,  'The AI crashes: no more heartbeats', () => toggleAi()],
  [88,  'The AI comes back', () => toggleAi()],
  [94,  'Stress on: CPU hog on QNX, referee at real time priority', () => { resetCounters(); toggleStress(); }],
  // Counters restart at each phase, so the panel always shows the phase on screen.
  [110, 'Same stress, referee at normal priority', () => { resetCounters(); toggleMode(); }],
  [126, 'Back to real time, stress off', () => { toggleMode(); toggleStress(); }],
  // A few seconds later, once the late replies from the normal priority phase have drained.
  [129, '', () => resetCounters()],
  [132, 'Benchmark results (committed in results/)', () => showResults()],
  [150, 'Honest limits', () => showLimits()],
  [166, 'github.com/abraham-mendez-code/moving-shortly', () => showEnd()],
  [175, '', () => { hideOverlay(); setCue('Demo finished'); }],
];

function setCue(text) { document.getElementById('cue').textContent = text; }

function playDemo() {
  document.getElementById('playBtn').disabled = true;
  let n = 3;
  setCue(`Starting in ${n}`);
  const countdown = setInterval(() => {
    n--;
    if (n > 0) { setCue(`Starting in ${n}`); return; }
    clearInterval(countdown);
    const start = performance.now();
    for (const [s, caption, action] of DEMO_STEPS) {
      setTimeout(() => { if (caption) setCue(caption); action(); }, s * 1000);
    }
    const clock = setInterval(() => {
      const s = Math.floor((performance.now() - start) / 1000);
      document.getElementById('clock').textContent = `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
      if (s > 180) clearInterval(clock);
    }, 250);
  }, 1000);
}

// ---------- overlays for the results and the closing ----------

function overlay(html) {
  const el = document.getElementById('overlay');
  el.innerHTML = html;
  el.style.display = 'block';
}
function hideOverlay() { document.getElementById('overlay').style.display = 'none'; }

async function showResults() {
  // The numbers come straight from results/benchmark.json in the repo.
  const r = await (await fetch('/results.json')).json();
  const ms = (us) => (us / 1000).toLocaleString('en-US', { maximumFractionDigits: 3 }) + ' ms';
  const rows = Object.entries(r.summary).map(([name, c]) =>
    `<tr><td>${name}</td><td>${c.detectionsSent}</td><td>${ms(c.avgUs)}</td><td>${ms(c.worstUs)}</td>` +
    `<td class="met">${c.met}</td><td class="miss">${c.missed + c.noReply}</td></tr>`).join('');
  overlay(`<h2>Benchmark on the QNX 8.0 virtual machine</h2>
    <p>${r.settings.runsPerCondition} runs of ${r.settings.runSeconds} s per condition, fixed seed ${r.settings.seed},
    budget ${r.settings.budgetMs} ms. Decision time measured on QNX with ClockCycles().</p>
    <table class="res"><tr><th>Condition</th><th>Detections</th><th>Average</th><th>Worst</th><th>Met</th><th>Missed or no reply</th></tr>${rows}</table>
    <p class="note">Source: results/benchmark.json, run of ${r.date.slice(0, 10)}. ${r.label}.</p>`);
}

function showLimits() {
  overlay(`<h2>Honest limits</h2><ul>
    <li>A simulation and a hackathon prototype, not a certified rail safety system.</li>
    <li>Timings come from a QNX virtual machine on a laptop, not rail hardware. The hypervisor adds its own stalls.</li>
    <li>Only the referee's decision time is measured. Camera, Windows and network delays are not included.</li>
    <li>QNX does not make the AI more accurate. It makes the response time predictable.</li></ul>`);
}

function showEnd() {
  overlay(`<h2>MovingShortly</h2><p style="font-size:22px">github.com/abraham-mendez-code/moving-shortly</p>
    <p>C on QNX 8.0, built with qcc. Licensed AGPL v3.</p>`);
}

if (new URLSearchParams(location.search).has('demo')) {
  const bar = document.createElement('div');
  bar.id = 'demobar';
  bar.innerHTML = '<button id="playBtn" onclick="playDemo()">Play demo</button> <span id="clock"></span> <span id="cue"></span>';
  document.body.insertBefore(bar, document.body.firstChild);
  const ov = document.createElement('div');
  ov.id = 'overlay';
  document.body.appendChild(ov);
}
