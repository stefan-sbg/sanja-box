# The link between the box and the Spotify Bridge

One TCP connection carries everything between the box and the Spotify Bridge
(ADR 0005): control messages in both directions and, once supported, the
sound. The box finds the bridge over mDNS (`_sanja-bridge._tcp`) and opens the
connection. It is authenticated but not encrypted, and meant for the home
network only.

`api/bridge-link.json` holds test vectors that both ends are checked against.
Change them, this file, `components/bridge_link` (the box's end) and
`bridge/sanja_bridge/link.py` (the bridge's end) together.

## Frames

Everything is sent in frames; numbers are big-endian.

| Bytes | Field |
| --- | --- |
| 1 | type |
| 1 | flags: 0, ignored by the receiver |
| 2 | payload length |
| 4 | stream number; 0 for frames that belong to no stream |
| n | payload |

A payload has at most 256 bytes before both sides are authenticated and at
most 4096 bytes after. Whoever receives a longer one closes the connection.

| Type | Name | From | Payload |
| --- | --- | --- | --- |
| 0x01 | HELLO | box | `SNJB`, version (1 byte), box nonce (32 bytes) |
| 0x02 | CHALLENGE | bridge | `SNJB`, version, bridge nonce (32 bytes) |
| 0x03 | PROOF | box | the box's HMAC (32 bytes) |
| 0x04 | WELCOME | bridge | the bridge's HMAC (32 bytes) |
| 0x05 | REFUSED | bridge | `SNJB`, version, reason (1 byte), seconds to wait (2 bytes) |
| 0x10 | HEARTBEAT | both | empty |
| 0x11 | CONTROL | both | a JSON object with a `type` |
| 0x20 | SOUND | bridge | planned: 16-bit little-endian stereo samples, 44.1 kHz |
| 0x21 | MARKER | bridge | planned: a JSON object, in line with the sound (Track change, end) |
| 0x22 | CREDIT | box | planned: how many more bytes of sound the box takes (4 bytes) |

After the handshake, a receiver ignores frame types, control messages and JSON
fields it does not know. New ones therefore need no new version; changing the
meaning of an existing one does.

## Handshake

1. The box sends HELLO with a fresh random nonce.
2. The bridge answers with CHALLENGE and its own fresh nonce.
3. The box sends PROOF. The bridge checks it.
4. The bridge sends WELCOME. The box checks it. The link is open.

A proof is HMAC-SHA256, compared in constant time, with

- key: the Pairing Code in its normal form, 12 characters from
  `ABCDEFGHJKLMNPQRSTUVWXYZ23456789` without dashes (60 random bits);
- message: `sanja-bridge-link box` or `sanja-bridge-link bridge` (whoever
  proves), the version byte, the box's nonce, the bridge's nonce.

The code itself is never sent. The box proves first, so a stranger who
connects to the bridge learns nothing to try codes against.

The bridge refuses with REFUSED and closes the connection. Reasons: 1 unknown
version (the version byte is the bridge's), 2 wrong code, 3 too many attempts.
The header and the first five bytes of HELLO and REFUSED stay the same in every
version, so that this answer is always understood.

Wrong attempts are slowed down per address: after the n-th in a row the bridge
does not look at another one for 2^(n-1) seconds, at most 60. They are
forgotten 2 minutes after the last one. A connection that is not authenticated
within 5 s is closed; at most 8 may be waiting, and a further one displaces the
oldest. The box gives a handshake 5 s too.

After a wrong code the box itself tries again only every 5 minutes, so that the
bridge has forgotten it when a Parent enters another code. It looks for a bridge
it cannot reach every 5 s.

An authenticated connection replaces the previous one, so a restarted box gets
back in at once.

## Liveness

Each side sends HEARTBEAT every 5 s and gives the connection up when nothing
at all has arrived for 15 s.

For this to work next to the sound, **the box must never stop reading**, also
while paused with a full buffer. That is what CREDIT is for: the bridge sends
only as much sound as the box has room for, instead of filling the TCP window
and blocking heartbeats and control messages behind it.

## Control messages

| `type` | From | Fields |
| --- | --- | --- |
| `spotify` | bridge | `loggedIn` (boolean): whether the bridge is logged in to the Child's Spotify Account. Sent right after WELCOME and on every change. |

## Streams (planned)

The box chooses the stream number: a new, higher one with every start and skip
it asks for. The number is in the header of the control message that asks, of
every SOUND and MARKER frame that answers it, and of CREDIT. Sound with
another number than the current one is thrown away.
