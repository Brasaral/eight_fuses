#!/bin/sh
# Headers SDL3 needs to build its X11, Wayland, audio and gamepad support (it
# loads the libraries themselves at run time), plus the build tools.
set -e
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  ninja-build pkg-config \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev \
  libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev \
  libegl1-mesa-dev libgl1-mesa-dev libgles2-mesa-dev libdrm-dev libgbm-dev \
  libasound2-dev libpulse-dev libpipewire-0.3-dev \
  libudev-dev libdbus-1-dev libibus-1.0-dev
