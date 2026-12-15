#!/usr/bin/env bash
# Regenerates docs/wiring.svg and the top-level wiring.png (needs Google Chrome).
set -euo pipefail
cd "$(dirname "$0")"
ROOT=$(cd ../.. && pwd)
python3 make_wiring.py
CHROME="${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}"
TMP=$(mktemp -d)
cat > "$TMP/page.html" <<EOF
<!doctype html><html><head><style>html,body{margin:0;background:#fbfaf7}</style></head>
<body><img src="file://$ROOT/docs/wiring.svg" width="2200" height="1330"></body></html>
EOF
"$CHROME" --headless=new --disable-gpu --hide-scrollbars --allow-file-access-from-files \
  --force-device-scale-factor=1 --window-size=2200,1330 \
  --screenshot="$ROOT/wiring.png" "file://$TMP/page.html" 2>/dev/null
rm -rf "$TMP"
echo "wrote $ROOT/wiring.png"
