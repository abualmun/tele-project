#!/usr/bin/env python3
"""
collect_data.py — Run the 5G L2 stack binary for every test case
defined in test_cases.json and save per-run samples to results.json.

Usage (from project root):
    python3 report/collect_data.py          # full run (N per test_cases.json)
    python3 report/collect_data.py --quick  # 20 runs per case for a fast test
"""

import json, re, subprocess, sys, os, statistics
from pathlib import Path

BASE     = Path(__file__).parent.parent
CFG_FILE = Path(__file__).parent / "test_cases.json"
OUT_FILE = Path(__file__).parent / "results.json"

# ── Parsing ────────────────────────────────────────────────────────────────

def parse_run(stdout: str):
    """
    Extract timing and byte data from a single binary invocation.
    Returns a dict on success, None if verification failed or data is missing.
    """
    if "VERIFICATION PASSED" not in stdout:
        return None

    d = {}

    # Profile table rows  (╠ ... ║ name ║ time ║ pct ║ ...)
    profile_map = {
        "ip_us":    r"IP Generator\s*║\s*([\d.]+)",
        "pdcp_us":  r"PDCP TX\+RX\s*║\s*([\d.]+)",
        "rlc_us":   r"RLC TX\+RX\s*║\s*([\d.]+)",
        "mac_us":   r"MAC TX\+RX\s*║\s*([\d.]+)",
        "total_us": r"TOTAL\s*║\s*([\d.]+)",
    }
    for key, pat in profile_map.items():
        m = re.search(pat, stdout)
        if not m:
            return None          # profile line missing → discard run
        d[key] = float(m.group(1))

    # Per-step byte counts
    m = re.search(r"Step 1 DONE: IP packet ready, (\d+) bytes", stdout)
    if m:
        d["bytes_after_ip"] = int(m.group(1))

    m = re.search(r"Step 2 DONE: PDCP TX complete, (\d+) bytes", stdout)
    if m:
        d["bytes_after_pdcp"] = int(m.group(1))

    m = re.search(r"Step 3 DONE: RLC TX produced (\d+) PDU", stdout)
    if m:
        d["rlc_pdus"] = int(m.group(1))

    m = re.search(r"Step 4 DONE: MAC TX transport block built \(([\d.]+) µs\)", stdout)
    if m:
        d["mac_tx_us"] = float(m.group(1))

    m = re.search(r"Step 1 DONE:.*\(([\d.]+) µs\)", stdout)
    if m:
        d["ip_gen_us"] = float(m.group(1))

    m = re.search(r"Step 2 DONE:.*\(([\d.]+) µs\)", stdout)
    if m:
        d["pdcp_tx_us"] = float(m.group(1))

    m = re.search(r"Step 3 DONE:.*\(([\d.]+) µs\)", stdout)
    if m:
        d["rlc_tx_us"] = float(m.group(1))

    m = re.search(r"Step 6 DONE:.*\(([\d.]+) µs\)", stdout)
    if m:
        d["mac_rx_us"] = float(m.group(1))

    return d


# ── Statistics ─────────────────────────────────────────────────────────────

def stats_of(samples):
    if len(samples) < 2:
        if samples:
            v = samples[0]
            return {"mean": v, "std": 0.0, "min": v, "max": v,
                    "p25": v, "p50": v, "p75": v, "p95": v}
        return {}
    s = sorted(samples)
    n = len(s)
    def pct(p):
        return s[min(int(n * p), n - 1)]
    return {
        "mean": statistics.mean(s),
        "std":  statistics.stdev(s),
        "min":  s[0],
        "max":  s[-1],
        "p25":  pct(0.25),
        "p50":  pct(0.50),
        "p75":  pct(0.75),
        "p95":  pct(0.95),
    }


# ── Main ───────────────────────────────────────────────────────────────────

def main():
    cfg = json.loads(CFG_FILE.read_text())
    binary = str(BASE / cfg["binary"])
    runs   = cfg["runs_per_case"]

    if "--quick" in sys.argv:
        runs = 20
        print("  [quick mode: 20 runs per case]")

    if not os.path.exists(binary):
        print(f"Binary not found: {binary}\nRun 'make' first.")
        sys.exit(1)

    all_results = []

    for tc in cfg["test_cases"]:
        size  = tc["payload_bytes"]
        label = tc.get("label", str(size))
        print(f"  {label:6s}  ({size:5d} B)  ×{runs} runs ", end="", flush=True)

        samples, failed = [], 0

        for i in range(runs):
            try:
                r = subprocess.run(
                    [binary, str(size)],
                    capture_output=True, text=True, timeout=15
                )
                parsed = parse_run(r.stdout + r.stderr)
                if parsed:
                    samples.append(parsed)
                else:
                    failed += 1
            except subprocess.TimeoutExpired:
                failed += 1

            if (i + 1) % 30 == 0:
                print(".", end="", flush=True)

        print(f"  {len(samples)}/{runs} OK")

        def col(key):
            return [s[key] for s in samples if key in s]

        layers = ["ip_us", "pdcp_us", "rlc_us", "mac_us", "total_us"]

        tc_result = {
            "name":          tc["name"],
            "label":         label,
            "payload_bytes": size,
            "description":   tc.get("description", ""),
            "runs_ok":       len(samples),
            "runs_failed":   failed,
            "raw":   {k: col(k) for k in layers},
            "stats": {k: stats_of(col(k)) for k in layers},
            "overhead": {
                "bytes_after_ip":   (statistics.mean(col("bytes_after_ip"))
                                     if col("bytes_after_ip") else None),
                "bytes_after_pdcp": (statistics.mean(col("bytes_after_pdcp"))
                                     if col("bytes_after_pdcp") else None),
                "rlc_pdus_mean":    (statistics.mean(col("rlc_pdus"))
                                     if col("rlc_pdus") else None),
            },
            "detail": {
                "ip_gen_us":   stats_of(col("ip_gen_us")),
                "pdcp_tx_us":  stats_of(col("pdcp_tx_us")),
                "rlc_tx_us":   stats_of(col("rlc_tx_us")),
                "mac_tx_us":   stats_of(col("mac_tx_us")),
                "mac_rx_us":   stats_of(col("mac_rx_us")),
            },
        }
        all_results.append(tc_result)

    OUT_FILE.write_text(json.dumps({"config": cfg, "results": all_results}, indent=2))
    print(f"\n  Saved → {OUT_FILE.relative_to(BASE)}")


if __name__ == "__main__":
    print("5G NR L2 Stack — Data Collection")
    print("=" * 42)
    main()
