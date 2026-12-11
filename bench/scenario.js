// scenario.js : builds the exact same list of detections for every run.
//
// Scenery only. It turns a seed into a timeline of DET lines with realistic
// values (see sim/config.js). The referee on QNX measures how long it takes
// to answer each one; nothing here measures anything.

const { CONFIG, makeRandom } = require('../sim/config.js');

// Returns [{ atMs, type, conf, distM, speedMps, ageMs }] sorted by time.
function buildScenario({ seed, seconds, stressed, cfg = CONFIG }) {
  const rand = makeRandom(seed);
  const between = (lo, hi) => lo + rand() * (hi - lo);
  const events = [];
  const v = cfg.train.approachSpeedMps;
  const frameMs = 1000 / cfg.ai.framesPerSecond;
  const endMs = seconds * 1000;

  // Real hazards: one every few seconds, reported on every camera frame
  // after the AI delay, until impact time or the end of the run.
  let t = between(500, 2000);
  while (t < endMs) {
    const type = ['person', 'person', 'rat', 'trash', 'unknown'][Math.floor(rand() * 5)];
    const ttiS = between(cfg.hazards.appearTtiMinS, cfg.hazards.appearTtiMaxS);
    const delayMs = between(cfg.ai.delayMinMs, cfg.ai.delayMaxMs);
    for (let capture = 0; capture < ttiS * 1000; capture += frameMs) {
      const atMs = t + capture + delayMs;
      if (atMs >= endMs) break;
      const distM = v * (ttiS - capture / 1000);
      const conf = Math.min(1, Math.max(0, cfg.ai.confidenceTrue + (rand() - 0.5) * 2 * cfg.ai.confidenceNoise));
      events.push({ atMs, type, conf, distM, speedMps: v, ageMs: delayMs });
    }
    t += between(2000, 4000);
  }

  // False alarms: random times, mostly rats and trash, more under stress.
  const rate = stressed ? cfg.stress.falseAlarmsPerS : cfg.ai.falseAlarmsPerS;
  for (let ft = 0; ft < endMs; ft += -Math.log(1 - rand()) * 1000 / rate) {
    const types = cfg.ai.falseAlarmTypes;
    events.push({
      atMs: ft,
      type: types[Math.floor(rand() * types.length)],
      conf: between(0.3, 0.7),
      distM: between(20, 200),
      speedMps: v,
      ageMs: between(cfg.ai.delayMinMs, cfg.ai.delayMaxMs),
    });
  }

  return events.sort((a, b) => a.atMs - b.atMs);
}

module.exports = { buildScenario };
