# MovingShortly

A safety referee for NYC subway track intrusion alerts, running on QNX 8.0. Entry for the QNX Global Hackathon 2026, category Automotive and Mobility.

> This is a simulation and a hackathon prototype. It is not a certified rail safety system.

## What it does

AI cameras can spot things on the tracks. The hard part is deciding what the trains should do about it. MovingShortly puts a small referee program on QNX between "the AI saw something" and "what happens to the trains". It checks its inputs on a fixed timer, picks a graded response (IGNORE, ALERT, SLOW, STOP), and switches to a cautious fallback if the AI stops sending heartbeats.

QNX does not make the AI more accurate. It makes the response predictable and on time.

## Parts

| Part | Runs on | Folder |
|---|---|---|
| Referee and watchdog (C) | QNX 8.0, VMware x86_64 virtual machine | `referee/` |
| Platform view and fake AI | Browser on Windows | `sim/` |
| Bridge from browser to QNX | Node on Windows | `sim/bridge.js` |

## Build and run

Coming soon. Will cover QNX SDP 8.0, the VMware x86_64 target, and the `qcc` toolchain.

## QNX specific code

Coming soon. Will point to the timer, `ClockCycles()`, and socket code.

## Honest limits

Coming soon.

## License

GNU Affero General Public License v3. See [LICENSE](LICENSE).
