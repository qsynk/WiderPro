#!/bin/bash
# After build.sh: timing + byte comparison, memory, border checks.
cd "$(dirname "$0")/out"
L="blood=./libwpk.so:bk blood-checked=./libwpk_checked.so:bk blood-generic=./libwpk_generic.so:bk
   rust-repo=./rs-base/release/librkern.so:rk rust-v3=./rs-v3/release/librkern.so:rk
   gcc-base=./libck_base.so:ck gcc-v3=./libck_v3.so:ck clang-base=./libck_clang_base.so:ck clang-v3=./libck_clang_v3.so:ck"
for t in 1 2; do BLOOD_THREADS=$t taskset -c 0,1 ./harness run 41 $t $L; done
for k in blur diff fill; do for t in 1 2; do [ $k$t = diff2 ] && continue
  for v in ./libwpk.so:bk ./rs-v3/release/librkern.so:rk ./libck_clang_v3.so:ck; do
    echo -n "${v%:*} "; BLOOD_THREADS=$t taskset -c 0,1 ./harness mem $k $t 100 "x=$v"; done; done; done
BLOOD_THREADS=2 taskset -c 0,1 ./border
BLOOD_THREADS=2 taskset -c 0,1 ./qtcheck
