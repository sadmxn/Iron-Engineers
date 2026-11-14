#!/bin/bash
# Build a minimal static OpenCV for the BeagleY-AI on the Debian host.
# Result: ./opencv-arm64 (pass its lib/cmake/opencv4 folder as OpenCV_DIR).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
VERSION=4.10.0

if [ ! -d "$HERE/opencv" ]; then
    git clone --depth 1 --branch "$VERSION" https://github.com/opencv/opencv.git "$HERE/opencv"
fi

cmake -S "$HERE/opencv" -B "$HERE/build-opencv-arm64" \
    -DCMAKE_TOOLCHAIN_FILE="$HERE/aarch64-toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$HERE/opencv-arm64" \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_LIST=core,imgproc,imgcodecs,videoio,calib3d \
    -DWITH_V4L=ON \
    -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_GTK=OFF -DWITH_QT=OFF \
    -DBUILD_JPEG=ON -DBUILD_PNG=ON -DBUILD_ZLIB=ON \
    -DWITH_TIFF=OFF -DWITH_WEBP=OFF -DWITH_OPENEXR=OFF -DWITH_OPENJPEG=OFF -DWITH_JASPER=OFF \
    -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_OPENCL=OFF -DWITH_TBB=OFF -DWITH_EIGEN=OFF \
    -DWITH_PROTOBUF=OFF -DBUILD_PROTOBUF=OFF -DWITH_ADE=OFF \
    -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF

cmake --build "$HERE/build-opencv-arm64" -j"$(nproc)"
cmake --install "$HERE/build-opencv-arm64"
echo "Installed to $HERE/opencv-arm64"