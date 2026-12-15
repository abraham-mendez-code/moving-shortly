// config.js : every number the scenery uses, in one place.
//
// The scenery (train, hazards, fake AI) only feeds the referee inputs. The
// result that matters is the decision time measured on QNX by referee.c.
//
// Each value says where it comes from. "ASSUMPTION" means no solid public
// source was found; it is a design choice for this prototype.
//
// Used by sim/index.html (browser) and bench/run.js (Node).

const CONFIG = {
  // ---------- train ----------
  train: {
    // 25 mph = 11.2 m/s. MTA "Subway Speed and Capacity Review, Final Report"
    // (STV for MTA NYCT, Dec 2019) gives a station time signal example that
    // clears "when the train is moving at under 25 mph".
    // https://www.mta.info/document/13046
    // ASSUMPTION: a train entering a station travels at about that speed.
    approachSpeedMps: 11.2,

    // 3.0 mph/s = 1.34 m/s2 full service braking, R142 car specification.
    // https://en.wikipedia.org/wiki/R142_(New_York_City_Subway_car)
    serviceBrakeMps2: 1.34,

    // 3.2 mph/s = 1.43 m/s2 emergency braking, same source.
    emergencyBrakeMps2: 1.43,

    // ASSUMPTION: 1.0 s from STOP command until full braking (operator or
    // train control reaction plus brake build up). No public NYC figure found.
    brakeDelayS: 1.0,

    // 2.5 mph/s = 1.12 m/s2 acceleration, R142 specification (link above).
    accelMps2: 1.12,

    // ASSUMPTION: speed held after a SLOW command (10 mph).
    slowSpeedMps: 4.5,
  },

  // ---------- referee (sent to QNX as CFG lines) ----------
  referee: {
    budgetMs: 20,          // ASSUMPTION: project choice, the deadline for each decision
    stopMarginS: 1.0,      // ASSUMPTION: extra safety margin, in seconds of travel
    watchdogMs: 500,       // ASSUMPTION: project choice (fixed in referee.c)
    heartbeatMs: 100,      // ASSUMPTION: how often the AI says "I am alive"
  },

  // ---------- fake AI camera ----------
  ai: {
    // 15 frames per second for "trackside operations and platform areas",
    // APTA guideline quoted in FTA Report No. 0256 (2023), Table 2-3.
    // https://www.transit.dot.gov/sites/fta.dot.gov/files/2023-10/FTA-Report-No-0256.pdf
    framesPerSecond: 15,

    // Camera to detection delay. R-TOD (Jang et al., 2020) measured YOLOv3
    // end to end delay on an Nvidia Jetson AGX Xavier: 1070 ms as shipped,
    // 261 ms after their optimizations. We draw each hazard's delay from
    // that range. https://arxiv.org/abs/2011.06372
    delayMinMs: 261,
    delayMaxMs: 1070,

    // ASSUMPTION: confidence noise around the true value.
    confidenceTrue: 0.85,
    confidenceNoise: 0.15,
    // ASSUMPTION: chance a real hazard is reported as "unknown" instead.
    misclassifyRate: 0.1,

    // ASSUMPTION: false alarms per second when calm, mostly rats and trash.
    falseAlarmsPerS: 0.5,
    falseAlarmTypes: ['rat', 'rat', 'trash', 'trash', 'unknown'],
  },

  // ---------- hazards (live demo) ----------
  hazards: {
    // ASSUMPTION: hazards appear without warning 5 to 8 s before impact
    // ("a few seconds out"). With the numbers above a train at 11.2 m/s needs
    // about 55 m (4.9 s of travel) to stop, so this range sits right at the
    // edge: a quick, on time decision usually stops the train, a slow camera
    // sometimes cannot. Physics, not QNX, decides those edge cases.
    appearTtiMinS: 5,
    appearTtiMaxS: 8,
    everyMinS: 8,          // ASSUMPTION: time between hazards
    everyMaxS: 14,
    types: ['person', 'person', 'rat', 'rat', 'trash', 'fallen_object'],
    personLeavesAfterS: 4, // ASSUMPTION: person climbs out once the train has stopped
  },

  // ---------- stress ----------
  stress: {
    falseAlarmsPerS: 40,   // ASSUMPTION: flood of false alarms
    extraAiLagMs: 300,     // ASSUMPTION: live demo only, AI slows down under load
    // The CPU hog on QNX: 8 spinning threads per CPU at default priority 10
    // (referee.c HOG_THREADS_PER_CPU, referee/hog.c).
  },

  // ---------- benchmark (bench/run.js) ----------
  bench: {
    seed: 20261215,        // fixed seed: every run replays the same inputs
    runsPerCondition: 10,  // runs per mode per load, interleaved RT/NORMAL
    runSeconds: 10,
    settleMs: 1500,        // wait after starting the hog before measuring
  },

  seed: 7,                 // live demo seed, so hazards repeat in the same order
};

// Seeded random numbers (mulberry32): the same seed gives the same sequence.
function makeRandom(seed) {
  let a = seed >>> 0;
  return function () {
    a = (a + 0x6D2B79F5) >>> 0;
    let t = a;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

// Stopping distance used by the scenery; the referee computes the same on QNX.
function stoppingDistance(speed, cfg = CONFIG) {
  const t = cfg.train;
  return speed * t.brakeDelayS + (speed * speed) / (2 * t.emergencyBrakeMps2);
}

// The CFG lines that tell the referee the physics and the budget.
function configLines(cfg = CONFIG) {
  return [
    `CFG brake_mps2 ${cfg.train.emergencyBrakeMps2}`,
    `CFG brake_delay_s ${cfg.train.brakeDelayS}`,
    `CFG stop_margin_s ${cfg.referee.stopMarginS}`,
    `CFG budget_ms ${cfg.referee.budgetMs}`,
  ];
}

if (typeof module !== 'undefined') module.exports = { CONFIG, makeRandom, stoppingDistance, configLines };
