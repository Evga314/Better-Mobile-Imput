#!/system/bin/sh
set -e

# Usage:
#   ./gd_touch_bench.sh <report_name> [hold_ms=37.3] [rel_ms=37.3] [cycles=108] [delay_s=5]
#   ./gd_touch_bench.sh [hold_ms=37.3] [rel_ms=37.3] [cycles=108] [delay_s=5] [report_name]
# Examples:
#   ./gd_touch_bench.sh vanilla_cbs
#   ./gd_touch_bench.sh stock_cbf
#   ./gd_touch_bench.sh bmi_cbf
#   ./gd_touch_bench.sh bmi_12_5 12.5 12.5 200 5

DOWNLOAD_DIR="/storage/emulated/0/Download"
RUN_NAME=""
HOLD_MS="37.3"
REL_MS="37.3"
CYCLES="108"
DELAY_S="5"

is_number() {
    case "$1" in
        ''|*[!0-9.]*) return 1 ;;
        *) return 0 ;;
    esac
}

if [ $# -ge 1 ]; then
    if is_number "$1"; then
        HOLD_MS="$1"
        [ $# -ge 2 ] && REL_MS="$2"
        [ $# -ge 3 ] && CYCLES="$3"
        [ $# -ge 4 ] && DELAY_S="$4"
        [ $# -ge 5 ] && RUN_NAME="$5"
    else
        RUN_NAME="$1"
        [ $# -ge 2 ] && HOLD_MS="$2"
        [ $# -ge 3 ] && REL_MS="$3"
        [ $# -ge 4 ] && CYCLES="$4"
        [ $# -ge 5 ] && DELAY_S="$5"
    fi
fi

if [ -z "$RUN_NAME" ]; then
    RUN_NAME="gd_touch_bench_$(date +%Y%m%d_%H%M%S)"
fi

case "$RUN_NAME" in
    *.txt) OUT_BASE="$RUN_NAME" ;;
    *)     OUT_BASE="${RUN_NAME}.txt" ;;
esac

case "$OUT_BASE" in
    /*) OUT_FILE="$OUT_BASE" ;;
    *)  OUT_FILE="${DOWNLOAD_DIR}/${OUT_BASE}" ;;
esac

PKG="com.geode.launcher"
GEODE_ROOT="/storage/emulated/0/Android/media/com.geode.launcher/game/geode"
PROBE_CFG="${GEODE_ROOT}/config/evga314.gd_touch_probe"
BMI_CFG="${GEODE_ROOT}/config/evga314.better_mobile_input"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

WAVE_BIN=""
if [ -x "$HOME/wave_test" ]; then
    WAVE_BIN="$HOME/wave_test"
elif [ -x "$SCRIPT_DIR/wave_test" ]; then
    WAVE_BIN="$SCRIPT_DIR/wave_test"
else
    echo "ERROR: wave_test binary not found in $HOME/wave_test or $SCRIPT_DIR/wave_test." >&2
    exit 1
fi

PID=$(su -c "pidof $PKG" | awk '{print $1}')
if [ -z "$PID" ]; then
    echo "GD ($PKG) is not running. Launch the game and try again."
    exit 1
fi

LOGF=$(ls -t "${GEODE_ROOT}/logs"/*.log 2>/dev/null | head -n 1 || true)

TMP_OUT="/data/local/tmp/gd_touch_bench_report.txt"
TS_FILE="/data/local/tmp/gd_touch_bench_ts.txt"
INJ_LOG="/data/local/tmp/gd_touch_bench_inj.txt"
SF_ENV="/data/local/tmp/gd_touch_bench_sf.txt"

su -c "dumpsys SurfaceFlinger 2>/dev/null | grep -iE 'app duration|sf duration|hwc min duration|mWorkDuration' | head -n 6 > '$SF_ENV'; chmod 644 '$SF_ENV'" || true

echo "=== GD Touch Bench ==="
echo "Report output : $OUT_FILE"
echo "PID=$PID | wave_test: hold=${HOLD_MS}ms rel=${REL_MS}ms cycles=${CYCLES}"
cat "$SF_ENV" 2>/dev/null || true

echo ""
echo "Switch to GD (level 154686609, mini-wave 4x Free Mode) - starting benchmark in ${DELAY_S}s..."
sleep "$DELAY_S"

LOG_OFFSET=0
if [ -n "$LOGF" ] && [ -f "$LOGF" ]; then
    LOG_OFFSET=$(wc -c < "$LOGF" | tr -d ' ')
fi

mkdir -p "$PROBE_CFG" "$BMI_CFG"
rm -f "$PROBE_CFG/probe.done" "$PROBE_CFG/probe_events.csv" "$PROBE_CFG/probe_trail.csv" "$PROBE_CFG/probe_frames.csv"
rm -f "$BMI_CFG/trace.done" "$BMI_CFG/trace_events.csv" "$BMI_CFG/trace_frames.csv"

touch "$PROBE_CFG/probe.arm"
touch "$BMI_CFG/trace.arm"
sleep 0.15

su -c "
dumpsys SurfaceFlinger --timestats -clear -enable >/dev/null 2>&1
'$WAVE_BIN' '$HOLD_MS' '$REL_MS' '$CYCLES' 0 > '$INJ_LOG' 2>&1
dumpsys SurfaceFlinger --timestats -dump > '$TS_FILE' 2>&1
dumpsys SurfaceFlinger --timestats -disable >/dev/null 2>&1
chmod 644 '$TS_FILE' '$INJ_LOG'
"

rm -f "$PROBE_CFG/probe.arm" "$BMI_CFG/trace.arm"
for _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    if [ -f "$PROBE_CFG/probe.done" ] || [ -f "$BMI_CFG/trace.done" ]; then
        sleep 0.15
        break
    fi
    sleep 0.1
done

mkdir -p "$(dirname "$OUT_FILE")"

python3 - \
    "$RUN_NAME" "$HOLD_MS" "$REL_MS" "$CYCLES" \
    "$PKG" "$TS_FILE" "$SF_ENV" "$INJ_LOG" \
    "$PROBE_CFG/probe_events.csv" "$PROBE_CFG/probe_trail.csv" "$PROBE_CFG/probe_frames.csv" \
    "$BMI_CFG/trace_events.csv" "$BMI_CFG/trace_frames.csv" \
    "${LOGF:-}" "$LOG_OFFSET" \
    "$OUT_FILE" <<'PY'
import csv, datetime, math, os, re, statistics, sys

(
    run_name, hold_s, rel_s, cyc_s,
    pkg, ts_path, sf_env_path, inj_path,
    p_ev_path, p_tr_path, p_fr_path,
    b_ev_path, b_fr_path,
    log_path, log_off_s,
    out_file
) = sys.argv[1:17]

hold_ms   = float(hold_s)
rel_ms    = float(rel_s)
cycles    = int(cyc_s)
log_off   = int(log_off_s)

buf = []
def emit(line=""):
    print(line)
    buf.append(line)

def pct(arr, p):
    if not arr: return 0.0
    s = sorted(arr)
    idx = (p / 100.0) * (len(s) - 1)
    lo = int(math.floor(idx))
    hi = int(math.ceil(idx))
    frac = idx - lo
    return s[lo] * (1.0 - frac) + s[hi] * frac

def avg(arr):
    return sum(arr) / len(arr) if arr else 0.0

def stdev(arr):
    return statistics.pstdev(arr) if len(arr) >= 2 else 0.0

# ------------------------------------------------------------------------------
# Header & Test Conditions
# ------------------------------------------------------------------------------
now_str = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
emit("============================================================")
emit(f" GD Touch Bench Report : {run_name}")
emit(f" Timestamp             : {now_str}")
emit("============================================================")
emit(f"Injection : Kernel uinput/evdev | hold={hold_ms:.3f} ms | rel={rel_ms:.3f} ms | cycles={cycles} ({cycles*2} edges)")
if os.path.exists(inj_path):
    for ln in open(inj_path, encoding="utf-8", errors="replace"):
        s = ln.strip()
        if s.startswith("Done!") or s.startswith("Virtual"):
            emit(f"Injector  : {s}")
if os.path.exists(sf_env_path):
    sf_lines = [ln.strip() for ln in open(sf_env_path, encoding="utf-8", errors="replace") if ln.strip()]
    if sf_lines:
        emit("SurfaceFlinger Timings:")
        for ln in sf_lines:
            emit(f"  {ln}")

# ------------------------------------------------------------------------------
# 1. SurfaceFlinger TimeStats
# ------------------------------------------------------------------------------
raw = open(ts_path, encoding="utf-8", errors="replace").read() if os.path.exists(ts_path) else ""
bucket_re = re.compile(r'(-?\d+(?:\.\d+)?)ms=(\d+)')
kv_re = re.compile(r'^\s*([A-Za-z0-9_ ]+?)\s*=\s*(.+?)\s*$')

def parse_hist(line):
    pairs = [(float(m.group(1)), int(m.group(2))) for m in bucket_re.finditer(line) if int(m.group(2)) > 0]
    pairs.sort(key=lambda x: x[0])
    return pairs

def hist_stats(pairs):
    if not pairs: return None
    total = sum(c for _, c in pairs)
    if total == 0: return None
    a = sum(v * c for v, c in pairs) / total
    def hp(p):
        target = max(1, int(round((p / 100.0) * total)))
        acc = 0
        for v, c in pairs:
            acc += c
            if acc >= target: return v
        return pairs[-1][0]
    return {"n": total, "avg": a, "p50": hp(50), "p95": hp(95), "p99": hp(99), "max": pairs[-1][0]}

glob_kv, glob_hists, layers = {}, {}, []
cur_layer, expect_hist = None, None
for line in raw.splitlines():
    s = line.strip()
    if not s: continue
    if s.startswith("layerName ="):
        cur_layer = {"name": s.split("=", 1)[1].strip(), "kv": {}, "hists": {}}
        layers.append(cur_layer); expect_hist = None; continue
    low = s.lower()
    if "histogram" in low and ("below" in low or ":" in low):
        expect_hist = s.split("histogram", 1)[0].strip() or s.rstrip(":")
        after = s.split(":", 1)[1].strip() if ":" in s else ""
        if "ms=" in after:
            (cur_layer["hists"] if cur_layer else glob_hists)[expect_hist] = parse_hist(after)
            expect_hist = None
        continue
    if expect_hist:
        if "ms=" in s:
            tgt = cur_layer["hists"] if cur_layer else glob_hists
            tgt[expect_hist] = sorted(tgt.get(expect_hist, []) + parse_hist(s), key=lambda x: x[0])
            continue
        expect_hist = None
    m = kv_re.match(s)
    if m:
        (glob_kv if cur_layer is None else cur_layer["kv"])[m.group(1).strip()] = m.group(2).strip()

def pick(d, *keys):
    for k in keys:
        for dk, dv in d.items():
            if dk.lower() == k.lower(): return dv
    return None

sf_fps = "?"
sf_dropped = "?"
sf_janky = "?"
sf_late = "?"
sf_frames = "?"
sf_p2p = None
sf_a2p = None
sf_l2p = None
sf_pres2pres = None

cands = []
for l in layers:
    if pkg in l["name"] and "Background for" not in l["name"]:
        try: tf = int((pick(l["kv"], "totalFrames") or "0").split()[0])
        except ValueError: tf = 0
        cands.append((tf, l))
cands.sort(key=lambda x: -x[0])
if cands:
    _, best = cands[0]
    kv = best["kv"]
    sf_frames  = pick(kv, "totalFrames") or "?"
    sf_fps     = pick(kv, "averageFPS") or "?"
    sf_dropped = pick(kv, "droppedFrames") or "0"
    sf_late    = pick(kv, "lateAcquireFrames", "lateAcquire") or "0"
    sf_janky   = pick(kv, "jankyFrames") or "0"
    for hk, hp in best["hists"].items():
        kl = hk.lower()
        st = hist_stats(hp)
        if kl == "post2present": sf_p2p = st
        elif kl == "acquire2present": sf_a2p = st
        elif kl == "latch2present": sf_l2p = st
        elif kl == "present2present": sf_pres2pres = st

# ------------------------------------------------------------------------------
# 2. Load Probe Data (prefer independent evga314.gd_touch_probe; fallback to BMI trace)
# ------------------------------------------------------------------------------
probe_events = []
probe_frames = []
probe_source = "none"

def normalize_ts(raw_ts, ref_sec):
    if raw_ts is None or raw_ts <= 0.0 or ref_sec <= 0.0:
        return None
    if abs(raw_ts - ref_sec) < 5.0:
        return raw_ts
    if abs(raw_ts * 1e-3 - ref_sec) < 5.0:
        return raw_ts * 1e-3
    if abs(raw_ts * 1e-9 - ref_sec) < 5.0:
        return raw_ts * 1e-9
    return None

if os.path.exists(p_ev_path) and os.path.getsize(p_ev_path) > 32:
    probe_source = "GD Touch Probe (read-only)"
    with open(p_ev_path, newline="") as f:
        for r in csv.DictReader(f):
            tq = float(r["t_queue"])
            rt = float(r["raw_ts"])
            te = float(r["t_exec"])
            ref = tq if tq > 0 else te
            tev = normalize_ts(rt, ref)
            probe_events.append({
                "push": int(r["push"]),
                "t_evdev": tev,
                "t_queue": tq if tq > 0 else None,
                "t_exec": te,
                "px": float(r["px"]),
                "py": float(r["py"]),
            })
    if os.path.exists(p_fr_path):
        with open(p_fr_path, newline="") as f:
            for r in csv.DictReader(f):
                probe_frames.append({
                    "t_frame": float(r["t_frame"]),
                    "dt_real_ms": float(r["dt_real_ms"]),
                    "px": float(r["px"]),
                    "py": float(r["py"]),
                })

# Also load BMI internal trace if present (for extra diagnostics)
bmi_events = []
bmi_frames = []
if os.path.exists(b_ev_path) and os.path.getsize(b_ev_path) > 32:
    with open(b_ev_path, newline="") as f:
        for r in csv.DictReader(f):
            bmi_events.append({k: (int(v) if k in ("push","step_idx","step_count","clamped") else float(v)) for k, v in r.items()})
    if os.path.exists(b_fr_path):
        with open(b_fr_path, newline="") as f:
            for r in csv.DictReader(f):
                bmi_frames.append({k: (int(v) if k in ("step_count","resync") else float(v)) for k, v in r.items()})

if not probe_events and bmi_events:
    probe_source = "BMI TraceCollector (fallback)"
    for e in bmi_events:
        probe_events.append({
            "push": e["push"],
            "t_evdev": e["t_evdev"],
            "t_queue": e["t_rx"],
            "t_exec": e["t_exec"],
            "px": e["px"],
            "py": e["py"],
        })
    for f in bmi_frames:
        probe_frames.append({
            "t_frame": f["t_frame"],
            "dt_real_ms": f["dt_real_ms"],
            "px": f["px"],
            "py": f["py"],
        })

# ------------------------------------------------------------------------------
# 3. Compute User-Friendly Metrics (True Sub-Tick Trail Vertices + Delays)
# ------------------------------------------------------------------------------
touch_to_queue_ms = []
touch_to_move_ms  = []
dn_move_ms        = []
up_move_ms        = []
hold_dur_ms       = []
rel_dur_ms        = []
all_err_ms        = []
up_ys             = []
dn_ys             = []
up_dys            = []
dn_dys            = []
vx_units_per_ms   = None
vertex_source     = "handleButton (tick-quantized fallback)"

# 3a. Extract touch delivery & Touch -> Wave Move latencies from probe_events
seg_ev = []
if len(probe_events) >= 4:
    segs = []
    cur = [probe_events[0]]
    for ev in probe_events[1:]:
        if ev["px"] >= cur[-1]["px"] - 0.01:
            cur.append(ev)
        else:
            segs.append(cur)
            cur = [ev]
    segs.append(cur)
    seg_ev = max(segs, key=len)

    for e in seg_ev:
        if e["t_evdev"] is not None:
            if e["t_queue"] is not None:
                d_q = (e["t_queue"] - e["t_evdev"]) * 1000.0
                if -1.0 <= d_q < 200.0:
                    touch_to_queue_ms.append(max(0.0, d_q))
            d_m = (e["t_exec"] - e["t_evdev"]) * 1000.0
            if -1.0 <= d_m < 200.0:
                d_m = max(0.0, d_m)
                touch_to_move_ms.append(d_m)
                if e["push"] == 1: dn_move_ms.append(d_m)
                else:              up_move_ms.append(d_m)

    t_first = seg_ev[0]["t_evdev"] if seg_ev[0]["t_evdev"] is not None else seg_ev[0]["t_exec"]
    t_last  = seg_ev[-1]["t_evdev"] if seg_ev[-1]["t_evdev"] is not None else seg_ev[-1]["t_exec"]
    dt_tot_ms = (t_last - t_first) * 1000.0
    dx_tot    = seg_ev[-1]["px"] - seg_ev[0]["px"]
    if dt_tot_ms > 50.0 and dx_tot > 10.0:
        vx_units_per_ms = dx_tot / dt_tot_ms

# 3b. Extract true sub-tick wave turning points from HardStreak::addPoint (probe_trail.csv)
trail_raw = []
if os.path.exists(p_tr_path) and os.path.getsize(p_tr_path) > 20:
    with open(p_tr_path, newline="") as f:
        for r in csv.DictReader(f):
            trail_raw.append({
                "t_add": float(r["t_add"]),
                "x": float(r["x"]),
                "y": float(r["y"]),
            })

turning_pts = []
if len(trail_raw) >= 6:
    # Longest contiguous attempt segment (x non-decreasing)
    t_segs = []
    cur = [trail_raw[0]]
    for pt in trail_raw[1:]:
        if pt["x"] >= cur[-1]["x"] - 0.01:
            cur.append(pt)
        else:
            t_segs.append(cur)
            cur = [pt]
    t_segs.append(cur)
    tseg = max(t_segs, key=len)

    # Collapse duplicate X and merge collinear points with identical vertical slope sign
    clean = [tseg[0]]
    for pt in tseg[1:]:
        if pt["x"] - clean[-1]["x"] > 0.02 or abs(pt["y"] - clean[-1]["y"]) > 0.02:
            clean.append(pt)

    # Identify strict slope reversals (troughs: - -> +, peaks: + -> -)
    cur_dir = 0
    for i in range(1, len(clean)):
        dx = clean[i]["x"] - clean[i - 1]["x"]
        dy = clean[i]["y"] - clean[i - 1]["y"]
        if dx <= 0.01 or abs(dy) <= 0.02:
            continue
        d = 1 if dy > 0 else -1
        if cur_dir == 0:
            cur_dir = d
        elif d != cur_dir:
            # clean[i - 1] is an exact turning point!
            kind = "P" if cur_dir > 0 else "T"
            turning_pts.append({"kind": kind, "x": clean[i - 1]["x"], "y": clean[i - 1]["y"], "t_add": clean[i - 1]["t_add"]})
            cur_dir = d

if len(turning_pts) >= 6:
    vertex_source = f"HardStreak::addPoint (exact sub-tick wave trail, {len(turning_pts)} vertices)"
    # Compute exact v_x from trail vertices if not already known from evdev timestamps
    if vx_units_per_ms is None:
        dt_tr = (turning_pts[-1]["t_add"] - turning_pts[0]["t_add"]) * 1000.0
        dx_tr = turning_pts[-1]["x"] - turning_pts[0]["x"]
        if dt_tr > 50.0 and dx_tr > 10.0:
            vx_units_per_ms = dx_tr / dt_tr

    # Cross-refine v_x using exact cycle sum when we have >= 10 alternating pairs of target cycles
    # (eliminates any 0.05% start/end quantization bias)
    pair_dxs = []
    for i in range(len(turning_pts) - 2):
        if turning_pts[i]["kind"] == turning_pts[i + 2]["kind"]:
            cdx = turning_pts[i + 2]["x"] - turning_pts[i]["x"]
            if vx_units_per_ms:
                est_ms = cdx / vx_units_per_ms
                if 0.6 * (hold_ms + rel_ms) <= est_ms <= 1.4 * (hold_ms + rel_ms):
                    pair_dxs.append(cdx)
    if len(pair_dxs) >= 10:
        vx_units_per_ms = avg(pair_dxs) / (hold_ms + rel_ms)

    for i in range(len(turning_pts) - 1):
        v0, v1 = turning_pts[i], turning_pts[i + 1]
        if v0["kind"] == v1["kind"]:
            continue
        dx = v1["x"] - v0["x"]
        dy = v1["y"] - v0["y"]
        if dx <= 0.0 or not vx_units_per_ms:
            continue
        dur = dx / vx_units_per_ms
        # Skip anomalous pre-test / post-test lead-in segments
        if v0["kind"] == "T" and v1["kind"] == "P":
            if dur < 0.3 * hold_ms or dur > 2.2 * hold_ms:
                continue
            dn_ys.append(v0["y"])
            up_ys.append(v1["y"])
            up_dys.append(dy)
            hold_dur_ms.append(dur)
            all_err_ms.append(abs(dur - hold_ms))
        elif v0["kind"] == "P" and v1["kind"] == "T":
            if dur < 0.3 * rel_ms or dur > 2.2 * rel_ms:
                continue
            dn_dys.append(abs(dy))
            rel_dur_ms.append(dur)
            all_err_ms.append(abs(dur - rel_ms))
elif len(seg_ev) >= 4:
    # Fallback when trail CSV is unavailable
    for i in range(len(seg_ev) - 1):
        e0, e1 = seg_ev[i], seg_ev[i + 1]
        if e0["push"] == e1["push"]:
            continue
        dx = e1["px"] - e0["px"]
        dy = e1["py"] - e0["py"]
        if dx <= 0.0:
            continue
        if e0["push"] == 1 and e1["push"] == 0:
            dn_ys.append(e0["py"])
            up_ys.append(e1["py"])
            up_dys.append(dy)
            if vx_units_per_ms:
                dur = dx / vx_units_per_ms
                hold_dur_ms.append(dur)
                all_err_ms.append(abs(dur - hold_ms))
        elif e0["push"] == 0 and e1["push"] == 1:
            dn_dys.append(abs(dy))
            if vx_units_per_ms:
                dur = dx / vx_units_per_ms
                rel_dur_ms.append(dur)
                all_err_ms.append(abs(dur - rel_ms))

# ------------------------------------------------------------------------------
# 4. Human-Readable Summary (Main Section)
# ------------------------------------------------------------------------------
emit("")
emit(f"=== 1. Summary Metrics (Source: {probe_source}) ===")
if not probe_events:
    emit("  [!] No in-game events recorded. Install tools/gd_touch_probe and make sure you are inside the level.")
else:
    emit(f"  Recorded Clicks : {len(probe_events)} edges ({len(hold_dur_ms)} UP / {len(rel_dur_ms)} DN half-cycles)")

    if all_err_ms:
        all_durs = hold_dur_ms + rel_dur_ms
        asym_ms = avg(hold_dur_ms) - avg(rel_dur_ms)
        emit("")
        emit(f"  [Click Timing Spread (ms) - {vertex_source}]")
        emit(f"    Error vs target ({hold_ms:.1f}ms) : avg={avg(all_err_ms):.2f} ms | p50={pct(all_err_ms,50):.2f} ms | p95={pct(all_err_ms,95):.2f} ms | max={max(all_err_ms):.2f} ms")
        emit(f"    Hold (UP) duration      : avg={avg(hold_dur_ms):.2f} ms | std={stdev(hold_dur_ms):.2f} ms | range=[{min(hold_dur_ms):.2f} .. {max(hold_dur_ms):.2f}] ms (span={max(hold_dur_ms)-min(hold_dur_ms):.2f} ms)")
        emit(f"    Release (DN) duration   : avg={avg(rel_dur_ms):.2f} ms | std={stdev(rel_dur_ms):.2f} ms | range=[{min(rel_dur_ms):.2f} .. {max(rel_dur_ms):.2f}] ms (span={max(rel_dur_ms)-min(rel_dur_ms):.2f} ms)")
        emit(f"    UP vs DN asymmetry      : {asym_ms:+.3f} ms")

    if len(up_ys) >= 2 and len(dn_ys) >= 2:
        net_dy = avg(up_dys) - avg(dn_dys)
        peak_drift   = up_ys[-1] - up_ys[0]
        peak_span    = max(up_ys) - min(up_ys)
        trough_drift = dn_ys[-1] - dn_ys[0]
        trough_span  = max(dn_ys) - min(dn_ys)
        emit("")
        emit("  [Wave Vertical Drift (GD units, 1 block = 30 units)]")
        emit(f"    Net dY per cycle : {net_dy:+.4f} units/cycle")
        emit(f"    Peak Y drift     : {peak_drift:+.2f} units ({peak_drift/30.0:+.2f} blocks) | total span={peak_span:.2f} units")
        emit(f"    Trough Y drift   : {trough_drift:+.2f} units ({trough_drift/30.0:+.2f} blocks) | total span={trough_span:.2f} units")

    emit("")
    emit("  [Input-to-Character & Input-to-Display Latency (ms)]")
    if touch_to_queue_ms:
        emit(f"    Touch -> Game Queue     : p50={pct(touch_to_queue_ms,50):.2f} ms | p95={pct(touch_to_queue_ms,95):.2f} ms | max={max(touch_to_queue_ms):.2f} ms")
    if touch_to_move_ms:
        emit(f"    Touch -> Wave Move      : p50={pct(touch_to_move_ms,50):.2f} ms | p95={pct(touch_to_move_ms,95):.2f} ms | max={max(touch_to_move_ms):.2f} ms")
        if dn_move_ms and up_move_ms:
            emit(f"      DOWN vs UP            : DOWN p50={pct(dn_move_ms,50):.2f} ms | UP p50={pct(up_move_ms,50):.2f} ms")
    else:
        emit("    Touch -> Wave Move      : N/A (game did not pass kernel timestamps to queueButton)")

    if sf_p2p:
        emit(f"    Render -> Display (SF)  : avg={sf_p2p['avg']:.2f} ms | p50={sf_p2p['p50']:.0f} ms | p95={sf_p2p['p95']:.0f} ms | max={sf_p2p['max']:.0f} ms")
        if touch_to_move_ms:
            e2e_p50 = pct(touch_to_move_ms, 50) + sf_p2p["avg"]
            e2e_p95 = pct(touch_to_move_ms, 95) + sf_p2p["p95"]
            emit(f"    Touch -> Display (est.) : p50 ~{e2e_p50:.2f} ms | p95 ~{e2e_p95:.2f} ms  (Touch->Move + SF post2present)")

# ------------------------------------------------------------------------------
# 5. Frame Pacing & SurfaceFlinger Details
# ------------------------------------------------------------------------------
emit("")
emit("=== 2. Display & Frame Stability (SurfaceFlinger) ===")
emit(f"  Global : total={pick(glob_kv,'totalFrames') or '?'} | missed={pick(glob_kv,'missedFrames') or '?'} | clientComp={pick(glob_kv,'clientCompositionFrames') or '?'} | janky={pick(glob_kv,'jankyFrames') or '?'}")
emit(f"  Game   : Frames={sf_frames} | avgFPS={sf_fps} | dropped={sf_dropped} | lateAcquire={sf_late} | janky={sf_janky}")
if sf_pres2pres:
    emit(f"  present2present : avg={sf_pres2pres['avg']:.2f} ms | p50={sf_pres2pres['p50']:.0f} | p95={sf_pres2pres['p95']:.0f} | max={sf_pres2pres['max']:.0f} ms")
if sf_p2p:
    emit(f"  post2present    : avg={sf_p2p['avg']:.2f} ms | p50={sf_p2p['p50']:.0f} | p95={sf_p2p['p95']:.0f} | max={sf_p2p['max']:.0f} ms")
if sf_a2p:
    emit(f"  acquire2present : avg={sf_a2p['avg']:.2f} ms | p50={sf_a2p['p50']:.0f} | p95={sf_a2p['p95']:.0f} | max={sf_a2p['max']:.0f} ms")
if sf_l2p:
    emit(f"  latch2present   : avg={sf_l2p['avg']:.2f} ms | p50={sf_l2p['p50']:.0f} | p95={sf_l2p['p95']:.0f} | max={sf_l2p['max']:.0f} ms")
if probe_frames:
    dts = [f["dt_real_ms"] for f in probe_frames if 0.5 < f["dt_real_ms"] < 200.0]
    if dts:
        emit(f"  Game drawScene  : avg={1000.0/avg(dts):.2f} FPS | dt p50={pct(dts,50):.2f} ms | p95={pct(dts,95):.2f} ms | max={max(dts):.2f} ms (n={len(dts)})")

# ------------------------------------------------------------------------------
# 6. BMI Internal Diagnostics (streamed directly from files, no ARG_MAX issues)
# ------------------------------------------------------------------------------
if bmi_events or bmi_frames:
    emit("")
    emit("=== 3. BMI Internal Diagnostics ===")
    if bmi_events:
        clamped = sum(e["clamped"] for e in bmi_events)
        emit(f"  CBF Events  : {len(bmi_events)} executed | clamped={clamped} ({100.0*clamped/len(bmi_events):.2f}%)")
    if bmi_frames:
        lags    = [f["sim_lag_ms"] for f in bmi_frames]
        perr    = [abs(f["phase_err_ms"]) for f in bmi_frames]
        resyncs = sum(f["resync"] for f in bmi_frames)
        emit(f"  SimClock    : sim_lag avg={avg(lags):.2f} ms (p95={pct(lags,95):.2f} ms) | max|phaseErr|={max(perr):.3f} ms | resyncs={resyncs}")

if log_path and os.path.exists(log_path):
    lm = ov = sl = qd = 0
    tail_lines = []
    with open(log_path, "rb") as f:
        f.seek(0, os.SEEK_END)
        fsize = f.tell()
        if log_off < fsize:
            f.seek(log_off)
            for raw_ln in f:
                ln = raw_ln.decode("utf-8", errors="replace").rstrip("\r\n")
                if "BMI:" in ln or "CBF-Trace:" in ln or "GDTouchProbe:" in ln:
                    if "LATCH MISS" in ln: lm += 1
                    if "FRAME OVERRUN" in ln: ov += 1
                    if "SLOW drawScene" in ln: sl += 1
                    if "Queue drain" in ln: qd += 1
                    tail_lines.append(ln)
                    if len(tail_lines) > 15:
                        tail_lines.pop(0)
    if tail_lines or lm or ov or sl or qd:
        emit("")
        emit("=== 4. Geode Log During Run ===")
        emit(f"  BMI Counters: LATCH_MISS={lm} | FRAME_OVERRUN={ov} | SLOW_DRAW={sl} | QUEUE_DRAIN={qd}")
        for ln in tail_lines:
            emit(f"  {ln}")

# ------------------------------------------------------------------------------
# 7. Compact Table Row for README / about.md
# ------------------------------------------------------------------------------
emit("")
emit("=== Compact Table Row ===")
spread_str = f"p95 {pct(all_err_ms,95):.2f} ms (max {max(all_err_ms):.2f} ms)" if all_err_ms else "N/A"
drift_str  = f"{(up_ys[-1]-up_ys[0]):+.2f} u (span {max(up_ys)-min(up_ys):.2f} u)" if len(up_ys) >= 2 else "N/A"
move_str   = f"p50 {pct(touch_to_move_ms,50):.2f} ms / p95 {pct(touch_to_move_ms,95):.2f} ms" if touch_to_move_ms else "N/A"
disp_str   = f"~{pct(touch_to_move_ms,50) + sf_p2p['avg']:.2f} ms (SF {sf_p2p['avg']:.2f} ms)" if (touch_to_move_ms and sf_p2p) else (f"SF {sf_p2p['avg']:.2f} ms" if sf_p2p else "N/A")
emit(f"| {run_name} | {spread_str} | {drift_str} | {move_str} | {disp_str} | {sf_fps} FPS (drop {sf_dropped}, jank {sf_janky}) |")

with open(out_file, "w", encoding="utf-8") as fout:
    fout.write("\n".join(buf) + "\n")

print("")
print(f"OK: Report saved to {out_file}")
PY

su -c "rm -f '$TS_FILE' '$INJ_LOG' '$SF_ENV'" || true
