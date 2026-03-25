#!/usr/bin/env python3
"""
5G NR L2 Stack Visualizer — HTTP backend
Usage:  python3 visualizer/server.py
Open:   http://localhost:8080
"""

import http.server, subprocess, json, re, os, time
from urllib.parse import urlparse, parse_qs

BASE   = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN    = os.path.join(BASE, "build", "5g_l2_stack")
HTML   = os.path.join(BASE, "visualizer", "index.html")
PORT   = 8080

STEP_META = {
    1: {"id": "ip-gen",   "label": "IP Generator", "side": "ul", "desc": "Builds IPv4/UDP header + payload"},
    2: {"id": "pdcp-tx",  "label": "PDCP TX",       "side": "ul", "desc": "Adds header, cipher, integrity"},
    3: {"id": "rlc-tx",   "label": "RLC TX",         "side": "ul", "desc": "Segments into PDUs"},
    4: {"id": "mac-tx",   "label": "MAC TX",         "side": "ul", "desc": "Multiplexes into Transport Block"},
    5: {"id": "loopback", "label": "Loopback",       "side": "mid","desc": "UL Transport Block → DL queue"},
    6: {"id": "mac-rx",   "label": "MAC RX",         "side": "dl", "desc": "Demultiplexes Transport Block"},
    7: {"id": "rlc-rx",   "label": "RLC RX",         "side": "dl", "desc": "Reassembles PDUs → SDU"},
    8: {"id": "pdcp-rx",  "label": "PDCP RX",        "side": "dl", "desc": "Strips header, decipher, verify"},
    9: {"id": "verify",   "label": "Verify",         "side": "dl", "desc": "Output must match input exactly"},
}

SI_LABEL = {0: "Complete", 1: "First", 2: "Last", 3: "Middle"}

# ── Rich detail parser ────────────────────────────────────────────

def parse_rich(step: int, buf: list, done_msg: str, payload_size: int) -> dict:
    """
    Extract protocol-specific data from the verbose layer log lines
    that appear between the [Stack] Step N: start and DONE markers.
    Returns a dict that the frontend can render as labelled chips / visuals.
    """
    d = {}

    if step == 1:
        # IP generator — we know the sizes from the DONE message
        m = re.search(r"(\d+) bytes", done_msg)
        if m:
            out = int(m.group(1))
            d["payload_in"]  = payload_size
            d["bytes_out"]   = out
            d["hdr_added"]   = out - payload_size   # should be 28 (IPv4+UDP)

    elif step == 2:
        # [PDCP TX] count=0 total_len=1058
        for line in buf:
            m = re.match(r"\[PDCP TX\] count=(\d+) total_len=(\d+)", line)
            if m:
                d["sn"]       = int(m.group(1))
                d["bytes_out"] = int(m.group(2))
        m = re.search(r"(\d+) bytes", done_msg)
        if m:
            d["bytes_out"] = int(m.group(1))

    elif step == 3:
        # [RLC TX] sn=0    si=1 so=0     len=1500
        pdus = []
        for line in buf:
            m = re.match(r"\[RLC TX\] sn=(\d+)\s+si=(\d+)\s+so=(\d+)\s+len=(\d+)", line)
            if m:
                pdus.append({
                    "sn": int(m.group(1)),
                    "si": int(m.group(2)),
                    "si_label": SI_LABEL.get(int(m.group(2)), "?"),
                    "so": int(m.group(3)),
                    "len": int(m.group(4)),
                })
        d["pdus"] = pdus
        m = re.search(r"([\d.]+)\s*µs", done_msg)
        if m:
            d["time_us"] = float(m.group(1))

    elif step == 4:
        # [MAC TX] Added PDU: lcid=2 len=1060
        # [MAC TX] TB built: 50000 bytes (6 PDUs + 41731 pad)
        lcid_lens = []
        for line in buf:
            m = re.match(r"\[MAC TX\] Added PDU: lcid=(\d+) len=(\d+)", line)
            if m:
                lcid_lens.append({"lcid": int(m.group(1)), "len": int(m.group(2))})
            m = re.match(r"\[MAC TX\] TB built: (\d+) bytes \((\d+) PDUs? \+ (\d+) pad\)", line)
            if m:
                d["tb_size"]  = int(m.group(1))
                d["pdu_count"] = int(m.group(2))
                d["padding"]  = int(m.group(3))
        if lcid_lens:
            d["lcid"]      = lcid_lens[0]["lcid"]
            d["pdu_sizes"] = [x["len"] for x in lcid_lens]

    elif step == 5:
        # [Loopback] Push: TB 1 queued (50000 bytes)
        for line in buf:
            m = re.match(r"\[Loopback\] Push: TB (\d+) queued \((\d+) bytes\)", line)
            if m:
                d["tb_num"]  = int(m.group(1))
                d["tb_size"] = int(m.group(2))

    elif step == 6:
        # [MAC RX] Extracted: lcid=2 len=1060   (may repeat for multiple PDUs)
        extracted = []
        for line in buf:
            m = re.match(r"\[MAC RX\] Extracted: lcid=(\d+) len=(\d+)", line)
            if m:
                extracted.append({"lcid": int(m.group(1)), "len": int(m.group(2))})
        if extracted:
            d["extracted"]  = extracted
            d["pdu_count"]  = len(extracted)
            d["lcid"]       = extracted[0]["lcid"]

    elif step == 7:
        # [RLC RX] sn=0    si=1 so=0     len=1500
        # [RLC RX] SDU sn=0 complete (8226 bytes)
        segs = []
        for line in buf:
            m = re.match(r"\[RLC RX\] sn=(\d+)\s+si=(\d+)\s+so=(\d+)\s+len=(\d+)", line)
            if m:
                segs.append({
                    "sn": int(m.group(1)),
                    "si": int(m.group(2)),
                    "si_label": SI_LABEL.get(int(m.group(2)), "?"),
                    "so": int(m.group(3)),
                    "len": int(m.group(4)),
                })
            m = re.match(r"\[RLC RX\] SDU sn=(\d+) complete \((\d+) bytes\)", line)
            if m:
                d["sdu_sn"]  = int(m.group(1))
                d["sdu_len"] = int(m.group(2))
        d["segs"] = segs

    elif step == 8:
        # [PDCP RX] count=0 sn=0 payload_len=1052 integrity=OK
        for line in buf:
            m = re.match(r"\[PDCP RX\] count=(\d+) sn=(\d+) payload_len=(\d+) integrity=(\w+)", line)
            if m:
                d["count"]       = int(m.group(1))
                d["sn"]          = int(m.group(2))
                d["payload_len"] = int(m.group(3))
                d["integrity"]   = m.group(4)

    elif step == 9:
        m = re.search(r"(\d+) bytes", done_msg)
        if m:
            d["verified_bytes"] = int(m.group(1))

    return d


# ── HTTP handler ──────────────────────────────────────────────────

class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass  # quiet

    def do_GET(self):
        p = urlparse(self.path)
        if p.path == "/":
            self._serve_html()
        elif p.path == "/run":
            qs = parse_qs(p.query)
            size = max(64, min(8192, int(qs.get("size", ["1024"])[0])))
            self._stream(size)
        else:
            self.send_error(404)

    def _serve_html(self):
        with open(HTML, "rb") as f:
            data = f.read()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _stream(self, payload_size):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()

        def emit(obj):
            msg = "data: " + json.dumps(obj) + "\n\n"
            self.wfile.write(msg.encode())
            self.wfile.flush()

        try:
            proc = subprocess.Popen(
                [BIN, str(payload_size)],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True, bufsize=1
            )

            current_step = None
            step_buf     = []   # accumulates layer-verbose lines for the current step

            for raw in proc.stdout:
                line = raw.strip()
                if not line:
                    continue

                # ── Step start ──────────────────────────────────
                m = re.match(r"\[Stack\] Step (\d+): (.+)", line)
                if m:
                    n = int(m.group(1))
                    current_step = n
                    step_buf     = []
                    emit({"type": "step_start", "step": n,
                          "meta": STEP_META.get(n, {}), "msg": m.group(2)})
                    time.sleep(0.35)
                    continue

                # ── Step done ───────────────────────────────────
                m = re.match(r"\[Stack\] Step (\d+) DONE: (.+)", line)
                if m:
                    n, detail = int(m.group(1)), m.group(2)
                    bm = re.search(r"(\d+)\s+bytes?", detail)
                    tm = re.search(r"([\d.]+)\s*µs",  detail)
                    pm = re.search(r"(\d+)\s+PDU",    detail)
                    rich = parse_rich(n, step_buf, detail, payload_size)
                    emit({"type": "step_done", "step": n,
                          "meta":    STEP_META.get(n, {}),
                          "msg":     detail,
                          "bytes":   int(bm.group(1))   if bm else None,
                          "time_us": float(tm.group(1)) if tm else None,
                          "pdus":    int(pm.group(1))   if pm else None,
                          "rich":    rich})
                    time.sleep(0.2)
                    continue

                # ── Profile table ────────────────────────────────
                if "║" in line:
                    emit({"type": "profile", "text": line})
                    continue

                # ── Round-trip result ────────────────────────────
                if "Round trip OK" in line:
                    m2 = re.search(r"(\d+) bytes", line)
                    emit({"type": "ok", "bytes": int(m2.group(1)) if m2 else 0})
                    continue

                # ── Everything else: buffer for the active step ──
                if current_step is not None:
                    step_buf.append(line)

            proc.wait()
            emit({"type": "done"})
        except Exception as e:
            emit({"type": "error", "msg": str(e)})


if __name__ == "__main__":
    print(f"  5G L2 Stack Visualizer")
    print(f"  Open http://localhost:{PORT} in your browser")
    print(f"  Ctrl-C to stop")
    httpd = http.server.HTTPServer(("", PORT), Handler)
    httpd.serve_forever()
