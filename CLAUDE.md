# MovingShortly

QNX 8.0 safety referee for NYC subway track intrusion alerts. Entry for the QNX Global Hackathon 2026, category **Automotive & Mobility**.

**Hard deadline: Tue Dec 15 2026, 2:00pm ET.** Target: submitted Monday night.

## The idea (do not drift from it)

AI cameras can spot track intrusions; the unsolved part is the *response*. MovingShortly adds a decision layer on QNX between "the AI saw something" and "what happens to the trains":

1. **Inputs (simulated):** AI detections with a type and confidence, distance to the next train, AI heartbeat.
2. **Referee (QNX, C):** checks inputs on a fixed timer loop, picks a graded response: `IGNORE`, `ALERT`, `SLOW`, `STOP`.
3. **Watchdog:** if the AI heartbeat stops, switch to a cautious fallback within a known time and report it.
4. **Demo moment:** a rat is ignored and service keeps running; a person near an approaching train triggers STOP on time, even after the AI process is crashed mid demo.

QNX does not make the AI more accurate; it makes the response predictable and safe. Say so honestly.

## Architecture

| Part | Runs on | Language | Folder |
|---|---|---|---|
| Referee + watchdog | QNX 8.0, VMware x86_64 target | C, built with `qcc` | `referee/` |
| Platform view + fake AI | Windows, browser | Plain JavaScript, no framework | `sim/` |
| Bridge (browser to QNX) | Windows, Node | JavaScript | `sim/bridge.js` |

Browsers cannot open raw sockets, so the Node bridge relays: browser (WebSocket) to bridge to referee (TCP or UDP) and back.

### Message format (one text line per message)

```
SIM -> REFEREE:  DET <seq> <type> <confidence 0-1> <train_distance_m>
                 HB  <seq>
REFEREE -> SIM:  DEC <seq> <IGNORE|ALERT|SLOW|STOP> <decision_time_us> <reason>
                 WD  <FALLBACK|OK>
```

Types: `person`, `rat`, `trash`, `unknown`.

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

1. **Thu night:** network test. QNX listener prints a line sent from Windows. Lock the message format.
2. **Fri evening:** referee main loop on a QNX timer, decision rules, watchdog, replies to the sim.
3. **Sat:** browser platform view (train, rats, people) and fake AI with noise and false alarms; bridge.
4. **Sun:** wire it all together, "Crash the AI" button, timing log as QNX evidence.
5. **Mon:** README (build/run, QNX evidence, honest limits), Devpost draft, record video under 3 minutes.
6. **Tue morning:** final check, submit.

If behind schedule, cut scope (fewer object types, simpler visuals) before cutting the watchdog or the timing log.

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
