# The tools of the linux job of .github/workflows/macos-pkg.yml, for tests/macos/local/linux.sh: Ubuntu 24.04
# (the runner's), the Rust toolchain of porting/common/rust/rust-toolchain.toml (RUST_CHANNEL, which
# linux.sh reads from it), Node 22, GTK and WebKitGTK for kompou-gui, bsdtar, 7-Zip and hfsprogs. rcodesign
# (apple-codesign 0.29.0, MPL-2.0) and the lsbom of stuckliste (stuckliste-cli 0.4.3, GPL-3.0) are built
# from crates.io with their locked dependencies, so that the image works on arm64 and x86_64 alike. The
# image is for running these tools on this machine: it is not pushed or given to others.
FROM node:22-bookworm-slim AS node

FROM ubuntu:24.04
ARG RUST_CHANNEL
ENV DEBIAN_FRONTEND=noninteractive \
    RUSTUP_HOME=/usr/local/rustup \
    CARGO_HOME=/usr/local/cargo \
    PATH=/usr/local/cargo/bin:$PATH

RUN test -n "$RUST_CHANNEL" \
 && apt-get update -qq \
 && apt-get install -y -qq --no-install-recommends \
      build-essential pkg-config cmake git curl ca-certificates python3 rsync \
      libgtk-3-dev libwebkit2gtk-4.1-dev libarchive-tools 7zip hfsprogs libpcsclite-dev \
 && rm -rf /var/lib/apt/lists/*

COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/local/lib/node_modules /usr/local/lib/node_modules
RUN ln -s ../lib/node_modules/npm/bin/npm-cli.js /usr/local/bin/npm \
 && ln -s ../lib/node_modules/npm/bin/npx-cli.js /usr/local/bin/npx \
 && node --version && npm --version

RUN curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs \
      | sh -s -- -y --no-modify-path --profile minimal --default-toolchain "$RUST_CHANNEL" \
 && rustc --version

RUN cargo install apple-codesign --version 0.29.0 --locked \
 && cargo install stuckliste-cli --version 0.4.3 --locked --root /opt/stuckliste \
 && rm -rf "$CARGO_HOME/registry/src" \
 && rcodesign --version
