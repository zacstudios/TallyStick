#!/bin/sh
# Builds the firmware and publishes it as a GitHub release the sticks can find.
set -eu
cd "$(dirname "$0")/.."
V=$(sed -n 's/^#define FW_VERSION "\(.*\)"/\1/p' src/main.cpp)
[ -z "$(git status --porcelain)" ] || { echo "Commit your changes first."; exit 1; }
pio run -e m5stickc
if strings .pio/build/m5stickc/firmware.bin | grep -q -F "$HOME"; then echo "The firmware contains your folder names. Not publishing."; exit 1; fi
D=$(mktemp -d)
cp .pio/build/m5stickc/firmware.bin "$D/"
printf '{"version":"%s","size":%s,"sha256":"%s"}\n' "$V" "$(wc -c < "$D/firmware.bin" | tr -d ' ')" \
  "$(shasum -a 256 "$D/firmware.bin" | cut -d' ' -f1)" > "$D/latest.json"
cat "$D/latest.json"
gh release create "v$V" "$D/firmware.bin" "$D/latest.json" --repo zacstudios/TallyStick --title "TallyStick $V" --notes "${1:-}"
