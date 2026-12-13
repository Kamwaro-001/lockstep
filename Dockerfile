# Build with the same Debian release used at runtime so libc stays compatible.
FROM debian:bookworm-slim AS builder

ENV DEBIAN_FRONTEND=noninteractive
# 1. ADDED: autoconf automake libtool bison flex gawk (required by vcpkg to compile libpq)
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build git curl zip unzip tar pkg-config \
    ca-certificates perl python3 linux-libc-dev \
    autoconf automake libtool bison flex gawk \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /opt
RUN git clone --depth 1 https://github.com/microsoft/vcpkg.git \
    && ./vcpkg/bootstrap-vcpkg.sh -disableMetrics
ENV VCPKG_ROOT=/opt/vcpkg

WORKDIR /app
COPY vcpkg.json CMakeLists.txt ./
# 2. UPDATED: Prints the exact vcpkg failure log if any dependency fails to compile
RUN /opt/vcpkg/vcpkg install --triplet x64-linux --clean-after-build \
    || (cat /app/vcpkg_installed/vcpkg/issue_body.md; exit 1)

COPY . .
RUN cmake -S . -B build -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=/opt/vcpkg/scripts/buildsystems/vcpkg.cmake \
    && cmake --build build --parallel "$(nproc)" \
    && mkdir -p /runtime-libs \
    && ldd /app/build/lockstep | awk '$2 == "=>" {print $3}' | sort -u \
       | xargs -r -I '{}' cp '{}' /runtime-libs/

FROM debian:bookworm-slim AS runtime

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates tzdata stunnel4 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=builder /runtime-libs/ /usr/local/lib/
RUN ldconfig
COPY --from=builder /app/build/lockstep /app/lockstep
COPY --from=builder /app/config/config.runtime.json /app/config.runtime.json
COPY docker-entrypoint.sh /usr/local/bin/docker-entrypoint
RUN chmod 0755 /usr/local/bin/docker-entrypoint

ENV PORT=8080 \
    DROGON_CONFIG=/app/config.runtime.json
EXPOSE 8080

ENTRYPOINT ["/usr/local/bin/docker-entrypoint"]
CMD ["/app/lockstep"]
