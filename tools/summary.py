#!/usr/bin/env python3
"""One line per scenario folder: what the FC sent and got back, and what each
ground received from the FC (frames, sequence gaps)."""
import json
import pathlib
import sys

d = pathlib.Path(sys.argv[1])
try:
    fc = json.loads((d / "fc.json").read_text())["fc_sim"]
except (OSError, ValueError, KeyError):
    print(f"{d.name}: FC NO RESULT (see {d.name}.txt)")
    sys.exit(1)
parts = [f"{d.name}: FC sent {fc['frames']} over {fc['link']}"]
back = {}
for k, v in fc["received"].items():
    sysid = k.split(":")[0]
    back[sysid] = back.get(sysid, 0) + v
parts.append("FC got back " + (", ".join(f"sysid {k}: {v}" for k, v in sorted(back.items())) or "nothing"))
bad = fc["bad_crc"]
for f in sorted(d.glob("ground-*.json")):
    try:
        g = json.loads(f.read_text())
    except ValueError:
        parts.append(f"{f.stem}: NO RESULT ({f.read_text()[:80]!r})")
        continue
    bad += g["bad_crc"]
    extra = f", connected after {g['connected_s']} s" if g.get("connected_s") is not None else ""
    parts.append(f"{g['ground']}: {g['fc_frames']} FC frames, {g['fc_seq_gaps']} gaps, sent {g['heartbeats_sent']} HB{extra}")
parts.append(f"bad CRC {bad}")
print(" | ".join(parts))
