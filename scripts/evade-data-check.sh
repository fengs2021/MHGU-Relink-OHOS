#!/usr/bin/env bash
# 绝对回避"游戏数据不完整"假设的判定实验：
#   把手机的 date(exefs+romfs) 拉下来，在 PC 上用 windows-mhgurecomp 加载它跑绝对回避。
#   PC+手机数据也一帧死 => 数据问题实锤；正常飞 => 数据没问题，问题在 OHOS 端。
# 用法：bash scripts/evade-data-check.sh   (需要手机 hdc 在线)
set -e
WS=/mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace
H=$WS/tools/hdc-oh/hdc.exe
T=${MHGU_DEVICE:-192.168.2.247:45957}
PCGAME=/mnt/e/game/windows-mhgurecomp/data
OUT=$WS/build/ref-038/phone-date

$H tconn $T 2>&1 | head -1
$H list targets | grep -q . || { echo "phone offline"; exit 1; }

echo "[1/4] pull the phone's date folder (this can take a while)..."
rm -rf "$OUT"; mkdir -p "$OUT"
# launcher game dir is /storage/Users/currentUser/Download/MHGU/date = a file-service path;
# pull the physical copies via the app sandbox view if present, else ask the file service:
$H shell "ls /storage/Users/currentUser/Download/MHGU/date" >/dev/null 2>&1 && {
  $H shell "tar -cf /data/local/tmp/date.tar -C /storage/Users/currentUser/Download/MHGU ." 2>/dev/null || true
}
# app-sandbox route (always works): the game dir is mirrored under files/game too when direct mode off;
# try both and let the user pick if ambiguous
if [ ! -s /data/local/tmp/date.tar ] 2>/dev/null; then
  $H -t $T shell "tar -cf /data/local/tmp/date.tar -C '$B1/haps/entry/files/game' ." 2>/dev/null || true
fi
mkdir -p /data/local/tmp 2>/dev/null || true
$H -t $T file recv /data/local/tmp/date.tar /tmp/date.tar 2>&1 | tail -1
mkdir -p "$OUT" && tar -xf /tmp/date.tar -C "$OUT"
echo "[2/4] compare with the PC data (file count + size)..."
echo "PC  : $(find $PCGAME -type f | wc -l) files, $(du -sh $PCGAME | cut -f1)"
echo "PHONE: $(find "$OUT" -type f | wc -l) files, $(du -sh "$OUT" | cut -f1)"
diff <(cd $PCGAME && find . -type f | sort) <(cd "$OUT" && find . -type f | sort) > $WS/build/ref-038/date-file-diff.txt || true
echo "file list diff -> $WS/build/ref-038/date-file-diff.txt ($(wc -l < $WS/build/ref-038/date-file-diff.txt) lines)"
echo "[3/4] run windows-mhgurecomp with the PHONE's data..."
echo "    MANUAL STEP: launch windows-mhgurecomp with game folder = $OUT"
echo "    then trigger the Absolute Evade and watch: does it fly, or end after one frame?"
echo "[4/4] done. conclusion: fly=data OK (OHOS-side issue); 1-frame=data problem confirmed."
