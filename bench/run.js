// run.js : benchmark the QNX referee, real time versus normal priority.
//
// Usage: node bench/run.js <referee ip> [--runs N] [--seconds S] [--label "text"]
// Stop sim/bridge.js first: the referee serves one client at a time.
//
// What is fair here:
//   * Same referee binary, same inputs (fixed seed, same scenario every run),
//     same CPU load (the hog program, started by the referee on STRESS ON).
//   * The only thing that changes between RT and NORMAL is the priority of
//     the referee's decider thread (MODE RT = SCHED_FIFO 50, MODE NORMAL = 10).
//   * Runs alternate RT, NORMAL, RT, NORMAL so slow drift hits both equally.
//
// What is measured: decision_time_us inside each DEC reply. The referee
// measures it on QNX with ClockCycles(), from the moment the detection
// arrived to the moment the reply was sent. Windows and network delays are
// NOT part of it. Results go to results/benchmark.json and results/benchmark.md.

const net = require('net');
const fs = require('fs');
const path = require('path');
const { CONFIG, configLines } = require('../sim/config.js');
const { buildScenario } = require('./scenario.js');

const args = process.argv.slice(2);
const host = args[0];
const opt = (name, def) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : def;
};
if (!host) {
  console.log('Usage: node bench/run.js <referee ip> [--runs N] [--seconds S] [--label "text"]');
  process.exit(1);
}
const runs = Number(opt('--runs', CONFIG.bench.runsPerCondition));
const seconds = Number(opt('--seconds', CONFIG.bench.runSeconds));
const label = opt('--label', '');

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// ---------- connection ----------
const sock = net.connect(5555, host);
sock.setNoDelay(true);
let pending = '';
const waiters = [];          // [{ match, resolve }]
let onDec = () => {};
let tickStats = null;

sock.on('data', (chunk) => {
  pending += chunk.toString();
  let nl;
  while ((nl = pending.indexOf('\n')) >= 0) {
    const line = pending.slice(0, nl).trim();
    pending = pending.slice(nl + 1);
    if (line.startsWith('DEC ')) onDec(line);
    if (line.startsWith('TICKSTATS ')) tickStats = Number(line.split(' ')[2]);
    for (let i = waiters.length - 1; i >= 0; i--) {
      if (waiters[i].match === line) { waiters[i].resolve(); waiters.splice(i, 1); }
    }
  }
});
sock.on('error', (e) => { console.error('referee connection error:', e.message); process.exit(1); });

const send = (line) => sock.write(line + '\n');
const sendAndWait = (line) => new Promise((resolve) => { waiters.push({ match: line, resolve }); send(line); });

// ---------- one run ----------
async function oneRun(mode, stressed, runIndex) {
  await sendAndWait(`MODE ${mode}`);
  await sendAndWait(stressed ? 'STRESS ON' : 'STRESS OFF');
  await sleep(stressed ? CONFIG.bench.settleMs : 300);
  await sendAndWait('RESET');   // also drops anything still queued from the previous run

  const events = buildScenario({ seed: CONFIG.bench.seed, seconds, stressed });
  const base = (runIndex + 1) * 100000;     // unique sequence numbers per run
  const times = [];
  let met = 0, miss = 0;
  onDec = (line) => {
    const p = line.split(' ');
    const seq = Number(p[1]);
    if (seq < base || seq >= base + 100000) return;   // ignore watchdog lines
    times.push(Number(p[3]));
    if (p[5] === 'MET') met++; else miss++;
  };

  const start = Date.now();
  for (let i = 0; i < events.length; i++) {
    const e = events[i];
    const wait = e.atMs - (Date.now() - start);
    if (wait > 0) await sleep(wait);
    send(`DET ${base + i} ${e.type} ${e.conf.toFixed(2)} ${e.distM.toFixed(1)} ${e.speedMps} ${Math.round(e.ageMs)}`);
  }
  await sleep(1500);                         // let the last replies arrive
  onDec = () => {};
  // Worst tick lateness of this run only, measured on QNX since RESET.
  tickStats = null;
  send('TICKSTATS');
  while (tickStats === null) await sleep(20);
  const worstTickLateUs = tickStats;
  if (stressed) await sendAndWait('STRESS OFF');
  return { sent: events.length, times, met, miss, worstTickLateUs };
}

// ---------- statistics ----------
function stats(all) {
  const times = all.flatMap((r) => r.times).sort((a, b) => a - b);
  const n = times.length;
  const pct = (p) => (n ? times[Math.min(n - 1, Math.ceil((p / 100) * n) - 1)] : null);
  const sent = all.reduce((s, r) => s + r.sent, 0);
  const met = all.reduce((s, r) => s + r.met, 0);
  const miss = all.reduce((s, r) => s + r.miss, 0);
  return {
    runs: all.length,
    detectionsSent: sent,
    repliesReceived: n,
    noReply: sent - n,   // still queued when the run ended
    minUs: n ? times[0] : null,
    avgUs: n ? Math.round(times.reduce((s, x) => s + x, 0) / n) : null,
    p50Us: pct(50),
    p99Us: pct(99),
    worstUs: n ? times[n - 1] : null,
    met,
    missed: miss,
    metPercent: n ? +((100 * met) / n).toFixed(2) : null,
    worstTickLatenessUs: Math.max(0, ...all.map((r) => r.worstTickLateUs)),
  };
}

// ---------- main ----------
(async () => {
  await new Promise((r) => sock.once('connect', r));
  console.log(`connected to referee ${host}:5555`);
  for (const line of configLines()) send(line);
  const hb = setInterval(() => send('HB 0'), CONFIG.referee.heartbeatMs);

  const conditions = [
    { name: 'calm, real time', mode: 'RT', stressed: false },
    { name: 'calm, normal priority', mode: 'NORMAL', stressed: false },
    { name: 'stress, real time', mode: 'RT', stressed: true },
    { name: 'stress, normal priority', mode: 'NORMAL', stressed: true },
  ];
  const results = Object.fromEntries(conditions.map((c) => [c.name, []]));

  let runIndex = 0;
  for (const load of [false, true]) {
    for (let r = 0; r < runs; r++) {
      for (const c of conditions.filter((x) => x.stressed === load)) {
        const res = await oneRun(c.mode, c.stressed, runIndex++);
        results[c.name].push(res);
        const s = stats([res]);
        console.log(`${c.name.padEnd(24)} run ${r + 1}/${runs}: ${s.repliesReceived} replies, ` +
          `avg ${s.avgUs} us, worst ${s.worstUs} us, missed ${s.missed}, worst tick lateness ${s.worstTickLatenessUs} us`);
      }
    }
  }
  clearInterval(hb);
  await sendAndWait('MODE RT');
  sock.end();

  const summary = Object.fromEntries(conditions.map((c) => [c.name, stats(results[c.name])]));
  const out = {
    date: new Date().toISOString(),
    label,
    referee: host,
    settings: {
      seed: CONFIG.bench.seed, runsPerCondition: runs, runSeconds: seconds,
      budgetMs: CONFIG.referee.budgetMs, calmFalseAlarmsPerS: CONFIG.ai.falseAlarmsPerS,
      stressFalseAlarmsPerS: CONFIG.stress.falseAlarmsPerS,
      hog: '8 spinning threads per CPU at default priority 10 (referee/hog.c)',
      rtPriority: 'decider and watchdog SCHED_FIFO 50', normalPriority: 'decider and watchdog SCHED_RR 10',
      receiver: 'SCHED_FIFO 60 in both modes (arrival stamp only)',
    },
    summary,
  };

  const dir = path.join(__dirname, '..', 'results');
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(dir, 'benchmark.json'), JSON.stringify(out, null, 2) + '\n');

  const ms = (us) => (us === null ? 'n/a' : (us / 1000).toFixed(3));
  let md = `# Referee benchmark\n\n`;
  md += `Date: ${out.date}  \nReferee: QNX 8.0 at ${host}${label ? `  \nNotes: ${label}` : ''}\n\n`;
  md += `Decision time is measured on QNX by referee.c with ClockCycles(), from arrival of a detection to sending the reply. `;
  md += `Network and Windows delays are not included. Budget: ${CONFIG.referee.budgetMs} ms.\n\n`;
  md += `| Condition | Runs | Decisions | Min ms | Avg ms | 99th pct ms | Worst ms | Met | Missed | No reply | Worst tick lateness ms |\n`;
  md += `|---|---|---|---|---|---|---|---|---|---|---|\n`;
  for (const c of conditions) {
    const s = summary[c.name];
    md += `| ${c.name} | ${s.runs} | ${s.repliesReceived} | ${ms(s.minUs)} | ${ms(s.avgUs)} | ${ms(s.p99Us)} | ${ms(s.worstUs)} | ${s.met} | ${s.missed} | ${s.noReply} | ${ms(s.worstTickLatenessUs)} |\n`;
  }
  md += `\nSettings: seed ${out.settings.seed}, ${runs} runs of ${seconds} s per condition, RT and normal runs interleaved. `;
  md += `Stress = ${out.settings.hog} plus ${out.settings.stressFalseAlarmsPerS} false alarms per second. `;
  md += `Real time = ${out.settings.rtPriority}; normal = ${out.settings.normalPriority}; receiver ${out.settings.receiver}.\n`;
  fs.writeFileSync(path.join(dir, 'benchmark.md'), md);

  console.log('\n' + md);
  console.log('saved results/benchmark.json and results/benchmark.md');
})();
