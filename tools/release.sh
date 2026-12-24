#!/bin/sh
# Builds the firmware and publishes it as a GitHub release the sticks can find,
# then updates the gh-pages branch: the browser installer, and the files sticks update from.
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

# Installer: separate parts, so reinstalling keeps the stick's saved settings.
W=$(mktemp -d)
B=.pio/build/m5stickc
cp site/index.html "$D/latest.json" "$W/"
cp "$B/bootloader.bin" "$B/partitions.bin" "$D/firmware.bin" "$W/"
cp "$(find "$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions" -name boot_app0.bin | head -1)" "$W/"
touch "$W/.nojekyll"
cat > "$W/manifest.json" <<J
{"name":"TallyStick","version":"$V","new_install_prompt_erase":true,"builds":[{"chipFamily":"ESP32","parts":[
{"path":"bootloader.bin","offset":4096},{"path":"partitions.bin","offset":32768},
{"path":"boot_app0.bin","offset":57344},{"path":"firmware.bin","offset":65536}]}]}
J
U=$(git config user.name); M=$(git config user.email); R=$(git remote get-url origin)
cd "$W"
git init -q -b gh-pages
git add -A
git -c user.name="$U" -c user.email="$M" commit -q -m "Installer for TallyStick $V"
git push -q -f "$R" gh-pages
echo "Installer updated: https://zacstudios.github.io/TallyStick/"
