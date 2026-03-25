#!/usr/bin/env python3
"""
generate_diagrams.py — Read results.json and produce 11 profiling
figures + a standalone HTML report with all figures embedded.

Usage (from project root):
    python3 report/generate_diagrams.py
"""

import json, math, sys, base64
from pathlib import Path
from io import BytesIO

try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    import matplotlib.patches as mpatches
    import matplotlib.ticker as ticker
    import numpy as np
except ImportError:
    print("ERROR: pip install matplotlib numpy")
    sys.exit(1)

# ── Paths ───────────────────────────────────────────────────────
BASE      = Path(__file__).parent.parent
RES_FILE  = Path(__file__).parent / "results.json"
FIG_DIR   = Path(__file__).parent / "figures"
HTML_FILE = Path(__file__).parent / "report.html"
FIG_DIR.mkdir(exist_ok=True)

# ── Palette & layer meta ─────────────────────────────────────────
CLR = {"ip": "#3b82f6", "pdcp": "#8b5cf6", "rlc": "#f59e0b",
       "mac": "#10b981", "total": "#ef4444"}
LAYERS  = ["ip", "pdcp", "rlc", "mac"]
LNAMES  = ["IP Generator", "PDCP TX+RX", "RLC TX+RX", "MAC TX+RX"]
LKEYS   = [f"{l}_us" for l in LAYERS]

# ── Global matplotlib style ──────────────────────────────────────
plt.rcParams.update({
    "figure.facecolor":  "white",
    "axes.facecolor":    "#f9fafb",
    "axes.grid":         True,
    "axes.grid.axis":    "y",
    "grid.alpha":        0.45,
    "grid.linestyle":    "--",
    "grid.color":        "#d1d5db",
    "font.family":       "DejaVu Sans",
    "font.size":         10,
    "axes.titlesize":    12,
    "axes.titleweight":  "bold",
    "axes.labelsize":    11,
    "legend.fontsize":   9,
    "xtick.labelsize":   9,
    "ytick.labelsize":   9,
    "axes.spines.top":   False,
    "axes.spines.right": False,
    "figure.dpi":        120,
})

# ── Helpers ──────────────────────────────────────────────────────

def save(fig, name):
    p = FIG_DIR / name
    fig.savefig(p, dpi=150, bbox_inches="tight")
    plt.close(fig)
    print(f"    {name}")
    return p


def load():
    data    = json.loads(RES_FILE.read_text())
    results = data["results"]
    sizes   = [r["payload_bytes"] for r in results]
    labels  = [r["label"]         for r in results]

    def col_stat(stat):
        return {k: [r["stats"][k][stat] for r in results] for k in LKEYS + ["total_us"]}

    means = col_stat("mean")
    stds  = col_stat("std")
    raws  = {k: [r["raw"][k] for r in results] for k in LKEYS + ["total_us"]}
    return results, sizes, labels, means, stds, raws


# ═══════════════════════════════════════════════════════════════
#  Figure 1 — Grouped Bar: per-layer mean ± std
# ═══════════════════════════════════════════════════════════════
def fig01(results, sizes, labels, means, stds):
    fig, ax = plt.subplots(figsize=(13, 5))
    n = len(sizes)
    x = np.arange(n)
    w, offsets = 0.19, [-1.5, -0.5, 0.5, 1.5]

    for i, (lk, ln) in enumerate(zip(LKEYS, LNAMES)):
        ax.bar(x + offsets[i]*w, means[lk], w,
               label=ln, color=CLR[LAYERS[i]], alpha=0.85,
               yerr=stds[lk],
               error_kw={"elinewidth": 1.3, "capsize": 3.5, "alpha": 0.65})

    ax.set_xticks(x); ax.set_xticklabels(labels)
    ax.set_xlabel("IP Payload Size")
    ax.set_ylabel("Mean Processing Time (µs)")
    ax.set_title("Per-Layer Processing Latency vs. Payload Size")
    ax.legend(loc="upper left", framealpha=0.9)
    ax.set_ylim(bottom=0)
    return save(fig, "fig01_grouped_bar.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 2 — Stacked Bar: cumulative latency
# ═══════════════════════════════════════════════════════════════
def fig02(results, sizes, labels, means, stds):
    fig, ax = plt.subplots(figsize=(12, 5))
    x = np.arange(len(sizes))
    bottoms = np.zeros(len(sizes))

    for lk, ln, ly in zip(LKEYS, LNAMES, LAYERS):
        vals = np.array(means[lk])
        ax.bar(x, vals, bottom=bottoms, label=ln,
               color=CLR[ly], alpha=0.88, width=0.55)
        bottoms += vals

    totals = np.array(means["total_us"])
    for i, t in enumerate(totals):
        ax.text(i, t + totals.max()*0.01, f"{t:.1f} µs",
                ha="center", va="bottom", fontsize=8.5, fontweight="bold", color="#374151")

    ax.set_xticks(x); ax.set_xticklabels(labels)
    ax.set_xlabel("IP Payload Size")
    ax.set_ylabel("Total Processing Time (µs)")
    ax.set_title("Stacked Layer Contribution to Total Round-Trip Latency")
    ax.legend(loc="upper left", framealpha=0.9)
    return save(fig, "fig02_stacked_bar.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 3 — Scaling: lines + error band (log x)
# ═══════════════════════════════════════════════════════════════
def fig03(results, sizes, labels, means, stds):
    fig, axes = plt.subplots(1, 2, figsize=(14, 5))
    xs = np.array(sizes)

    # Left: per-layer
    ax = axes[0]
    for lk, ln, ly in zip(LKEYS, LNAMES, LAYERS):
        m = np.array(means[lk])
        s = np.array(stds[lk])
        ax.plot(xs, m, "o-", label=ln, color=CLR[ly], lw=2, ms=5)
        ax.fill_between(xs, np.maximum(m-s, 0), m+s, color=CLR[ly], alpha=0.12)
    ax.set_xscale("log", base=2)
    ax.set_xticks(sizes); ax.set_xticklabels(labels, rotation=30, ha="right")
    ax.set_xlabel("IP Payload Size (log₂)")
    ax.set_ylabel("Mean Latency (µs)")
    ax.set_title("Per-Layer Latency Scaling (±1σ band)")
    ax.legend(fontsize=9)

    # Right: total
    ax = axes[1]
    m = np.array(means["total_us"])
    s = np.array(stds["total_us"])
    ax.plot(xs, m, "o-", color=CLR["total"], lw=2.5, ms=6, label="Total")
    ax.fill_between(xs, np.maximum(m-s, 0), m+s, color=CLR["total"], alpha=0.15, label="±1 σ")
    # annotate each point
    for xi, mi in zip(xs, m):
        ax.annotate(f"{mi:.1f}", (xi, mi), textcoords="offset points",
                    xytext=(0, 7), ha="center", fontsize=8)
    ax.set_xscale("log", base=2)
    ax.set_xticks(sizes); ax.set_xticklabels(labels, rotation=30, ha="right")
    ax.set_xlabel("IP Payload Size (log₂)")
    ax.set_ylabel("Mean Total Latency (µs)")
    ax.set_title("End-to-End Latency Scaling")
    ax.legend()

    fig.tight_layout()
    return save(fig, "fig03_scaling.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 4 — Box plots: total latency distribution
# ═══════════════════════════════════════════════════════════════
def fig04(results, sizes, labels, means, stds, raws):
    fig, ax = plt.subplots(figsize=(12, 5))
    bp = ax.boxplot(
        raws["total_us"], patch_artist=True, notch=False, widths=0.5,
        medianprops={"color": "#1f2937", "linewidth": 2},
        flierprops={"marker": "o", "markersize": 3.5,
                    "alpha": 0.35, "markerfacecolor": CLR["total"],
                    "markeredgecolor": "none"},
        boxprops={"linewidth": 1.2},
        whiskerprops={"linewidth": 1.2},
        capprops={"linewidth": 1.5},
    )
    for patch in bp["boxes"]:
        patch.set_facecolor(CLR["total"]); patch.set_alpha(0.55)

    ax.set_xticklabels(labels)
    ax.set_xlabel("IP Payload Size")
    ax.set_ylabel("Total Round-Trip Latency (µs)")
    ax.set_title("Distribution of Total Latency Across Runs")
    return save(fig, "fig04_boxplot.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 5 — Pie grid: layer share per payload size
# ═══════════════════════════════════════════════════════════════
def fig05(results, sizes, labels, means, stds):
    cols = 4
    rows = math.ceil(len(results) / cols)
    fig, axes = plt.subplots(rows, cols, figsize=(16, rows * 4))
    axes = np.array(axes).flatten()
    pie_colors = [CLR[l] for l in LAYERS]

    for i, (r, lbl) in enumerate(zip(results, labels)):
        ax = axes[i]
        vals = [r["stats"][lk]["mean"] for lk in LKEYS]
        total = sum(vals)
        _, _, autotexts = ax.pie(
            vals, colors=pie_colors, startangle=90,
            autopct=lambda p: f"{p:.1f}%" if p > 5 else "",
            pctdistance=0.68,
            wedgeprops={"linewidth": 0.5, "edgecolor": "white"},
        )
        for at in autotexts:
            at.set_fontsize(8); at.set_color("white"); at.set_fontweight("bold")
        ax.set_title(f"{lbl}\n({total:.1f} µs)", fontsize=9.5, fontweight="bold")

    for j in range(len(results), len(axes)):
        axes[j].set_visible(False)

    handles = [mpatches.Patch(color=CLR[l], label=n) for l, n in zip(LAYERS, LNAMES)]
    fig.legend(handles=handles, loc="lower center", ncol=4,
               bbox_to_anchor=(0.5, -0.02), fontsize=10, framealpha=0.9)
    fig.suptitle("Protocol Layer Share of Total Latency — by Payload Size",
                 fontsize=13, fontweight="bold", y=1.01)
    fig.tight_layout()
    return save(fig, "fig05_pie_grid.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 6 — Dual heatmap (absolute + normalised)
# ═══════════════════════════════════════════════════════════════
def fig06(results, sizes, labels, means, stds):
    matrix = np.array([[r["stats"][lk]["mean"] for r in results] for lk in LKEYS])  # (4, N)
    norm   = matrix / matrix.sum(axis=0, keepdims=True) * 100

    fig, axes = plt.subplots(1, 2, figsize=(16, 3.8))

    # Absolute
    ax = axes[0]
    im = ax.imshow(matrix, aspect="auto", cmap="YlOrRd")
    ax.set_xticks(range(len(labels))); ax.set_xticklabels(labels, rotation=30, ha="right")
    ax.set_yticks(range(4));           ax.set_yticklabels(LNAMES)
    ax.set_title("Absolute Mean Latency (µs)")
    plt.colorbar(im, ax=ax, label="µs", shrink=0.85)
    for i in range(4):
        for j in range(len(sizes)):
            v = matrix[i, j]
            color = "white" if v > matrix.max() * 0.6 else "#1f2937"
            ax.text(j, i, f"{v:.1f}", ha="center", va="center", fontsize=8, color=color)

    # Normalised
    ax = axes[1]
    im2 = ax.imshow(norm, aspect="auto", cmap="Blues", vmin=0, vmax=100)
    ax.set_xticks(range(len(labels))); ax.set_xticklabels(labels, rotation=30, ha="right")
    ax.set_yticks(range(4));           ax.set_yticklabels(LNAMES)
    ax.set_title("Relative Layer Share (% of total)")
    plt.colorbar(im2, ax=ax, label="%", shrink=0.85)
    for i in range(4):
        for j in range(len(sizes)):
            v = norm[i, j]
            color = "white" if v > 60 else "#1f2937"
            ax.text(j, i, f"{v:.0f}%", ha="center", va="center", fontsize=8, color=color)

    fig.tight_layout()
    return save(fig, "fig06_heatmap.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 7 — Throughput (Mbps) bar chart
# ═══════════════════════════════════════════════════════════════
def fig07(results, sizes, labels, means, stds):
    tputs = [(r["payload_bytes"] * 8) / r["stats"]["total_us"]["mean"] for r in results]
    palette = [CLR[l] for l in LAYERS] + ["#6366f1", "#ec4899", "#06b6d4", "#84cc16"]

    fig, ax = plt.subplots(figsize=(11, 5))
    bars = ax.bar(range(len(sizes)), tputs, color=palette[:len(sizes)], alpha=0.82, width=0.58)

    for bar, val in zip(bars, tputs):
        ax.text(bar.get_x() + bar.get_width()/2, bar.get_height() * 1.01,
                f"{val:.0f}", ha="center", va="bottom", fontsize=9, fontweight="bold")

    ax.set_xticks(range(len(sizes))); ax.set_xticklabels(labels)
    ax.set_xlabel("IP Payload Size")
    ax.set_ylabel("Effective Throughput (Mbps)")
    ax.set_title("Effective Throughput = Payload Bits ÷ Total Round-Trip Time")
    ax.set_ylim(bottom=0, top=max(tputs) * 1.15)
    return save(fig, "fig07_throughput.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 8 — Protocol byte overhead
# ═══════════════════════════════════════════════════════════════
def fig08(results, sizes, labels, means, stds):
    payloads   = np.array([r["payload_bytes"]                                  for r in results], float)
    ip_out     = np.array([r["overhead"].get("bytes_after_ip")   or 0          for r in results], float)
    pdcp_out   = np.array([r["overhead"].get("bytes_after_pdcp") or 0          for r in results], float)

    ip_hdr   = ip_out - payloads        # always 28 (IPv4 20 + UDP 8)
    pdcp_hdr = pdcp_out - ip_out        # PDCP header (SN=12 → 2 B + MAC-I 4 B if enabled)

    x = np.arange(len(sizes))
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(15, 5))

    # Left: stacked byte counts
    ax1.bar(x, payloads, label="IP Payload",      color="#94a3b8", alpha=0.80, width=0.55)
    ax1.bar(x, ip_hdr,   label="IP + UDP Header", color=CLR["ip"],   alpha=0.85, width=0.55, bottom=payloads)
    ax1.bar(x, pdcp_hdr, label="PDCP Header",     color=CLR["pdcp"], alpha=0.85, width=0.55, bottom=payloads+ip_hdr)

    for i, (pay, tot) in enumerate(zip(payloads, pdcp_out)):
        if tot > 0:
            pct = (tot - pay) / pay * 100
            ax1.text(i, tot + 8, f"+{pct:.1f}%", ha="center", va="bottom", fontsize=8.5, fontweight="bold")

    ax1.set_xticks(x); ax1.set_xticklabels(labels)
    ax1.set_xlabel("IP Payload Size")
    ax1.set_ylabel("Bytes")
    ax1.set_title("Protocol Header Byte Overhead")
    ax1.legend(framealpha=0.9)

    # Right: overhead % vs payload
    pct_overhead = (pdcp_out - payloads) / payloads * 100
    valid = pct_overhead > 0
    ax2.plot(sizes, pct_overhead, "o-", color=CLR["pdcp"], lw=2, ms=7)
    for xi, yi in zip(sizes, pct_overhead):
        if yi > 0:
            ax2.annotate(f"{yi:.1f}%", (xi, yi), xytext=(0, 7),
                         textcoords="offset points", ha="center", fontsize=8.5)
    ax2.set_xscale("log", base=2)
    ax2.set_xticks(sizes); ax2.set_xticklabels(labels, rotation=30, ha="right")
    ax2.set_xlabel("IP Payload Size (log₂)")
    ax2.set_ylabel("Header Overhead (% of payload)")
    ax2.set_title("Relative Header Overhead Decreases with Payload Size")
    ax2.set_ylim(bottom=0)

    fig.tight_layout()
    return save(fig, "fig08_overhead.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 9 — CDF curves
# ═══════════════════════════════════════════════════════════════
def fig09(results, sizes, labels, means, stds, raws):
    fig, ax = plt.subplots(figsize=(10, 5))
    cmap = plt.cm.plasma
    n = len(results)

    for i, (r, lbl) in enumerate(zip(results, labels)):
        samples = sorted(raws["total_us"][i])
        if not samples:
            continue
        cdf = np.arange(1, len(samples)+1) / len(samples)
        ax.plot(samples, cdf, lw=2, label=lbl, color=cmap(i / max(n-1, 1)))

    xlim = ax.get_xlim()
    for yline, ytxt in [(0.50, "p50"), (0.95, "p95")]:
        ax.axhline(yline, linestyle=":", color="#9ca3af", lw=1)
        ax.text(xlim[1] * 0.99, yline + 0.01, ytxt, ha="right", va="bottom",
                fontsize=8, color="#6b7280")

    ax.set_xlabel("Total Round-Trip Latency (µs)")
    ax.set_ylabel("Cumulative Probability")
    ax.set_title("CDF of Total Latency per Payload Size")
    ax.legend(title="Payload", ncol=2, fontsize=8.5, framealpha=0.9)
    ax.set_ylim(0, 1.05)
    return save(fig, "fig09_cdf.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 10 — Measurement jitter (CV %)
# ═══════════════════════════════════════════════════════════════
def fig10(results, sizes, labels, means, stds):
    fig, ax = plt.subplots(figsize=(12, 5))
    x = np.arange(len(sizes))
    w, offsets = 0.19, [-1.5, -0.5, 0.5, 1.5]

    for i, (lk, ln, ly) in enumerate(zip(LKEYS, LNAMES, LAYERS)):
        cvs = []
        for r in results:
            m = r["stats"][lk]["mean"]
            s = r["stats"][lk]["std"]
            cvs.append((s / m * 100) if m > 0 else 0)
        ax.bar(x + offsets[i]*w, cvs, w, label=ln, color=CLR[ly], alpha=0.82)

    ax.set_xticks(x); ax.set_xticklabels(labels)
    ax.set_xlabel("IP Payload Size")
    ax.set_ylabel("Coefficient of Variation  σ/μ (%)")
    ax.set_title("Measurement Jitter per Layer and Payload Size")
    ax.legend(loc="upper right", framealpha=0.9)
    return save(fig, "fig10_jitter.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 11 — Layer dominance shift (% vs size)
# ═══════════════════════════════════════════════════════════════
def fig11(results, sizes, labels, means, stds):
    fig, ax = plt.subplots(figsize=(10, 5))
    xs = np.array(sizes)

    for lk, ln, ly in zip(LKEYS, LNAMES, LAYERS):
        shares = []
        for r in results:
            total = r["stats"]["total_us"]["mean"]
            shares.append(r["stats"][lk]["mean"] / total * 100 if total else 0)
        ax.plot(xs, shares, "o-", label=ln, color=CLR[ly], lw=2.5, ms=6)

    ax.axhline(50, linestyle="--", color="#9ca3af", lw=1, alpha=0.7, label="50% line")
    ax.set_xscale("log", base=2)
    ax.set_xticks(sizes); ax.set_xticklabels(labels, rotation=30, ha="right")
    ax.set_xlabel("IP Payload Size (log₂)")
    ax.set_ylabel("Share of Total Latency (%)")
    ax.set_title("Layer Dominance Shift with Increasing Payload Size")
    ax.legend(fontsize=9, framealpha=0.9)
    ax.set_ylim(0, 100)
    return save(fig, "fig11_layer_share.png")


# ═══════════════════════════════════════════════════════════════
#  Figure 12 — TX vs RX breakdown (where detailed data exists)
# ═══════════════════════════════════════════════════════════════
def fig12(results, sizes, labels, means, stds):
    """Grouped bar comparing TX vs RX timing for MAC and PDCP."""
    fig, axes = plt.subplots(1, 2, figsize=(14, 5))

    x = np.arange(len(sizes))
    w = 0.35

    for ax, layer, tx_key, rx_key, title in [
        (axes[0], "mac",  "mac_tx_us",  "mac_rx_us",  "MAC TX vs MAC RX"),
        (axes[1], "pdcp", "pdcp_tx_us", None,         "PDCP TX  (RX timing not separately printed)"),
    ]:
        tx_vals, rx_vals = [], []
        tx_stds, rx_stds = [], []
        for r in results:
            det = r.get("detail", {})
            tx_s = det.get(tx_key, {})
            tx_vals.append(tx_s.get("mean", 0) or 0)
            tx_stds.append(tx_s.get("std",  0) or 0)
            if rx_key:
                rx_s = det.get(rx_key, {})
                rx_vals.append(rx_s.get("mean", 0) or 0)
                rx_stds.append(rx_s.get("std",  0) or 0)

        bars_tx = ax.bar(x - w/2, tx_vals, w, label="TX",
                         color=CLR[layer], alpha=0.85,
                         yerr=tx_stds, error_kw={"elinewidth": 1.2, "capsize": 3})
        if rx_key and any(v > 0 for v in rx_vals):
            ax.bar(x + w/2, rx_vals, w, label="RX",
                   color=CLR[layer], alpha=0.45, hatch="//",
                   yerr=rx_stds, error_kw={"elinewidth": 1.2, "capsize": 3})

        ax.set_xticks(x); ax.set_xticklabels(labels, rotation=30, ha="right")
        ax.set_xlabel("IP Payload Size")
        ax.set_ylabel("Mean Latency (µs)")
        ax.set_title(title)
        ax.legend()

    fig.tight_layout()
    return save(fig, "fig12_tx_vs_rx.png")


# ═══════════════════════════════════════════════════════════════
#  HTML Report
# ═══════════════════════════════════════════════════════════════

def _b64(path):
    return base64.b64encode(Path(path).read_bytes()).decode()


def _auto_findings(results):
    # Pick out a few auto-generated observations
    lines = []

    # Which layer dominates at large size?
    r_large = results[-1]
    dom = max(LKEYS, key=lambda k: r_large["stats"][k]["mean"])
    dom_name = LNAMES[LKEYS.index(dom)]
    dom_pct  = r_large["stats"][dom]["mean"] / r_large["stats"]["total_us"]["mean"] * 100
    lines.append(f"At the largest test payload ({r_large['label']}), "
                 f"<strong>{dom_name}</strong> dominates at {dom_pct:.0f}% of total processing time.")

    # Latency growth factor
    r_small = results[0]
    growth = results[-1]["stats"]["total_us"]["mean"] / r_small["stats"]["total_us"]["mean"]
    lines.append(f"Total round-trip latency grows <strong>{growth:.1f}×</strong> from "
                 f"{r_small['label']} to {results[-1]['label']}.")

    # PDCP is cheapest
    pdcp_share_avg = sum(
        r["stats"]["pdcp_us"]["mean"] / r["stats"]["total_us"]["mean"] * 100
        for r in results
    ) / len(results)
    lines.append(f"PDCP (null cipher / integrity) consistently contributes the least, "
                 f"averaging only {pdcp_share_avg:.1f}% across all test cases.")

    # Peak throughput
    tputs = [(r["payload_bytes"] * 8) / r["stats"]["total_us"]["mean"] for r in results]
    best = max(range(len(results)), key=lambda i: tputs[i])
    lines.append(f"Peak effective throughput is <strong>{tputs[best]:.0f} Mbps</strong> "
                 f"at {results[best]['label']} payload.")

    return "<ul>" + "".join(f"<li>{l}</li>" for l in lines) + "</ul>"


def build_html(results, sizes, labels, fig_paths):
    # Summary table rows
    rows = ""
    for r in results:
        s = r["stats"]
        t = s["total_us"]["mean"]
        tput = r["payload_bytes"] * 8 / t
        rows += (
            f"<tr><td>{r['label']}</td>"
            f"<td>{r['payload_bytes']}</td>"
            f"<td>{s['ip_us']['mean']:.2f}</td>"
            f"<td>{s['pdcp_us']['mean']:.2f}</td>"
            f"<td>{s['rlc_us']['mean']:.2f}</td>"
            f"<td>{s['mac_us']['mean']:.2f}</td>"
            f"<td><strong>{t:.2f}</strong></td>"
            f"<td>{s['total_us']['std']:.2f}</td>"
            f"<td>{s['total_us']['p50']:.2f}</td>"
            f"<td>{s['total_us']['p95']:.2f}</td>"
            f"<td>{tput:.0f}</td>"
            f"<td>{r['runs_ok']}</td></tr>\n"
        )

    # Figure blocks
    fig_meta = [
        ("fig01", "Grouped Bar — Per-Layer Latency",
         "Mean processing time per protocol layer for each payload size. Error bars show ±1 standard deviation across all runs."),
        ("fig02", "Stacked Bar — Total Latency Composition",
         "Cumulative contribution of each layer to the total round-trip time. Absolute total (µs) is annotated above each bar."),
        ("fig03", "Scaling Analysis",
         "Left: how each individual layer scales with payload size (log₂ x-axis, shaded ±1σ). Right: end-to-end latency scaling with point annotations."),
        ("fig04", "Box Plots — Latency Distribution",
         "Statistical spread of total round-trip latency across all runs per payload size. Whiskers extend to 1.5×IQR; circles are outliers."),
        ("fig05", "Pie Charts — Layer Breakdown per Size",
         "Proportion of total processing time for each protocol layer at every tested payload size."),
        ("fig06", "Heatmap — Absolute and Relative Latency",
         "Left heatmap: absolute mean latency (µs) per layer per size. Right heatmap: normalised to show relative share (%) per column."),
        ("fig07", "Throughput",
         "Effective throughput = payload bits ÷ total round-trip µs. Larger packets amortise fixed overhead costs, improving throughput."),
        ("fig08", "Protocol Header Overhead",
         "Left: byte counts broken down by protocol field. Right: relative header overhead (%) decreases as payload grows."),
        ("fig09", "CDF — Tail Latency",
         "Cumulative distribution of total latency. Useful for identifying tail behaviour at p50 and p95 percentiles."),
        ("fig10", "Measurement Jitter",
         "Coefficient of variation (σ/µ) shows timing stability per layer. Lower values indicate more deterministic processing."),
        ("fig11", "Layer Dominance Shift",
         "How each layer's percentage share of total time changes as payload size grows. Illustrates the transition from RLC- to MAC-dominated processing."),
        ("fig12", "TX vs RX Breakdown",
         "Comparison of transmission (uplink) and reception (downlink) timing within MAC and PDCP, where per-step data is available."),
    ]

    figures_html = ""
    for (_, title, caption), path in zip(fig_meta, fig_paths):
        b64 = _b64(path)
        figures_html += f"""
  <div class="figure">
    <h3>{title}</h3>
    <img src="data:image/png;base64,{b64}" alt="{title}">
    <p class="caption">{caption}</p>
  </div>"""

    runs_done = results[0]["runs_ok"] if results else "—"

    html = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<title>5G NR L2 Stack — Profiling Report</title>
<style>
  *, *::before, *::after {{ box-sizing: border-box; }}
  body {{
    font-family: 'Segoe UI', Arial, sans-serif;
    max-width: 980px; margin: 40px auto; padding: 0 28px;
    color: #1f2937; line-height: 1.65; background: #fff;
  }}
  h1 {{ color: #111827; border-bottom: 3px solid #3b82f6; padding-bottom: 10px; margin-bottom: 6px; }}
  h2 {{ color: #1d4ed8; margin-top: 44px; }}
  h3 {{ color: #374151; margin: 0 0 8px; }}
  .meta {{
    background: #f0f9ff; border-left: 4px solid #3b82f6;
    padding: 12px 18px; margin: 16px 0; border-radius: 0 6px 6px 0;
    font-size: .93rem;
  }}
  .meta code {{ background: #dbeafe; padding: 1px 5px; border-radius: 3px; font-size: .88em; }}
  table {{ border-collapse: collapse; width: 100%; margin: 16px 0; font-size: .88rem; }}
  th {{ background: #1e3a8a; color: #fff; padding: 8px 10px; text-align: right; font-weight: 600; }}
  th:first-child {{ text-align: left; }}
  td {{ padding: 7px 10px; border-bottom: 1px solid #e5e7eb; text-align: right; }}
  td:first-child {{ text-align: left; font-weight: 600; color: #1d4ed8; }}
  tr:nth-child(even) {{ background: #f8fafc; }}
  tr:hover {{ background: #eff6ff; }}
  .figure {{ margin: 36px 0; }}
  .figure img {{ width: 100%; border: 1px solid #e5e7eb; border-radius: 6px; box-shadow: 0 1px 6px #0001; }}
  .caption {{ font-size: .87rem; color: #6b7280; font-style: italic; margin-top: 6px; }}
  .findings {{ background: #f0fdf4; border-left: 4px solid #10b981; padding: 14px 20px;
               border-radius: 0 8px 8px 0; margin: 16px 0; }}
  .findings ul {{ margin: 6px 0 0 18px; }}
  .findings li {{ margin-bottom: 5px; font-size: .95rem; }}
  footer {{ margin-top: 48px; padding-top: 16px; border-top: 1px solid #e5e7eb;
            font-size: .82rem; color: #9ca3af; text-align: center; }}
</style>
</head>
<body>
<h1>5G NR Layer 2 Protocol Stack — Performance Profiling Report</h1>

<div class="meta">
  <strong>Protocol Stack:</strong>
  IP Generator → PDCP TX → RLC TX → MAC TX → <em>Loopback</em> → MAC RX → RLC RX → PDCP RX → Verify<br>
  <strong>Direction:</strong> UE uplink + downlink (loopback)<br>
  <strong>Cipher / Integrity:</strong> <code>NULL</code> (baseline measurement)<br>
  <strong>Runs per test case:</strong> {runs_done}
</div>

<h2>Key Findings</h2>
<div class="findings">
  {_auto_findings(results)}
</div>

<h2>Results Summary</h2>
<table>
  <tr>
    <th>Payload</th><th>Bytes</th>
    <th>IP (µs)</th><th>PDCP (µs)</th><th>RLC (µs)</th><th>MAC (µs)</th>
    <th>Total µs</th><th>Std µs</th><th>p50 µs</th><th>p95 µs</th>
    <th>Tput (Mbps)</th><th>Runs</th>
  </tr>
  {rows}
</table>

<h2>Profiling Diagrams</h2>
{figures_html}

<footer>Generated automatically from 5G NR L2 stack profiling runs.</footer>
</body>
</html>"""

    HTML_FILE.write_text(html)
    print(f"    report.html")


# ═══════════════════════════════════════════════════════════════
#  Entry point
# ═══════════════════════════════════════════════════════════════

def main():
    if not RES_FILE.exists():
        print("results.json not found — run collect_data.py first.")
        sys.exit(1)

    results, sizes, labels, means, stds, raws = load()
    print(f"  Loaded {len(results)} test cases.")
    print("  Generating figures:")

    paths = [
        fig01(results, sizes, labels, means, stds),
        fig02(results, sizes, labels, means, stds),
        fig03(results, sizes, labels, means, stds),
        fig04(results, sizes, labels, means, stds, raws),
        fig05(results, sizes, labels, means, stds),
        fig06(results, sizes, labels, means, stds),
        fig07(results, sizes, labels, means, stds),
        fig08(results, sizes, labels, means, stds),
        fig09(results, sizes, labels, means, stds, raws),
        fig10(results, sizes, labels, means, stds),
        fig11(results, sizes, labels, means, stds),
        fig12(results, sizes, labels, means, stds),
    ]

    print("  Building HTML report:")
    build_html(results, sizes, labels, paths)
    print(f"\n  Done → open report/report.html")


if __name__ == "__main__":
    print("5G NR L2 Stack — Diagram Generator")
    print("=" * 42)
    main()
