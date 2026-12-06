#!/bin/sh
# Desktop test of bh_vklayer: builds the layer and bh_vktest, runs the test "game" at 640x360 upscaled to
# 2340x1080 (the S24 Ultra's display) on lavapipe with the Khronos validation layer, once per upscaler, and
# saves a screenshot of each output (shot-<run>.raw, BHS1 format; raw2png.py makes PNGs). The "live" run
# starts with FSR 1 and switches to GSR through the control file.
# In an image with gcc, glslang-tools, libvulkan-dev, mesa-vulkan-drivers and vulkan-validationlayers:
#   docker run --rm -u $(id -u) -v <repo>/tools/vklayer:/src:ro -v <empty out dir>:/work <image> sh /src/test/run.sh
# Options (env): W, H (game size), PPM (a binary PPM picture instead of the test pattern), FRAMES.
set -e
OUT=${OUT:-/work}
cd "$OUT"
export HOME=/tmp
gcc -shared -fPIC -O2 -fvisibility=hidden -Wall -Werror -Wl,-z,defs -o /tmp/libbh_vklayer.so /src/bh_vklayer.c -lm -lpthread
gcc -O2 -Wall -Werror -o /tmp/bh_vktest /src/test/bh_vktest.c -lvulkan
mkdir -p /tmp/layers
cat > /tmp/layers/bh.json <<J
{"file_format_version":"1.0.0","layer":{"name":"VK_LAYER_BH_upscale","type":"GLOBAL","library_path":"/tmp/libbh_vklayer.so",
 "api_version":"1.3.0","implementation_version":"1","description":"BunnerHub test"}}
J
export VK_ADD_LAYER_PATH=/tmp/layers VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation:VK_LAYER_BH_upscale \
  VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json BH_VKLAYER=1 BH_VKLAYER_OUT=2340x1080 BH_VKLAYER_SHARP=0.25
IN="-w ${W:-640} -h ${H:-360}"
[ -n "$PPM" ] && IN="-i $PPM"
for run in fsr gsr live; do
  start=fsr; [ $run = gsr ] && start=gsr
  echo "algo=$start" > ctl-$run.txt
  ( sleep 2; printf 'algo=%s\nshot=1\n' $start > ctl-$run.tmp; mv ctl-$run.tmp ctl-$run.txt
    if [ $run = live ]; then sleep 2; printf 'algo=gsr\nshot=2\n' > ctl-$run.tmp; mv ctl-$run.tmp ctl-$run.txt; fi ) &
  BH_VKLAYER_ALGO=$start BH_VKLAYER_STATUS=$OUT/status-$run.txt BH_VKLAYER_CONTROL=$OUT/ctl-$run.txt \
    BH_VKLAYER_SHOT=$OUT/shot-$run.raw timeout 90 /tmp/bh_vktest $IN -n ${FRAMES:-400} > log-$run.txt 2>&1 ||
    echo "exit $?" >> log-$run.txt
  wait
done
