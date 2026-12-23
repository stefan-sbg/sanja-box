"""Announces the bridge over mDNS, so the box finds it without an IP address.

The Raspberry Pi already runs Avahi, which owns mDNS there, so this asks Avahi
instead of answering queries itself.
"""

import asyncio
import logging

from . import link

log = logging.getLogger(__name__)

NAME = "Sanja Bridge"
SERVICE_TYPE = "_sanja-bridge._tcp"
RETRY_S = 1
LONGEST_RETRY_S = 60


async def announce(port: int) -> None:
    """Keeps the announcement up until cancelled."""
    command = ["avahi-publish-service", NAME, SERVICE_TYPE, str(port), f"version={link.VERSION}"]
    retry_s = RETRY_S
    while True:
        started = asyncio.get_running_loop().time()
        try:
            # Its output is not needed: it repeats what it was told to announce.
            process = await asyncio.create_subprocess_exec(*command, stdout=asyncio.subprocess.DEVNULL)
        except OSError as error:
            log.error("cannot announce the bridge, so no box will find it: %s; is avahi-utils installed?", error)
            return
        try:
            status = await process.wait()
        finally:
            if process.returncode is None:
                process.terminate()
                await process.wait()
        if asyncio.get_running_loop().time() - started > LONGEST_RETRY_S:
            retry_s = RETRY_S
        log.warning("the mDNS announcement ended (%s), trying again in %s s; is avahi-daemon running?", status, retry_s)
        await asyncio.sleep(retry_s)
        retry_s = min(2 * retry_s, LONGEST_RETRY_S)
