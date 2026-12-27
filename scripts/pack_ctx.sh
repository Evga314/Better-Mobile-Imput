#!/system/bin/sh
set -e

DIR="${BMI_DIR:-$HOME/better-mobile-input}"
OUT="${1:-/storage/emulated/0/Download/bmi_ctx.txt}"

cd "$DIR"
python3 - "$OUT" <<'PY'
import pathlib, sys

out_path = pathlib.Path(sys.argv[1])
root = pathlib.Path(".")

paths = []
for fixed in ["mod.json", "CMakeLists.txt", ".gitignore"]:
    p = root / fixed
    if p.is_file():
        paths.append(p)

for sub in ["docs", "scripts", "java", "src"]:
    d = root / sub
    if d.is_dir():
        for p in sorted(d.rglob("*")):
            if not p.is_file():
                continue
            if p.name == "touch_bridge_dex.hpp" or p.suffix in {".bak", ".orig", ".rej", ".ttf", ".png", ".fnt"}:
                continue
            paths.append(p)

up = root / "third_party" / "cbf_upstream" / "UPSTREAM_BASE"
if up.is_file():
    paths.append(up)
ip = root / "third_party" / "cbf_upstream" / "INTEGRATION_POINTS.md"
if ip.is_file():
    paths.append(ip)

chunks = []
for p in paths:
    chunks.append(f"\n===== FILE: {p.as_posix()} =====\n")
    chunks.append(p.read_text(encoding="utf-8", errors="replace"))

out_path.parent.mkdir(parents=True, exist_ok=True)
out_path.write_text("".join(chunks), encoding="utf-8")
print(f"OK: {out_path} ({len(paths)} files, {out_path.stat().st_size // 1024} KB)")
PY
