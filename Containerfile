# Linux build/test image for Kuchi (Podman or Docker compatible)
FROM docker.io/library/gcc:14-bookworm

RUN apt-get update \
 && apt-get install -y --no-install-recommends cmake ninja-build gdb \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /work/Kuchi
CMD ["bash"]
