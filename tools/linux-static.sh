#!/bin/sh
set -eu
apk add --no-cache build-base cmake ninja linux-headers ca-certificates
cmake -G Ninja -S . -B build-static -DCMAKE_BUILD_TYPE=MinSizeRel -DMYGROK_STATIC=ON
cmake --build build-static --target mygrok --parallel 3
