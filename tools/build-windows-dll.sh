#!/bin/sh
# Cross-builds the Windows AMD64 library, dunnock.dll, with MinGW-w64 GCC (win32 threads) in the Debian image
# that CI pins (.github/workflows/ci.yml, job windows-dll):
#   build-windows-dll.sh <source tree> <output folder>
# apt fetches over plain http: the base image has no CA certificates, and apt checks the package signatures.
set -eu
source_dir=$1
out_dir=$2
apt-get update -qq
apt-get install -y -qq --no-install-recommends g++-mingw-w64-x86-64-win32 cmake make > /dev/null
dpkg-query -W g++-mingw-w64-x86-64-win32 cmake
cmake -S "$source_dir" -B /tmp/dunnock-build -DCMAKE_TOOLCHAIN_FILE="$source_dir/cmake/mingw-w64.cmake"
cmake --build /tmp/dunnock-build -j "$(nproc)"
cp /tmp/dunnock-build/dunnock.dll "$out_dir/"
# The DLLs it imports (system DLLs only, as the runtime is linked in), and its exports: exactly the four functions
# of include/dunnock.h.
x86_64-w64-mingw32-objdump -p "$out_dir/dunnock.dll" > /tmp/dunnock-dll.txt
grep 'DLL Name' /tmp/dunnock-dll.txt
exports=$(grep -o 'dunnock_[a-z_]*' /tmp/dunnock-dll.txt | sort -u | tr '\n' ' ')
echo "exports: $exports"
[ "$exports" = "dunnock_abi_version dunnock_build_info dunnock_compute dunnock_free " ]
