#!/bin/sh
# Builds dunnock from a checkout without CMake: the flags, defines and sources of its CMakeLists.txt.
#
#   sh build.sh CHECKOUT OUT_DIR
#
# Writes OUT_DIR/libdunnock-<variant>.dylib (.so on Linux) for the release build and for the experiment builds
# of the ablation. Each experiment build sets one compiler flag that docs/experiments.md lists.
set -eu
SRC=$(cd "$1" && pwd)
OUT=$2
mkdir -p "$OUT"
C2=$SRC/third_party/clipper2/CPP/Clipper2Lib
FLAGS="-O2 -ffp-contract=off -fno-fast-math -fvisibility=hidden -fvisibility-inlines-hidden"
VERSION=$(sed -n 's/^__version__ = "\(.*\)"$/\1/p' "$SRC/python/dunnock/__init__.py")
DIGEST=$(cd "$SRC" && find include src third_party -type f | LC_ALL=C sort | xargs shasum -a 256 | shasum -a 256 | cut -d' ' -f1)
case "$(uname)" in Darwin) EXT=dylib; LINK=-dynamiclib ;; *) EXT=so; LINK=-shared ;; esac

build() {  # name, extra flags
  name=$1; shift
  # shellcheck disable=SC2086
  ${CXX:-c++} -std=c++17 -fPIC $FLAGS "$@" \
    -DDUNNOCK_VERSION="\"$VERSION\"" -DDUNNOCK_SOURCE_SHA256="\"$DIGEST\"" \
    -DDUNNOCK_DEPENDENCIES="\"clipper2=Clipper2_2.0.1@21ebba05db8894f0c7217ad35ea518080f324946\"" \
    -DDUNNOCK_FLAGS="\"$FLAGS $*\"" \
    -I"$SRC/include" -I"$C2/include" $LINK -o "$OUT/libdunnock-$name.$EXT" \
    "$SRC"/src/*.cpp "$C2/src/clipper.engine.cpp" "$C2/src/clipper.offset.cpp"
  echo "built $name"
}

build release &
build no-beam -DPNC_BEAM_SHARE=0 &
build no-squeeze -DPNC_CONSTRUCT_ONLY=1 &
build no-compaction -DPNC_COMPACT=0 &
build coarse-outlines -DPNC_FIDELITY=0 &
wait
