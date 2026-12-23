# The rehearsal machine: Debian Trixie like the Raspberry Pi OS, with real
# PulseAudio. systemctl is a stand-in, a container has no systemd.
FROM debian:trixie
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates iproute2 libpulse0 procps pulseaudio python3 python3-websockets sudo \
 && rm -rf /var/lib/apt/lists/*
RUN useradd --create-home pi && echo 'pi ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/pi
COPY systemctl /usr/local/sbin/systemctl
RUN chmod 755 /usr/local/sbin/systemctl
USER pi
ENV PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin PYTHONDONTWRITEBYTECODE=1
WORKDIR /test1
