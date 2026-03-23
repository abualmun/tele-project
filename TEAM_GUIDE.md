# 5G Layer 2 — Debugging & Integration Guide
## Send this section to each person

---

# P1 (YOU) — RLC TX

## How to verify your code is working

Run this after every change:
```bash
make test_rlc
# Must show: Results: 8 / 8 passed
```

**The 6 things that must be true before Day 3:**

1. `make test_rlc` → 8/8 every time, zero warnings
2. For a 100-byte SDU: exactly 1 PDU produced, SI=0x00
3. For a 3000-byte SDU with maxPDU=1000: exactly 3 PDUs, SI pattern = 01, 11, 10
4. Poll bit is 1 only on the last PDU of each SDU
5. Segment offsets (SO): 0, 1000, 2000 for a 3-segment SDU
6. After ACK_SN=3: `tx_next_ack` moves to 3, retx buffer slots freed

**How to debug if something breaks:**

Add printf at the top of `rlc_tx_process()`:
```c
printf("[DEBUG] sdu_len=%u maxPDU=%u → %d segments\n",
       sdu_len, entity->max_pdu_size, num_segs);
```
If num_segs is wrong → check your ceiling division formula.
If SI is wrong → check your `if/else if` chain for i==0, i==last, else.
If SO is wrong → check that `byte_offset` is incremented by `seg_len` each loop.

**How to hand off to P4 (MAC):**

Your output is `Packet** out_pdus` with `count` PDUs.
P4 passes this array directly to `mac_tx_build_transport_block()`.
Tell P4: each PDU has `pdu->length` bytes and `packet_data(pdu)` as the data pointer.
The bearer_id is in `pdu->bearer_id`.

**How to receive from P2 (STATUS PDU):**

P2 calls `rlc_rx_build_status()` and hands you the result.
You call `rlc_tx_acknowledge(entity, status_pdu)`.
After this: check that `tx_next_ack` advanced and retx slots were freed.

---

# P2 — RLC RX

## Your job

Implement `rlc_rx_process()` and `rlc_rx_build_status()` in `rlc.c`.
The stubs are already there with step-by-step comments inside them.

## How to verify your code is working

Write this test manually (add it to test_rlc.c):

```c
// Send a 3-segment SDU through TX, then feed each PDU to RX one by one
RLCEntity e;
rlc_init(&e, 1000, 12);

// TX side: produce 3 PDUs
Packet* sdu = packet_alloc(DIR_UPLINK, 1);
uint8_t payload[2500];
memset(payload, 0xAB, 2500);
packet_set_payload(sdu, payload, 2500);
Packet* tx_pdus[8];
int n = rlc_tx_process(&e, sdu, tx_pdus, 8);
// n should be 3

// RX side: feed each PDU, only the last one should complete
Packet* out_sdu = packet_alloc(DIR_DOWNLINK, 1);

int r0 = rlc_rx_process(&e, tx_pdus[0], out_sdu); // expect 0
int r1 = rlc_rx_process(&e, tx_pdus[1], out_sdu); // expect 0
int r2 = rlc_rx_process(&e, tx_pdus[2], out_sdu); // expect 1

// Verify output matches input
assert(r2 == 1);
assert(out_sdu->length == 2500);
assert(memcmp(packet_data(out_sdu), payload, 2500) == 0);
```

**The 4 things that must be true:**

1. First two segments return 0 (waiting), last segment returns 1 (complete)
2. `out_sdu->length == original_sdu_length`
3. `memcmp(packet_data(out_sdu), original_payload, length) == 0` — byte-for-byte match
4. After completion, `entity->rx_next` increments by the number of PDUs used

**How to debug reassembly:**

Add printf inside `rlc_rx_process()`:
```c
printf("[DEBUG RX] sn=%u si=%u so=%u seg_len=%u "
       "total_so_far=%u expected=%u\n",
       seg.sn, seg.si, seg.so, seg_data_len,
       slot->total_len, slot->expected_len);
```
If total_len never equals expected_len → check that you set `expected_len`
only when `si==0x00 || si==0x02` (complete or last segment).
If data is wrong → check that `memcpy` uses `seg.so` as the offset into `slot->data`.

**How to hand off to P1:**

Call `rlc_rx_build_status()` → pass the result packet to P1's `rlc_tx_acknowledge()`.
The STATUS PDU format must match exactly what P1 expects:
- Byte 0: `(ack_sn >> 8) & 0x0F`
- Byte 1: `ack_sn & 0xFF`
- Each NACK: same 2-byte format

---

# P3 — PDCP

## How to verify your code is working

**Test 1 — NULL cipher round trip (no crypto, must pass first):**
```c
PDCPConfig cfg = {
    .bearer_id   = 1,
    .cipher_algo = PDCP_CIPHER_NULL,
    .integ_algo  = PDCP_INTEG_NULL,
    .sn_size     = 12
};
PDCPEntity e;
pdcp_init(&e, &cfg);

// Create a fake IP packet
Packet* pkt = packet_alloc(DIR_UPLINK, 1);
uint8_t payload[100];
memset(payload, 0xAB, 100);
packet_set_payload(pkt, payload, 100);

// Save original
uint8_t original[100];
memcpy(original, payload, 100);
uint16_t orig_len = 100;

// TX
pdcp_tx_process(&e, pkt);
// pkt is now encrypted + MAC-I appended + PDCP header prepended

// RX (reset rx_next to match tx count)
e.rx_next = 0;
pdcp_rx_process(&e, pkt);

// Verify
assert(pkt->length == orig_len);
assert(memcmp(packet_data(pkt), original, orig_len) == 0);
```

**The 3 things that must be true:**

1. After TX + RX with NULL cipher: output bytes == input bytes exactly
2. After TX: packet is LARGER than input (PDCP header + MAC-I added)
3. After RX: packet is back to original size and content

**How to debug:**

Print packet lengths at each stage:
```c
printf("[PDCP DEBUG] before TX: len=%u\n", pkt->length);
pdcp_tx_process(&e, pkt);
printf("[PDCP DEBUG] after TX:  len=%u\n", pkt->length);
pdcp_rx_process(&e, pkt);
printf("[PDCP DEBUG] after RX:  len=%u\n", pkt->length);
```
Expected pattern: 100 → 106 → 100 (for 12-bit SN + 4-byte MAC-I).

**If integrity check fails on RX:**
The most common cause is that TX and RX are using different COUNT values.
Check that `entity->tx_next` increments on TX and `entity->rx_next`
is correctly restored to match before calling RX.

**How to integrate with RLC:**

Your output `Packet*` from `pdcp_tx_process()` is passed directly to
`rlc_tx_process()`. Nothing changes between layers — same pointer.
On the RX side, you receive the `Packet*` that RLC assembled and call
`pdcp_rx_process()` on it.

---

# P4 — MAC

## How to verify your code is working

**Test 1 — Single PDU in, single PDU out:**
```c
MACLogicalChannelConfig lc = { .lcid=2, .priority=1, .pbr=8000 };
MACEntity e;
mac_init(&e, &lc, 1);

// Create one fake RLC PDU
Packet* pdu = packet_alloc(DIR_UPLINK, 1);
uint8_t data[100];
memset(data, 0xCC, 100);
packet_set_payload(pdu, data, 100);
Packet* pdus[1] = { pdu };

// Build TB
TransportBlock tb;
int bytes = mac_tx_build_transport_block(&e, pdus, 1, 50000, &tb);
assert(bytes > 0);
assert(tb.num_subheaders == 1);

// Parse it back
Packet* out[8];
int count = 0;
mac_rx_parse_transport_block(&e, &tb, out, 8, &count);
assert(count == 1);
assert(out[0]->length == 100);
assert(memcmp(packet_data(out[0]), data, 100) == 0);
```

**The 4 things that must be true:**

1. Every byte that goes into a PDU comes back out unchanged
2. `num_subheaders` equals the number of PDUs you put in
3. For PDU length < 128: subheader is 2 bytes. For >= 128: 3 bytes
4. Total TB size = sum of (subheader sizes) + sum of (payload sizes) + padding

**How to debug subheader parsing:**

Print each subheader as you write and read it:
```c
// In mac_write_subheader:
printf("[MAC TX subhdr] lcid=%u len=%u f=%u\n", lcid, length, length>=128);

// In mac_rx_parse_transport_block:
printf("[MAC RX subhdr] lcid=%u len=%u\n", *lcid, *length);
```
If RX extracts the wrong length → your F-bit logic is wrong.
F=0 means 1-byte length field. F=1 means 2-byte length field.

**How to integrate with RLC (TX) and RLC (RX):**

TX: `mac_tx_build_transport_block(entity, rlc_pdus, num_pdus, 50000, &tb)`
   — `rlc_pdus` is the array that P1's `rlc_tx_process()` filled.

RX: after `mac_rx_parse_transport_block()` fills `out_pdus`,
   pass each one to P2's `rlc_rx_process(entity, out_pdus[i], sdu)`.

---

# P5 — IP Generator + Loopback + Integration

## How to verify IP generator

```c
IPGenConfig cfg = IP_GEN_DEFAULT_CONFIG;
cfg.payload_size = 200;

Packet* pkt = packet_alloc(DIR_UPLINK, 1);
ip_generate_packet(pkt, &cfg);

// Print and verify
ip_print_header(pkt);
assert(ip_validate_checksum(pkt) == 1);
assert(pkt->length == 20 + 8 + 200); // IPv4 hdr + UDP hdr + payload
```

**The 3 things that must be true:**

1. `ip_validate_checksum()` returns 1 for every generated packet
2. `pkt->length == 28 + payload_size` (20 IP + 8 UDP + payload)
3. `ip_print_header()` shows correct src/dst IPs and ports

## How to verify loopback

```c
LoopbackQueue lb;
loopback_init(&lb);

TransportBlock tb;
memset(&tb, 0xAB, sizeof(tb));
tb.size = 100;

loopback_push(&lb, &tb);
assert(loopback_available(&lb) == 1);

TransportBlock out;
int r = loopback_pop(&lb, &out);
assert(r == 0);
assert(out.size == 100);
assert(loopback_available(&lb) == 0);
```

## Day 3 integration checklist — do these in order

**Step 1 — Compile everything together:**
```bash
make
# Must compile with zero errors
```

**Step 2 — Single round trip:**
```bash
./build/5g_l2_stack
# Look for: [Stack] Round trip OK: XXXX bytes verified
```

**Step 3 — If round trip fails, isolate the layer:**

Add this diagnostic between each layer call in `stack_run_once()`:
```c
printf("[DIAG] After PDCP TX: len=%u\n", ul_ip->length);
printf("[DIAG] After RLC TX: %d PDUs, first len=%u\n",
       num_pdus, (num_pdus>0) ? rlc_pdus[0]->length : 0);
printf("[DIAG] After MAC TX: tb.size=%u subhdrs=%u\n",
       ul_tb.size, ul_tb.num_subheaders);
printf("[DIAG] After MAC RX: %d PDUs extracted\n", dl_count);
printf("[DIAG] After RLC RX: complete=%d sdu_len=%u\n",
       complete, dl_sdu->length);
printf("[DIAG] After PDCP RX: len=%u\n", dl_sdu->length);
```
The first layer where the length looks wrong is where the bug is.

**Step 4 — Known bug to fix: reassembly buffer for large packets**

In `rlc.c`, change:
```c
#define REASM_BUFFER_SIZE   64
```
to:
```c
#define REASM_BUFFER_SIZE   256
```
This fixes the "Reassembly buffer full" error for 4096+ byte packets.

**Step 5 — Run profiling:**
```bash
./build/5g_l2_stack 2>/dev/null
# Copy the timing table output → send to P6
```

---

# P6 — Report + Profiling

## Architecture section (write on Day 1, not Day 3)

Use this diagram in your report:

```
Application (IP Dummy Generator)
          |
          v
       [ PDCP ]  — header compression, encryption (AES-128-CTR),
          |         integrity protection (AES-128-CMAC)
          v
       [ RLC  ]  — segmentation, sequence numbering, ARQ retransmission
          |
          v
       [ MAC  ]  — multiplexing, scheduling, transport block assembly
          |
          v
   [ TB Loopback ] — simulates network echo (UL → DL)
          |
          v  (reverse order, same layers)
       [ MAC RX ]
          |
       [ RLC RX ]
          |
       [ PDCP RX ]
          |
          v
     IP Packet (verified against original)
```

## Profiling table template (fill from P5's output on Day 3)

| Payload (bytes) | IP (µs) | PDCP (µs) | RLC (µs) | MAC (µs) | Total (µs) |
|----------------|---------|-----------|----------|---------|------------|
| 64             |         |           |          |         |            |
| 256            |         |           |          |         |            |
| 512            |         |           |          |         |            |
| 1024           |         |           |          |         |            |
| 4096           |         |           |          |         |            |
| 8192           |         |           |          |         |            |

## What to write about PDCP (tell P3 to confirm)

PDCP implements 3GPP TS 38.323. It prepends a 2-byte header (12-bit SN),
appends a 4-byte MAC-I integrity tag, and optionally encrypts the payload
using AES-128-CTR (NEA2 algorithm). The crypto library used is mbedTLS
(or NULL cipher for testing). State the source: mbedTLS is open source
under Apache 2.0 license.

## Report structure (5–15 pages)

1. Group Members and Roles (P1=RLC TX, P2=RLC RX, P3=PDCP, P4=MAC, P5=IP+Integration, P6=Report)
2. Architecture Overview (use diagram above)
3. Protocol Implementations
   - IP Generator
   - PDCP (state: used mbedTLS for crypto, cite 3GPP TS 38.323)
   - RLC AM (cite 3GPP TS 38.322)
   - MAC (cite 3GPP TS 38.321)
   - TB Loopback
4. Target System (OS: Ubuntu 24, compiler: gcc, language: C)
5. Profiling Results (table above + analysis)
6. Known Limitations and Future Work

---

# ALL MEMBERS — Day 3 Integration Rules

**Rule 1 — Order of integration (P5 leads):**
```
IP Generator  ← done first (P5)
     ↓
PDCP TX       ← integrated second (P3)
     ↓
RLC TX        ← integrated third (P1 = you)
     ↓
MAC TX        ← integrated fourth (P4)
     ↓
Loopback      ← done (P5)
     ↓
MAC RX → RLC RX → PDCP RX   ← all three together
```

**Rule 2 — Never change a function signature on Day 3.**
If you need to change an interface, message the group FIRST.

**Rule 3 — If your layer crashes, print before and after every function call:**
```c
printf("[DEBUG] calling rlc_tx_process...\n");
int n = rlc_tx_process(...);
printf("[DEBUG] rlc_tx_process returned %d\n", n);
```

**Rule 4 — The verification test is the final judge:**
```
[Stack] Round trip OK: XXXX bytes verified
```
If you see this, the whole stack is working correctly end-to-end.
If you see `VERIFICATION FAILED`, the data was corrupted somewhere — use the
diagnostic printfs in P5's integration checklist above to find which layer.

**Compile command (everyone):**
```bash
gcc -Wall -Wextra -g -I./include src/*.c -o build/5g_l2_stack -lm
```

**Run tests (P1):**
```bash
gcc -Wall -g -I./include tests/test_rlc.c src/rlc.c -o build/test_rlc && ./build/test_rlc
```
