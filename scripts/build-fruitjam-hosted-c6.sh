#!/usr/bin/env bash
# Build the ESP32-C6 without accessing hardware. Run from the repository root:
# docker run --rm -v "${PWD}:/src" -w /src espressif/idf:v5.5.4@sha256:b9f2d6ea1c19e0c9f7959bdb74a9e3c775642f9d0f3b841937c5fa3363db892b bash scripts/build-fruitjam-hosted-c6.sh
set -euo pipefail

tag=v3.1.0
commit=235aca95b52e3501b55eeb610b0275d288edc8c2
root=$(cd "$(dirname "$0")/.." && pwd)
dest=${1:-"$root/buildroot-output-docker-images"}
mkdir -p "$dest"
dest=$(cd "$dest" && pwd)
board_config="$root/board/adafruit/adafruit_fruit_jam_rp2350/hosted-c6/sdkconfig.defaults"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

git clone --quiet --depth 1 --branch "$tag" --recurse-submodules --shallow-submodules \
    https://github.com/espressif/esp-hosted-mcu.git "$work/esp_hosted"
cd "$work/esp_hosted"
test "$(git rev-parse HEAD)" = "$commit"
export SOURCE_DATE_EPOCH=$(git show -s --format=%ct HEAD)
cd examples/wifi/sta/cp

# IDF loads the target-specific sdkconfig.defaults.esp32c6 automatically.
idf.py -D IDF_TARGET=esp32c6 -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;$board_config" build

# Reject obsolete Kconfig names and incorrect bus/role defaults before exporting.
while IFS= read -r setting; do
    case "$setting" in
        CONFIG_*=*) grep -Fqx "$setting" sdkconfig || { echo "Missing $setting" >&2; exit 1; };;
    esac
done < "$board_config"
for setting in CONFIG_ESP_HOSTED_CP_RPC_V2=y CONFIG_ESP_HOSTED_CP_FEAT_WIFI=y \
        CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y 'CONFIG_IDF_TARGET="esp32c6"' \
        '# CONFIG_BT_ENABLED is not set'; do
    grep -Fqx "$setting" sdkconfig || { echo "Missing $setting" >&2; exit 1; }
done

name=fruitjam-esp32c6-esp-hosted-3.1.0
idf.py merge-bin -o "$work/$name.bin"
python -m esptool --chip esp32c6 image_info build/eh_cp_wifi_sta.bin
test "$(wc -c < "$work/$name.bin")" -le 4194304
cp "$work/$name.bin" "$dest/$name.bin"
cp sdkconfig "$dest/$name.sdkconfig"
(cd "$dest" && sha256sum "$name.bin" > "$name.bin.sha256" && cat "$name.bin.sha256")
