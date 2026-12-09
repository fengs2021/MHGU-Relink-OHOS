#!/usr/bin/env bash
# Install the signed HAP on a device over hdc.
#
#   HAP        path to the signed .hap
#   DEVICE     hdc target (default 127.0.0.1:5555)
#   HDC        hdc binary (default: hdc on PATH)
#
# Example: HAP=build/mhgu/MHGU-OM-v180-signed.hap DEVICE=192.168.1.10:45957 bash ohos/scripts/install.sh
set -e
HAP=${HAP:?need HAP (the signed .hap)}
DEVICE=${DEVICE:-127.0.0.1:5555}
HDC=${HDC:-hdc}
$HDC tconn "$DEVICE" > /dev/null 2>&1 || true
$HDC -t "$DEVICE" install -r "$HAP"
