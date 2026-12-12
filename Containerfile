# Linux build/test image for Kuchi (Podman or Docker compatible)
FROM docker.io/library/gcc:14-bookworm

# mingw-w64: cross-compile CHECK of the Windows backend only (x86_64-w64-mingw32-gcc); it cannot be run here.
RUN apt-get update \
 && apt-get install -y --no-install-recommends cmake ninja-build gdb mingw-w64 \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /work/Kuchi
CMD ["bash"]
