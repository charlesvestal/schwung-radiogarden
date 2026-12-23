FROM docker.io/library/debian:bookworm-slim

RUN apt-get update && apt-get install -y \
    gcc-aarch64-linux-gnu \
    make \
    curl ca-certificates xz-utils \
    && rm -rf /var/lib/apt/lists/*

ENV CROSS_PREFIX=aarch64-linux-gnu-
WORKDIR /build
