# PlatformIO toolchain, so nothing has to be installed on the host (see AGENTS.md).
# g++ builds the native unit tests; the ESP32 toolchain is downloaded by PlatformIO on first use.
FROM python:3.12-slim
RUN apt-get update \
    && apt-get install -y --no-install-recommends g++ git \
    && rm -rf /var/lib/apt/lists/*
RUN pip install --no-cache-dir platformio==6.1.18
WORKDIR /firmware/esp32-node
CMD ["pio", "test", "-e", "native"]
