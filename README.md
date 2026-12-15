# MovingShortly

A safety referee for NYC subway track intrusion alerts, running on QNX 8.0. Entry for the QNX Global Hackathon 2026, category Automotive and Mobility.

> This is a simulation and a hackathon prototype. It is not a certified rail safety system.

**Demo video:** coming soon (YouTube link added after upload).

## The idea

AI cameras can spot people and objects on the tracks. The hard part is the response: a hazard appears a few seconds before the train reaches it, the camera reports it late, and the decision to stop has to be made right away, every time, even when the computer is busy with other work.

MovingShortly is a small referee program on QNX that sits between "the AI saw something" and "what the train does". For every detection it works out the stopping distance and time to impact and picks IGNORE, ALERT, SLOW or STOP within a fixed budget of 20 milliseconds. A watchdog switches to a cautious fallback if the AI stops sending heartbeats.

QNX does not make the AI more accurate or the train brake harder. It makes the decision time short and predictable, and this project measures exactly that.

## Measurement versus scenery

There are two very different parts, and only one of them is evidence.

| | What it is | Where |
|---|---|---|
| **Measurement** | The referee stamps each detection with `ClockCycles()` the moment it arrives on QNX, decides, and measures again just before sending the reply. That decision time, and whether it met the 20 ms budget, is the result. | `referee/referee.c` on QNX |
| **Scenery** | A simulated train, hazards and a fake AI camera, only there to feed the referee realistic inputs. | `sim/` in the browser, `bench/scenario.js` |

The page shows them side by side: the left panel is scenery, the green right panel shows only what QNX measured. The round trip through Windows and the network is shown separately in grey because QNX does not control it.

## Results

Benchmark on the QNX 8.0 VMware virtual machine. Same referee, same inputs (fixed seed), same CPU load; the only difference is the priority of the referee's decision thread.

Measured on December 11, 2026: QNX 8.0 x86_64 in VMware Workstation Pro, 2 virtual CPUs, on an Intel Core Ultra 9 275HX laptop. 10 runs of 10 seconds per condition.

| Condition | Decisions | Average | 99th percentile | Worst | Deadlines met | Missed | No reply in time |
|---|---|---|---|---|---|---|---|
| Calm, real time | 1760 | 0.037 ms | 0.276 ms | 0.703 ms | 1760 | 0 | 0 |
| Calm, normal priority | 1760 | 0.062 ms | 0.281 ms | 0.584 ms | 1760 | 0 | 0 |
| **Stress, real time** | 5460 | 0.058 ms | 0.321 ms | **17.5 ms** | **5460 (100%)** | 0 | 0 |
| **Stress, normal priority** | 986 | 3,408 ms | 5,661 ms | **5,740 ms** | **7** | 979 | 4474 |

What it shows:

* When the computer is calm, priority makes no difference: every decision takes well under a millisecond.
* Under load, the real time referee kept every one of 5460 decisions inside the 20 ms budget. The same code at normal priority answered only 986 of 5460 detections before each run ended, and almost all of those were seconds late.
* The real time worst case (17.5 ms) is close to the budget. We think that is the virtual machine, not the referee: see Honest limits.

Full numbers: [results/benchmark.md](results/benchmark.md), the raw summary with every setting in [results/benchmark.json](results/benchmark.json), and the console output of every run in [results/run-log-2026-12-11.txt](results/run-log-2026-12-11.txt).


## How it works on QNX

All in `referee/referee.c`:

| QNX feature | Where | What it does |
|---|---|---|
| `ClockCycles()` and `SYSPAGE_ENTRY(qtime)->cycles_per_sec` | `handle_det()`, `serve_client()` | Arrival stamp and decision time, in microseconds |
| Real time scheduling, `pthread_setschedparam()` with `SCHED_FIFO` | `apply_mode()`, `main()` | Receiver at priority 60, decider and watchdog at 50 in real time mode, or 10 (the default) in normal mode |
| Timer pulses: `ChannelCreate()`, `ConnectAttach()`, `SIGEV_PULSE_INIT()`, `timer_create()`, `MsgReceivePulse()` | `ticker_main()` | 10 ms tick for the watchdog and the tick lateness measurement |
| Sockets with `TCP_NODELAY` (linked with `-lsocket`) | `main()`, `serve_client()` | Lines in from the simulator, replies out without bundling delay |
| `posix_spawn()` | `hog_start()` | Starts the CPU hog for the stress test |

`referee/hog.c` is the stress load: 8 threads per CPU spinning at the default priority 10, like any busy ordinary program. It never raises its own priority.

## Message format

One text line per message, over TCP port 5555.

```
to referee:   DET <seq> <type> <confidence 0-1> <distance_m> <speed_mps> <age_ms>
              HB <seq>
              CFG <name> <value>
              MODE <RT|NORMAL>
              STRESS <ON|OFF>
from referee: DEC <seq> <IGNORE|ALERT|SLOW|STOP> <decision_time_us> <reason> <MET|MISS> <time_to_impact_ms>
              WD <FALLBACK|OK> [silent_ms]
              TICK <ticks> <worst_tick_lateness_us>
```

## Numbers and where they come from

Every scenery number lives in [`sim/config.js`](sim/config.js) with its source. In short:

| Value | Number | Source |
|---|---|---|
| Train speed entering a station | 25 mph (11.2 m/s) | MTA NYCT [Subway Speed and Capacity Review](https://www.mta.info/document/13046) (2019) gives a station time signal example of "under 25 mph"; using it as the approach speed is our assumption |
| Emergency braking | 3.2 mph/s (1.43 m/s²) | [R142 car specification](https://en.wikipedia.org/wiki/R142_(New_York_City_Subway_car)) |
| Service braking | 3.0 mph/s (1.34 m/s²) | same |
| Camera frame rate | 15 frames per second | APTA guideline quoted in [FTA Report No. 0256](https://www.transit.dot.gov/sites/fta.dot.gov/files/2023-10/FTA-Report-No-0256.pdf) |
| Camera to detection delay | 261 to 1070 ms | YOLOv3 end to end delay measured in [R-TOD](https://arxiv.org/abs/2011.06372) |
| Brake delay (1 s), decision budget (20 ms), watchdog (500 ms), false alarm rates, hazard timing | | Assumptions, labelled as such in the config |

## Build and run

You need QNX SDP 8.0 with the QNX Toolkit for VS Code, a QNX 8.0 x86_64 target running in VMware Workstation, and Node.js on Windows.

1. Build with the `qcc` toolchain (from a terminal where `qnxsdp-env.bat` has been run):
   ```
   qcc -Vgcc_ntox86_64 -o referee/referee referee/referee.c -lsocket
   qcc -Vgcc_ntox86_64 -o referee/hog referee/hog.c
   ```
2. Copy both to the target and start the referee as root (the hog must sit next to it):
   ```
   scp referee/referee referee/hog root@<target ip>:/tmp/
   ssh root@<target ip>
   cd /tmp && ./referee
   ```
   Tip: start the referee from the terminal in the VMware window rather than over ssh. While the stress test runs, ssh into the virtual machine becomes very slow.
3. Live demo: on Windows, `cd sim`, `npm install`, `node bridge.js <target ip>`, then open http://localhost:8080.
   For the scripted demo shown in the video, open http://localhost:8080/?demo and press Play demo. It presses the same buttons on a fixed timeline (`sim/demo.js`); every decision still comes from the referee on QNX.

## Reproduce the benchmark

1. Do steps 1 and 2 above. Stop `bridge.js` if it is running (the referee serves one client at a time).
2. From the repository root on Windows: `cd sim && npm install && cd ..` then
   ```
   node bench/run.js <target ip> --label "your machine"
   ```
3. It runs 10 runs of 10 seconds for each of four conditions (calm or stress, real time or normal), alternating real time and normal, about 8 minutes in total. It writes `results/benchmark.md` and `results/benchmark.json`. Expect similar shape, not identical numbers: a different host, hypervisor or number of virtual CPUs changes the details.

Settings used for the committed results: seed 20261215, budget 20 ms, calm 0.5 false alarms per second, stress 40 false alarms per second plus the hog. The exact settings are also stored in `results/benchmark.json`.

## Honest limits

* It is a simulation. The train, the hazards and the AI are made up; only the referee's timing is measured.
* Timings come from a QNX virtual machine under VMware Workstation on a Windows laptop, not from real rail hardware. A hypervisor adds its own scheduling noise.
* The decision time is measured from the moment a detection reaches the referee on QNX to the moment the reply leaves it. Delays in Windows, Node, the network and the camera are not included, and QNX does not control them.
* The arrival stamp is taken by a receiver thread that always runs at top priority. If that thread is delayed, the measurement would miss that delay.
* Missing a 20 ms budget is not by itself a collision: at 25 mph a train covers about 22 cm in 20 ms. The point is that a real time referee keeps its promise under load, and a normal one cannot promise anything.
* The virtual machine shows occasional stalls of a few tens of milliseconds even when calm and at real time priority: the worst 10 ms tick arrived 47 ms late in the calm real time runs, while it was 19 ms in the stress runs. That pattern points at the host pausing a virtual CPU, which QNX cannot prevent. It is also the likely reason the real time worst decision (17.5 ms) came close to the budget. Real hardware would be needed to show the true worst case.
* In normal priority under stress, detections pile up in the referee's queue faster than it gets CPU time, so the times grow to seconds. The referee also prints a log line after each reply; that is the same code in both modes, but it adds to the backlog. "No reply in time" counts detections still waiting when a run ended.
* Several numbers are assumptions (see the table above).
* This would add to existing rail safety systems such as signals and train protection, not replace them.

## License

GNU Affero General Public License v3. See [LICENSE](LICENSE).
