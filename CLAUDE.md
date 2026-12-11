# MovingShortly

QNX 8.0 safety referee for NYC subway track intrusion alerts. Entry for the QNX Global Hackathon 2026, category **Automotive & Mobility**.

**Hard deadline: Tue Dec 15 2026, 2:00pm ET.** Target: submitted Monday night.

## The idea (do not drift from it)

AI cameras can spot track intrusions; the unsolved part is the *response*, and it is a race against the clock. MovingShortly adds a decision layer on QNX between "the AI saw something" and "what happens to the trains":

1. **Inputs (simulated scenery):** hazards appear without warning a few seconds before impact; a fake AI reports them late (camera delay), with noisy confidence and false alarms (mostly rats and trash). Train speed and braking come from sourced numbers in `sim/config.js`.
2. **Referee (QNX, C) = the measurement:** for each detection it computes stopping distance and time to impact and picks `IGNORE`, `ALERT`, `SLOW`, `STOP` within a 20 ms budget. Decision time is measured on QNX with `ClockCycles()` from arrival to reply and logged with MET or MISS.
3. **Watchdog:** if the AI heartbeat stops, switch to a cautious fallback within a known time and report it.
4. **Fair comparison:** stress mode (CPU hog at default priority 10, false alarm flood) with the referee at real time priority (`SCHED_FIFO`) versus normal priority. Same code, same seed, same load. `bench/run.js` records results in `results/`.

Keep measurement and scenery clearly separate in code, UI and README. QNX does not make the AI more accurate; it makes the response time predictable. Say so honestly, and keep the Honest limits section in the README.

## Architecture

| Part | Runs on | Language | Folder |
|---|---|---|---|
| Referee + watchdog | QNX 8.0, VMware x86_64 target | C, built with `qcc` | `referee/` |
| Platform view + fake AI | Windows, browser | Plain JavaScript, no framework | `sim/` |
| Bridge (browser to QNX) | Windows, Node | JavaScript | `sim/bridge.js` |
| Benchmark (fixed seed, RT vs normal) | Windows, Node | JavaScript | `bench/`, results in `results/` |
| CPU hog for stress | QNX | C | `referee/hog.c` |

Browsers cannot open raw sockets, so the Node bridge relays: browser (WebSocket) to bridge to referee (TCP or UDP) and back.

### Message format (one text line per message, TCP port 5555)

```
SIM -> REFEREE:  DET <seq> <type> <confidence 0-1> <distance_m> <speed_mps> <age_ms>
                 HB  <seq>
                 CFG <name> <value>          (brake_mps2, brake_delay_s, stop_margin_s, budget_ms)
                 MODE <RT|NORMAL>
                 STRESS <ON|OFF>
                 RESET                       (benchmark: zero counters)
REFEREE -> SIM:  DEC <seq> <IGNORE|ALERT|SLOW|STOP> <decision_time_us> <reason> <MET|MISS> <time_to_impact_ms>
                 WD  <FALLBACK|OK> [silent_ms]
                 TICK <ticks> <worst_tick_lateness_us>
                 MODE ..., STRESS ..., RESET  (confirmations)
```

Types: `person`, `rat`, `trash`, `unknown`. The referee serves one client at a time (bridge or benchmark).

## Environment (already working)

- Windows host, VS Code with the official **QNX Toolkit** extension, SDP 8.0 installed in the `qnx800` folder, `qnx.sdpPath` set.
- Target: VMware Workstation Pro, QNX 8.0 x86_64 VM built by the Toolkit. Hello world already built and ran on it.
- The target's IP was set by hand in QNX TARGETS (format `name/IP:port`). Get it inside the VM with `ifconfig | grep inet`.
- Norton has the `qnx800` folder excluded; it was blocking `cc1plus.exe` and the `ntox86_64-gcc` compiler.
- In VMware the VM has "Virtualize Intel VT-x/EPT" turned OFF. Leave it off.
- QNX sockets need `-lsocket` when linking.

## Owner

Abraham. Self taught, comfortable with JavaScript, **new to C and new to QNX**. While building:
- Keep code small and readable; no clever tricks. Comment the QNX specific parts.
- Briefly explain each new C or QNX concept the first time it appears (sockets, timers, pulses, `ClockCycles()`).
- Prefer plain English without acronyms; spell out an acronym the first time.
- Do not use hyphens or dashes in prose written for him or in his name (README, Devpost text).
- He has 2 to 3 hours on weeknights, full days Sat and Sun. Keep each session's goal finishable.

## Schedule (GitHub issues mirror this)

1. **Thu night:** network test. Done.
2. **Fri evening:** referee loop, rules, watchdog, replies. Done Thu, then reworked: deadline budget, physics, real time vs normal mode, hog.
3. **Sat:** browser view, fake AI, bridge. Done; reworked for sudden hazards, camera delay, stopping zone, QNX measurement panel.
4. **Sun:** benchmark on the VM (`bench/run.js`), commit `results/`, tune; rehearse the live demo (Crash the AI, Stress, priority toggle).
5. **Mon:** README polish (results, QNX evidence, honest limits), Devpost draft, record video under 3 minutes.
6. **Tue morning:** final check, submit.

If behind schedule, cut scope (fewer object types, simpler visuals) before cutting the watchdog, the benchmark or the timing log.

## Hackathon requirements (must all be true at submit)

- Public repo `abraham-mendez-code/moving-shortly`; license file visible (AGPL v3, already committed; do not change it).
- Code genuinely builds for and runs on QNX 8.0, not just named in the README.
- README has build and run steps naming: QNX SDP 8.0, target = VMware x86_64 VM, toolchain = `qcc`.
- README and Devpost text point to the exact QNX specific files and functions (timer, `ClockCycles()`, sockets, any message passing or pulses).
- Demo video under 3 minutes, public on YouTube, shows it running in the VMware QNX window. No copyrighted music.
- No MTA logos or branding; say "NYC subway" descriptively.
- State clearly it is a simulation and a hackathon prototype, not a certified rail safety system.

## Working rules

- Use the `gh` CLI for issues and the project board. Close an issue when its task is done.
- Small commits with clear messages. Push after each working step.
- Never commit QNX SDK files, licenses, keys, or the VM image.
- Keep this file short; update the Schedule section if plans change.
