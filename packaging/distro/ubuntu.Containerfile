# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

ARG BASE=ubuntu:26.04
FROM ${BASE}
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates build-essential cmake ninja-build git pkg-config python3 file dpkg-dev ccache \
      clang-22 lld-22 llvm-22-dev \
      nlohmann-json3-dev libopenxr-dev spirv-headers libvulkan-dev libvulkan-memory-allocator-dev \
      libsdl3-dev libsdl3-ttf-dev libcurl4-openssl-dev libssl-dev libyaml-dev libpng-dev \
      libelf-dev libminizip-dev zlib1g-dev libfontconfig-dev libfreetype-dev libglib2.0-dev \
      libgtk-4-dev libwebkitgtk-6.0-dev libsecret-1-dev libavcodec-dev libavutil-dev libswscale-dev \
      qt6-base-dev qt6-base-private-dev qt6-declarative-dev qt6-shadertools-dev qt6-svg-dev qt6-wayland-dev \
      qt6-wayland-private-dev libkirigami-dev libkf6windowsystem-dev \
 && rm -rf /var/lib/apt/lists/*
ENV PATH=/usr/lib/llvm-22/bin:$PATH CMAKE_PREFIX_PATH=/usr/lib/llvm-22
