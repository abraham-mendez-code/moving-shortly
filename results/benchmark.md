# Referee benchmark

Date: 2026-12-11T04:54:17.757Z  
Referee: QNX 8.0 at 192.168.50.128  
Notes: VMware Workstation Pro, QNX 8.0 x86_64, 2 vCPUs, host Intel(R) Core(TM) Ultra 9 275HX

Decision time is measured on QNX by referee.c with ClockCycles(), from arrival of a detection to sending the reply. Network and Windows delays are not included. Budget: 20 ms.

| Condition | Runs | Decisions | Min ms | Avg ms | 99th pct ms | Worst ms | Met | Missed | No reply | Worst tick lateness ms |
|---|---|---|---|---|---|---|---|---|---|---|
| calm, real time | 10 | 1760 | 0.005 | 0.037 | 0.276 | 0.703 | 1760 | 0 | 0 | 47.068 |
| calm, normal priority | 10 | 1760 | 0.010 | 0.062 | 0.281 | 0.584 | 1760 | 0 | 0 | 2.667 |
| stress, real time | 10 | 5460 | 0.004 | 0.058 | 0.321 | 17.533 | 5460 | 0 | 0 | 19.297 |
| stress, normal priority | 10 | 986 | 0.032 | 3407.548 | 5661.369 | 5740.078 | 7 | 979 | 4474 | 417.874 |

Settings: seed 20261215, 10 runs of 10 s per condition, RT and normal runs interleaved. Stress = 8 spinning threads per CPU at default priority 10 (referee/hog.c) plus 40 false alarms per second. Real time = decider and watchdog SCHED_FIFO 50; normal = decider and watchdog SCHED_RR 10; receiver SCHED_FIFO 60 in both modes (arrival stamp only).
