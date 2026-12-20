#!/bin/bash
# Install the ST7701S panel fix overlay and enable it for U-Boot.
# Run on the board from anywhere: bash tools/install_panel_fix.sh
# Takes effect on the next reboot.  Original environment is kept as
# /boot/ubootEnv.txt.bak-panel.
set -euo pipefail

DIR=$(cd "$(dirname "$0")" && pwd)
SUDO=${SUDO:-sudo}
DTBO="$DIR/panel-fix.dtbo"
NAME=tb4117-panel-fix.dtbo
ENV=/boot/ubootEnv.txt

test -f "$DTBO" || { echo "missing $DTBO" >&2; exit 1; }
test -f "$ENV" || { echo "missing $ENV (not the official lckfb image?)" >&2; exit 1; }

$SUDO install -d -m 755 /boot/overlays
$SUDO install -m 644 "$DTBO" "/boot/overlays/$NAME"
# clean up the earlier filename used while testing the reset timing
$SUDO rm -f /boot/overlays/tb4117-panel-timing.dtbo

$SUDO python3 - "$ENV" "$NAME" <<'PY'
import os, shutil, sys
env, name = sys.argv[1], sys.argv[2]
bak = env + ".bak-panel"
if not os.path.exists(bak):
    shutil.copy2(env, bak)
lines = open(env, encoding="utf-8").read().splitlines()
out, tokens = [], []
for line in lines:
    if line.startswith("overlays="):
        for tok in line.split("=", 1)[1].split():
            if tok not in (name, "tb4117-panel-timing.dtbo") and tok not in tokens:
                tokens.append(tok)
    else:
        out.append(line)
tokens.append(name)
out.append("overlays=" + " ".join(tokens))
with open(env, "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(out) + "\n")
print("ubootEnv overlays:", " ".join(tokens))
PY

sync
ls -l "/boot/overlays/$NAME"
echo "panel fix installed; reboot to apply (Backup: $ENV.bak-panel)"
