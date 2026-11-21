#!/usr/bin/env bash
# openhouse518: the driver, built from upstream's source at one commit plus this folder's patches, the way
# upstream's own build server builds its Windows package (.github/workflows/build.yml, scripts/build-windows.sh:
# Ubuntu 24.04, MinGW-w64 with the posix thread model, vcpkg at the baseline in vcpkg.json). Runs inside the
# container build-driver-518.ps1 starts; nothing here touches the PC.
#   /src.git   the fork's .git, read only (it has upstream's commits)
#   /patches   this folder, read only
#   /cache     kept between runs: OpenVR's headers, vcpkg and the packages it built
#   /out       what comes out: driver_lighthouse.dll, VERSION.txt, BUILD.txt, the test programs
# Usage: build-in-container.sh <upstream commit> [tag in the version, default 518]
set -euo pipefail
commit=$1
tag=${2:-518}
openvr_tag=${OPENVR_TAG:-v2.15.6}
jobs=${VCPKG_MAX_CONCURRENCY:-12}

export DEBIAN_FRONTEND=noninteractive
echo "== tools"
apt-get update -qq
apt-get install -y -qq --no-install-recommends ca-certificates git cmake ninja-build pkg-config mingw-w64 python3 curl zip unzip tar make g++ >/dev/null
# std::thread needs MinGW's posix thread model (Ubuntu defaults to win32).
update-alternatives --set x86_64-w64-mingw32-gcc /usr/bin/x86_64-w64-mingw32-gcc-posix >/dev/null
update-alternatives --set x86_64-w64-mingw32-g++ /usr/bin/x86_64-w64-mingw32-g++-posix >/dev/null
git config --global --add safe.directory '*'
git config --global advice.detachedHead false

echo "== OpenVR headers $openvr_tag"
if [[ ! -f /cache/openvr-$openvr_tag/headers/openvr.h ]]; then
  git clone -q --depth 1 --branch "$openvr_tag" https://github.com/ValveSoftware/openvr.git "/cache/openvr-$openvr_tag"
fi
mkdir -p /usr/include/openvr
cp "/cache/openvr-$openvr_tag"/headers/*.h /usr/include/openvr/

echo "== source at $commit"
rm -rf /work/openhouse
mkdir -p /work/openhouse
cd /work/openhouse
git init -q
git fetch -q /src.git refs/remotes/upstream/master
git checkout -q "$commit"
for patch in /patches/*.patch; do
  git apply --whitespace=nowarn "$patch"
  echo "applied $(basename "$patch")"
done

echo "== vcpkg at the baseline"
baseline=$(python3 -c "import json; print(json.load(open('vcpkg.json'))['builtin-baseline'])")
root=/cache/vcpkg
[[ -d $root/.git ]] || git clone -q https://github.com/microsoft/vcpkg.git "$root"
git -C "$root" fetch -q origin
git -C "$root" checkout -q "$baseline"
[[ -x $root/vcpkg ]] || "$root/bootstrap-vcpkg.sh" -disableMetrics >/dev/null
export VCPKG_ROOT=$root VCPKG_DEFAULT_BINARY_CACHE=/cache/vcpkg-binary VCPKG_MAX_CONCURRENCY=$jobs VCPKG_DISABLE_METRICS=1
mkdir -p "$VCPKG_DEFAULT_BINARY_CACHE"
triplet=x64-mingw-static-release
installed=/cache/installed-windows
"$root/vcpkg" install --x-manifest-root=/work/openhouse --x-install-root="$installed" \
  --overlay-triplets=/work/openhouse/cmake/triplets --triplet=$triplet --x-feature=tests --x-feature=viewer | tail -n 4

echo "== build"
export OPENHOUSE_BUILD_TAG=$tag
cmake -S . -B build-win64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$root/scripts/buildsystems/vcpkg.cmake" \
  -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=/work/openhouse/cmake/mingw-w64.cmake \
  -DVCPKG_TARGET_TRIPLET=$triplet -DVCPKG_OVERLAY_TRIPLETS=/work/openhouse/cmake/triplets -DVCPKG_INSTALLED_DIR="$installed" \
  -DCMAKE_BUILD_TYPE=Release -DVCPKG_MANIFEST_MODE=OFF -DVCPKG_APPLOCAL_DEPS=OFF \
  -DOPENVR_INCLUDE_DIR=/usr/include/openvr \
  -DLH_BUILD_TESTS=ON -DLH_BUILD_VIEWER=ON -DLH_BUILD_TOOLS=ON >/dev/null
cmake --build build-win64 -j"$jobs" | tail -n 3

echo "== out"
rm -rf /out/*
mkdir -p /out/tests
# As upstream's package script does: stripped, and nothing but Windows' own DLLs imported.
x86_64-w64-mingw32-strip --strip-unneeded -o /out/driver_lighthouse.dll build-win64/openvr/lighthouse/bin/win64/driver_lighthouse.dll
cp build-win64/VERSION.txt /out/VERSION.txt
cp build-win64/lh_*test*.exe /out/tests/ 2>/dev/null || true
{
  echo "version: $(cat build-win64/VERSION.txt)"
  echo "upstream commit: $(git rev-parse HEAD)"
  echo "patches: $(cd /patches && ls *.patch | tr '\n' ' ')"
  echo "compiler: x86_64-w64-mingw32-g++ $(x86_64-w64-mingw32-g++ -dumpfullversion) (posix threads), Ubuntu $(. /etc/os-release && echo "$VERSION_ID")"
  echo "vcpkg baseline: $baseline"
  echo "OpenVR headers: $openvr_tag"
  echo "imports: $(x86_64-w64-mingw32-objdump -p /out/driver_lighthouse.dll | sed -n 's/.*DLL Name: *//p' | tr '\n' ' ')"
  echo "sha256: $(sha256sum /out/driver_lighthouse.dll | cut -d' ' -f1)"
} > /out/BUILD.txt
cat /out/BUILD.txt
