# User Manual — 5G NR Layer 2 Stack Simulator

## Table of Contents

1. [Overview](#1-overview)
2. [System Requirements](#2-system-requirements)
3. [Building the Project](#3-building-the-project)
4. [Running the Simulator](#4-running-the-simulator)
5. [Understanding the Output](#5-understanding-the-output)
6. [Running the Unit Tests](#6-running-the-unit-tests)
7. [Visualizer (Optional)](#7-visualizer-optional)
8. [Report Generation (Optional)](#8-report-generation-optional)
9. [Quick Reference](#9-quick-reference)

---

## 1. Overview

This simulator implements the **User Equipment (UE) side of the 5G NR Layer 2 protocol stack** for the User Plane. It processes an IP packet through the full uplink and downlink chain, verifying that the data arrives intact after passing through each sublayer.

The data flow is:

```
[IP Generator] → [PDCP TX] → [RLC TX] → [MAC TX]
                                              ↓
                                         [Loopback]
                                              ↓
[Verify] ← [PDCP RX] ← [RLC RX] ← [MAC RX]
```

Each sublayer is timed individually, and a profiling table is printed at the end of each run.

---

## 2. System Requirements

| Component | Requirement |
|-----------|-------------|
| Operating System | Linux (Ubuntu 20.04+ recommended) |
| C Compiler | GCC 9 or later |
| Build Tool | GNU Make |
| Math Library | `libm` (included with GCC on Linux) |
| Python (optional) | Python 3.8+ — required only for the visualizer and report tools |

Install the required tools on Ubuntu/Debian:

```bash
sudo apt update
sudo apt install gcc make python3
```

---

## 3. Building the Project

From the project root directory, run:

```bash
make
```

This compiles all source files and places the binary at `build/5g_l2_stack`.

To clean all build artifacts and start fresh:

```bash
make clean
```

---

## 4. Running the Simulator

There are two modes of operation.

### 4.1 Default Mode — Full Profiling Run

```bash
make run
```

or equivalently:

```bash
./build/5g_l2_stack
```

This mode runs the full stack in two phases:

1. **Single demo run** with a 1024-byte payload — prints per-layer timing and statistics.
2. **Profiling sweep** — runs 100 iterations for each of the following payload sizes and prints averaged timings:

| Payload Size |
|---|
| 64 bytes |
| 256 bytes |
| 512 bytes |
| 1024 bytes |
| 4096 bytes |
| 8192 bytes |

Use this mode to collect performance data across different packet sizes.

### 4.2 Single-Packet Mode — Custom Payload Size

```bash
./build/5g_l2_stack <payload_size_in_bytes>
```

**Example — run with a 512-byte payload:**

```bash
./build/5g_l2_stack 512
```

Valid range: **1 to 8400 bytes**.

This mode runs the stack once for the specified payload size and prints the per-layer profile. It is used internally by the visualizer.

---

## 5. Understanding the Output

### 5.1 Per-Layer Statistics

After the demo run, the simulator prints statistics for each sublayer:

```
PDCP:  TX pkts=1  RX pkts=1  cipher=NULL  integ=NULL
RLC:   TX SDUs=1  TX PDUs=6  RX SDUs=1  errors=0
MAC:   TX TBs=1   RX TBs=1   bytes=50000
```

These counters confirm that each layer processed the expected number of packets and segments without errors.

### 5.2 Profile Table

The simulator prints a timing table showing how long each sublayer took:

```
Payload(B)   IP(µs)       PDCP(µs)     RLC(µs)      MAC(µs)      Total(µs)
----------   ------       --------     ------       ------       ---------
64           0.45         0.82         1.10         0.91         3.28
256          0.46         0.85         1.15         0.94         3.40
...
```

Times are averaged over 100 runs per payload size to reduce noise.

### 5.3 Verification Result

At the end of each run, the simulator confirms that the output matches the original input:

```
Round trip OK — 1052 bytes verified
```

If verification fails, an error message is printed and the run is marked as failed.

---

## 6. Running the Unit Tests

A standalone unit test suite is available for the RLC sublayer:

```bash
make test_rlc
```

This compiles and runs `tests/test_rlc.c`, which exercises segmentation, reassembly, and edge cases for the RLC protocol independently of the rest of the stack.

---

## 7. Visualizer (Optional)

The visualizer provides a browser-based, step-by-step view of a single packet travelling through the stack. It is a supplementary tool — not required to run the main simulator.

For a video walkthrough of the visualizer, see: https://youtu.be/rRVqEk-QWZc

### Starting the Visualizer

Make sure the binary is built first (`make`), then:

```bash
python3 visualizer/server.py
```

Open your browser and go to:

```
http://localhost:8080
```

### Using the Visualizer

1. Enter a payload size in bytes (64–8192) in the input field.
2. Click **Run**.
3. Watch each layer light up as the packet passes through it. For each step you will see:
   - The layer name and direction (UL/DL)
   - Byte counts before and after the layer
   - Protocol-specific details (e.g., RLC segment count, PDCP sequence number, MAC padding)
   - Per-step timing in microseconds
4. A green **Round trip OK** banner appears when verification passes.

Stop the server with `Ctrl-C` in the terminal.

---

## 8. Report Generation (Optional)

The report tools automate data collection and generate performance diagrams. They are supplementary tools intended for the project report — not required for running the simulator.

### Full Run (Recommended)

```bash
make report
```

This runs two scripts in sequence:

1. **`report/collect_data.py`** — Executes the binary for each test case defined in `report/test_cases.json`, collects timing samples, and saves statistics to `report/results.json`.
2. **`report/generate_diagrams.py`** — Reads `results.json` and produces performance charts saved to `report/figures/`.

### Quick Run (Faster, Fewer Samples)

```bash
make report-quick
```

Same as above but uses only 20 runs per test case instead of the full count defined in `test_cases.json`. Useful for a quick preview of the diagrams.

### Output

| File | Description |
|------|-------------|
| `report/results.json` | Raw timing data and statistics for all test cases |
| `report/figures/` | Generated performance charts (PNG) |

---

## 9. Quick Reference

| Task | Command |
|------|---------|
| Build | `make` |
| Run (full profiling) | `make run` or `./build/5g_l2_stack` |
| Run (custom size, e.g. 512 B) | `./build/5g_l2_stack 512` |
| Run RLC unit tests | `make test_rlc` |
| Clean build files | `make clean` |
| Start visualizer | `python3 visualizer/server.py` → open `http://localhost:8080` |
| Generate report data | `make report` |
| Generate report data (fast) | `make report-quick` |
