# Debian Trixie like Raspberry Pi OS, with what bridge/install.sh installs.
FROM debian:trixie
RUN apt-get update && apt-get install -y --no-install-recommends \
    python3 python3-websockets pulseaudio libpulse0 \
 && rm -rf /var/lib/apt/lists/*
RUN useradd --create-home bridge && install -d -o bridge /run/sanja-bridge && chmod 777 /run
USER bridge
ENV PYTHONDONTWRITEBYTECODE=1
WORKDIR /repo/bridge
