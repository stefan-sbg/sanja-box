# A bare Debian with systemd, close to a fresh Raspberry Pi OS Lite. What the
# installer needs beyond that, it has to install itself.
FROM debian:trixie
RUN apt-get update && apt-get install -y --no-install-recommends \
    systemd systemd-sysv dbus python3 iproute2 procps
# systemd wants cgroup v2, which a host may not mount.
RUN printf '#!/bin/sh\numount -R /sys/fs/cgroup\nmount -t cgroup2 none /sys/fs/cgroup || exit 1\nexec /sbin/init\n' \
    > /boot-systemd && chmod +x /boot-systemd
STOPSIGNAL SIGRTMIN+3
CMD ["/boot-systemd"]
