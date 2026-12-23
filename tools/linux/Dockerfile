# The build machine of the Linux package: Valve's Steam Runtime 3 "sniper" SDK (glibc 2.31, g++ 14), which the exe's
# minimum glibc comes from, plus the CMake and DXC its packages do not have. Used by tools/linux/release.sh.
FROM debian:trixie-slim AS dxc
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl
RUN curl -fsSLo /dxc.tar.gz https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/linux_dxc_2026_11_25.x86_x64.tar.gz \
    && echo "71ee050836a94a9086dd8dfae37c7aa82e7bec55743f4601c3c38d6fb648f005  /dxc.tar.gz" | sha256sum -c \
    && mkdir /dxc && tar -xzf /dxc.tar.gz -C /dxc
RUN curl -fsSLo /cmake.tar.gz https://github.com/Kitware/CMake/releases/download/v4.5.2/cmake-4.5.2-linux-x86_64.tar.gz \
    && echo "0a00a79ae6bf9f829d9b88a9b1a770db7a5d6fc188cc18cdec698916ec9c257a  /cmake.tar.gz" | sha256sum -c \
    && mkdir /cmake && tar -xzf /cmake.tar.gz -C /cmake --strip-components=1
# DXC's build wants a newer glibc than the SDK's: it runs on its own copy of it
RUN mkdir -p /opt/dxc/lib && cp /dxc/bin/dxc /opt/dxc/ && cp -L /dxc/lib/*.so /opt/dxc/lib/ \
    && for l in ld-linux-x86-64.so.2 libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1 libstdc++.so.6 libgcc_s.so.1; do \
           cp -L /lib/x86_64-linux-gnu/$l /opt/dxc/lib/; done \
    && printf '#!/bin/sh\nexec /opt/dxc/lib/ld-linux-x86-64.so.2 --library-path /opt/dxc/lib /opt/dxc/dxc "$@"\n' > /opt/dxc/run \
    && chmod +x /opt/dxc/run /opt/dxc/dxc /opt/dxc/lib/ld-linux-x86-64.so.2

FROM registry.gitlab.steamos.cloud/steamrt/sniper/sdk@sha256:ee829e4437aa6470b1c094ce52b99f4723ac4b32ccd0c8e13e8750a9949d728c
COPY --from=dxc /opt/dxc /opt/dxc
COPY --from=dxc /cmake /opt/cmake
RUN ln -s /opt/dxc/run /usr/local/bin/dxc
ENV PATH=/opt/cmake/bin:$PATH CC=gcc-14 CXX=g++-14 HOME=/tmp
