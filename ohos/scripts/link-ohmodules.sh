#!/usr/bin/env bash
# Link the hand-made NAPI module into oh_modules (ohpm is not available on this machine).
set -eo pipefail
ROOT=${1:?need project root}
cd "$ROOT"
rm -rf oh_modules entry/oh_modules
T="$ROOT/entry/src/main/cpp/types/libmhgu"
mkdir -p entry/oh_modules/.ohpm/libmhgu.so@1.0.0/oh_modules
mkdir -p entry/oh_modules
ln -sfn "$T" entry/oh_modules/.ohpm/libmhgu.so@1.0.0/oh_modules/libmhgu.so
ln -sfn "$T" entry/oh_modules/libmhgu.so
for p in entry/oh_modules/libmhgu.so/index.d.ts; do
  [ -f "$p" ] || { echo "link-mhgu-ohmodules: broken $p" >&2; exit 1; }
done
echo "link-mhgu-ohmodules: ok"
