# The benchmark image: dunnock built from this checkout, ironnest and PackingSolver from PyPI, Sparrow built from its
# tag, Deepnest (deepnest-next) and SVGnest at their commits with Playwright's Chromium, libnest2d at its commit behind
# drivers/libnest2d.cpp, and the 35 instances, each pinned by commit and sha256.
#
#   docker build -f benchmarks/Dockerfile -t dunnock-benchmarks .        (from the repository root)
#
# Every other program is fetched here and only here; none of their code is in this repository.

# dunnock's wheel, with the compiler of the released Linux wheels (GCC 14.2.1).
FROM quay.io/pypa/manylinux_2_28_x86_64@sha256:9555ba6c479fa69a2aa80ad1dc57154a60d562b19df159361d9379a02beb1e36 AS dunnock
COPY CMakeLists.txt pyproject.toml README.md LICENSE NOTICE /src/
COPY cmake /src/cmake
COPY include /src/include
COPY src /src/src
COPY python /src/python
COPY third_party /src/third_party
RUN /opt/python/cp312-cp312/bin/python -m pip install --no-cache-dir scikit-build-core==1.2.0 \
    && /opt/python/cp312-cp312/bin/python -m pip wheel --no-build-isolation --no-deps -w /wheel /src

# Deepnest's prebuilt no-fit polygon module needs GCC 13's C++ runtime (GLIBCXX_3.4.32); bookworm has GCC 12's. This
# stage only lends that runtime to the Deepnest runs (see the end of this file).
FROM gcc:13.4.0-bookworm@sha256:3617a214e52a25bde5375dc9503b5e67f01b6c7322a30137e2790aa8e6db5d1f AS gcc13

FROM python:3.13-slim-bookworm@sha256:f0fa218d5b06f9b9235024fa061cde2cb141f726de52134471053d2d9b5324a3

RUN apt-get update && apt-get install -y --no-install-recommends build-essential curl ca-certificates git \
    && rm -rf /var/lib/apt/lists/*
RUN curl -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain 1.92.0
ENV PATH=/root/.cargo/bin:$PATH

# Sparrow v0.3.0 (jagua-rs 1.0.0). Built without target-cpu=native, so every program runs the same instruction set.
RUN git clone --depth 1 --branch v0.3.0 https://github.com/JeroenGar/sparrow /opt/sparrow \
    && test "$(git -C /opt/sparrow rev-parse HEAD)" = c5e64b3b7a0e102de851f44c1f8dd2520a30633b \
    && cargo build --release --features only_final_svg --manifest-path /opt/sparrow/Cargo.toml

RUN pip install --no-cache-dir shapely==2.1.2 ironnest==0.6.2 packingsolver==0.1.1402

# SVGnest (the nesting core of Deepnest), plain JavaScript: its last commit, run in the headless Chromium that this
# Playwright version pins (harness.run_svgnest).
RUN git clone https://github.com/Jack000/SVGnest /opt/svgnest \
    && git -C /opt/svgnest checkout -q 1248dc21efd3f90d1aa52ba5785e27e5217ed2c9 \
    && test "$(git -C /opt/svgnest rev-parse HEAD)" = 1248dc21efd3f90d1aa52ba5785e27e5217ed2c9
RUN pip install --no-cache-dir playwright==1.65.3 && playwright install --with-deps chromium

# Deepnest: deepnest-next (the maintained application, 1.6.0-beta.1) at its commit, with the packages its lock file
# pins (Electron 45, its native no-fit polygon module, Playwright), on Node 22 and under Xvfb (harness.run_deepnest).
RUN curl -fsSLO https://nodejs.org/dist/v22.23.5/node-v22.23.5-linux-x64.tar.gz \
    && echo "c54118104acc524633b5abe106bbf44a53126ec8b4e5fa105cb92b5d7de8a1a1  node-v22.23.5-linux-x64.tar.gz" | sha256sum -c - \
    && tar -xzf node-v22.23.5-linux-x64.tar.gz -C /usr/local --strip-components=1 && rm node-v22.23.5-linux-x64.tar.gz
RUN apt-get update && apt-get install -y --no-install-recommends xvfb xauth libgtk-3-0 libnotify4 libnss3 libxss1 \
    libxtst6 libatspi2.0-0 libsecret-1-0 libgbm1 libasound2 libdrm2 && rm -rf /var/lib/apt/lists/*
RUN git clone https://github.com/deepnest-next/deepnest /opt/deepnest \
    && git -C /opt/deepnest checkout -q 6cbe75fdfa5c828c249bf9d2bd182cb7b402ac55 \
    && test "$(git -C /opt/deepnest rev-parse HEAD)" = 6cbe75fdfa5c828c249bf9d2bd182cb7b402ac55 \
    && cd /opt/deepnest && npm ci --no-audit --no-fund
# Electron 45 has no install script of its own: its binary comes with the first start, or with this.
RUN cd /opt/deepnest && node node_modules/electron/install.js && test -x node_modules/electron/dist/electron
RUN cd /opt/deepnest && npx tsc && test -f build/util/point.js

# libnest2d (header only) at its last commit, on Debian bookworm's Clipper 6.4.2, NLopt 2.7.1 and Boost 1.74. Built
# without -march=native, like Sparrow.
RUN apt-get update && apt-get install -y --no-install-recommends libpolyclipping-dev libnlopt-cxx-dev libboost-dev \
    && rm -rf /var/lib/apt/lists/* \
    && dpkg-query -W libpolyclipping-dev libnlopt-cxx-dev libboost-dev
RUN git clone https://github.com/tamasmeszaros/libnest2d /opt/libnest2d/source \
    && git -C /opt/libnest2d/source checkout -q 663daa69e1d7478669f714218e27681edbc96640 \
    && test "$(git -C /opt/libnest2d/source rev-parse HEAD)" = 663daa69e1d7478669f714218e27681edbc96640
COPY benchmarks/drivers/libnest2d.cpp /opt/libnest2d/driver.cpp
RUN g++ -O2 -std=c++17 -DLIBNEST2D_GEOMETRIES_clipper -DLIBNEST2D_OPTIMIZER_nlopt -DLIBNEST2D_THREADING_std \
    -I/opt/libnest2d/source/include -I/usr/include/polyclipping /opt/libnest2d/driver.cpp -o /opt/libnest2d/driver \
    -lpolyclipping -lnlopt -lpthread

# GCC 13.4's libstdc++ and libgcc for Deepnest alone: harness.run_deepnest puts this folder on its driver's library
# path. Every other program keeps bookworm's own.
COPY --from=gcc13 /usr/local/lib64/libstdc++.so.6.0.32 /opt/deepnest-lib/libstdc++.so.6
COPY --from=gcc13 /usr/local/lib64/libgcc_s.so.1 /opt/deepnest-lib/libgcc_s.so.1
RUN echo "0507967a8a2bd4bfe5e74921abb8b0275f26e470e1b10399f607910d52276776  /opt/deepnest-lib/libstdc++.so.6" | sha256sum -c - \
    && echo "9198e83ad0ea5370f82f82f232a8c70f2eff5c4ae54ef98ed5c0790b625b6181  /opt/deepnest-lib/libgcc_s.so.1" | sha256sum -c - \
    && LD_LIBRARY_PATH=/opt/deepnest-lib python -c "import ctypes; ctypes.CDLL('/opt/deepnest/node_modules/@deepnest/calculate-nfp/prebuilds/linux-x64/calculateNfp.uv1.glibc.node', mode=1)"

# The instances: the 23 public ones as Sparrow's tag has them, and the 12 held-out ones converted from the ESICUP
# datasets (CC0-1.0) at a fixed commit. instances.sha256 holds every file's digest.
COPY benchmarks/esicup.py benchmarks/instances.sha256 /opt/instances/
RUN cd /opt/instances && mkdir esicup public \
    && for name in dighe/dighe1 dighe/dighe2 han/han poly/poly1a poly/poly2a poly/poly2b poly/poly3a poly/poly3b \
       poly/poly4a poly/poly4b poly/poly5a poly/poly5b; do \
       curl -fsSL -o "esicup/${name#*/}.xml" \
       "https://raw.githubusercontent.com/ESICUP/datasets/154a8f006a8e72f65d734f2d1e36777f678f31f8/2d_irregular/$name.xml"; \
       done \
    && python esicup.py esicup held-out \
    && sed -n 's|^[0-9a-f]*  public/||p' instances.sha256 | while read -r name; do \
       cp "/opt/sparrow/data/input/$name" public/; done \
    && sha256sum -c --quiet instances.sha256

COPY --from=dunnock /wheel /tmp/wheel
RUN pip install --no-cache-dir /tmp/wheel/*.whl && rm -rf /tmp/wheel
COPY bench/nest_bench.py /app/bench/
COPY benchmarks/harness.py benchmarks/score.py /app/benchmarks/
COPY benchmarks/drivers/deepnest.js /app/benchmarks/drivers/
WORKDIR /app
