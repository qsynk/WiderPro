#!/bin/bash
# Builds every variant. BLOOD=<folder of the 0.0.30 release> ./build.sh
set -e
cd "$(dirname "$0")"; K=$PWD; O=$K/out; mkdir -p $O
export PATH=${BLOOD:-$HOME/.blood/bin}:$PATH BLOOD_JOBS=2
# the variant with Blood's overflow checks left on is generated from the same source
rm -rf wpk_checked; mkdir wpk_checked; cp wpk/package.blood wpk/lib.blood wpk_checked/
sed -i '/^@overflow(wrap)$/d; s/\(s[argb]\) += \(.*\) - \(.*\)$/\1 = \1 + \2 - \3/; s/\(sum\[[^]]*\]\) += \(.*\) - \(.*\)$/\1 = \1 + \2 - \3/' wpk_checked/lib.blood
(cd wpk && blood build wpk --emit cdylib --emit-header $O/wpk.h -o $O/libwpk.so \
        && blood build wpk --emit staticlib -o $O/libwpk.a \
        && BLOOD_CPU=generic blood build wpk --emit cdylib -o $O/libwpk_generic.so)
(cd wpk_checked && blood build wpk --emit cdylib -o $O/libwpk_checked.so)
CARGO_TARGET_DIR=$O/rs-base cargo build --release -j2 --manifest-path rs/Cargo.toml
CARGO_TARGET_DIR=$O/rs-v3 RUSTFLAGS="-C target-cpu=x86-64-v3" cargo build --release -j2 --manifest-path rs/Cargo.toml
CXXF="-std=c++20 -O3 -DNDEBUG -ffp-contract=off -fPIC -shared -fvisibility=hidden -pthread"
g++ $CXXF cpp/ck.cpp -o $O/libck_base.so
g++ $CXXF -march=x86-64-v3 cpp/ck.cpp -o $O/libck_v3.so
clang++ $CXXF cpp/ck.cpp -o $O/libck_clang_base.so
clang++ $CXXF -march=x86-64-v3 cpp/ck.cpp -o $O/libck_clang_v3.so
g++ -std=c++20 -O2 cpp/harness.cpp -o $O/harness -ldl
g++ -std=c++20 -O2 -I$O cpp/border.cpp $O/libwpk.a $O/rs-v3/release/librkern.a -o $O/border -lpthread -ldl -lm
g++ -std=c++20 -O2 -fPIC -I$O cpp/qtcheck.cpp $(pkg-config --cflags Qt6Gui) $O/libwpk.a $O/rs-v3/release/librkern.a \
    $(pkg-config --libs Qt6Gui) -o $O/qtcheck -lpthread -ldl -lm
# Cross builds, from wpk/: blood build wpk --emit staticlib --target linux-arm64 -o x.a        (works on Linux)
#                         blood build wpk --emit cdylib --target windows-x64 -o x.dll         (needs the MSVC SDK)
