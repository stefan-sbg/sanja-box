# The link between the box and the Spotify Bridge

One TCP connection carries everything between the box and the Spotify Bridge
(ADR 0005): control messages in both directions and the sound. The box finds the bridge over mDNS (`_sanja-bridge._tcp`) and opens the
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
| 0x20 | SOUND | bridge | whole sample frames: 16-bit little-endian, left and right, 44.1 kHz |
| 0x21 | MARKER | bridge | a JSON object with a `type`, in line with the sound |
| 0x22 | CREDIT | box | how many more bytes of sound the box takes (4 bytes) |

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
| `spotify` | bridge | `loggedIn` (boolean): whether the bridge is logged in to the Child's Spotify Account; `soloistDaysLeft` (whole number, optional): days until its build of Soloist expires, 0 once it has, missing while unknown. Sent right after WELCOME and on every change. |
| `tone` | box | Starts a stream with the bridge's test tone: 30 Tracks of a minute, then the end. |
| `play` | box | Starts a stream with a Spotify Context: `context` (its URI), `index` (the Track to start with, 0 = first) and `offsetMs`, see [Contexts](#contexts). |
| `skip` | box | Goes on elsewhere in the Context of the current stream, in a new one: `to` is `next`, `previous` or `restart`; `heardIndex` and `heardMs` say what was heard last, see [Skipping](#skipping). |
| `pause`, `resume` | box | The box is paused, or goes on, in this stream. |
| `lost` | bridge | The bridge cannot go on with this stream: `reason` is `takeover` if somebody plays something else on the Child's Spotify Account, and missing otherwise. See [Contexts](#contexts). |
| `stop` | box | The box wants nothing more of this stream. |
| `stats` | box | How playback goes, for the bridge's log, see [Reports](#reports). |

## Streams

The box chooses the stream number: a new, higher one with every start and skip
it asks for, counted from 1 on every connection or simply counted on. The
number is in the header of the control message that asks, of every SOUND and
MARKER frame that answers it, and of CREDIT, `stop` and `stats`. A new stream
replaces the one before. The box throws away sound and markers with another
number than the current one, so nothing of the old stream is heard however much
of it is still under way. A stream ends with its connection; the box asks anew
on the next one.

### Contexts

For a Spotify Card the box first sends `play` and CREDIT and then starts the
Context on Soloist through Spotify's Web API, so the bridge knows what to
expect. It sends sound only once Soloist reports after the `play` that it plays
this Context; whatever Soloist played before is paused and never sent. If the
Web API refuses, the box sends `stop`.

`index` is the box's: Soloist does not say which Track of a Context it plays, so
the bridge counts Track changes from there. Offset and duration are Soloist's.
If Soloist starts well before `offsetMs`, Spotify has ignored where to start
(its Web API only promises that for albums and playlists). The Context is
sent all the same, but without `track` markers, so the box keeps its Position.

With `pause` the bridge pauses Soloist; sound that Soloist had delivered by then
still belongs to the stream and is sent when there is credit. `resume` goes on
from exactly there. The end comes after the last Track, also if Autoplay
follows, of which nothing is sent.

`lost` says that the Context cannot go on, also while paused; only a new `play`,
with a new start through the Web API, brings more. There are two cases:

- With the `reason` `takeover`, another device of the account plays, or somebody
  has started another Context or put a Track into the queue. The box is silent at
  once, throws away what it has buffered, keeps the Position and shows the purple
  hint. Only the Card starts the Context again.
- Without a reason, Soloist was restarted or logged out. The box plays what it
  has (its 10 s begin then, see [Interruptions](#interruptions)) and asks for
  nothing more in this stream.

What follows the last Track by itself is the end and not a takeover.

### Skipping

With `skip` the box starts a new stream, so the old Track is silent at once,
and the Context stays as it is: there is no start through the Web API and no
`stop` before. The new stream plays, also if the old one was paused.

The box decides between `previous` and `restart` by what was heard; Soloist is
up to 2.5 s ahead, sometimes in the next Track already. `heardIndex` and
`heardMs` are where the skip counts from. They are missing if nothing of the
current stream was heard and the bridge has not said yet where it goes; then
the skip counts from where the one before goes. So quick presses add up.

The bridge gives Soloist one command at a time and sends the next only once
Soloist has reported the effect, so a late report never counts for another
skip. Before going back it seeks to 0, as Soloist restarts a Track that has
played for 3 s.

What PulseAudio still held of the old Track comes out of the pipe first, also
after Soloist has gone on. The gap while Soloist loads the new Track shows where
it ends. If Soloist loads so fast that there is none (under 50 ms), the bridge
leaves out as much as could be old: rather up to 46 ms of the new Track are
lost than the old one is heard.

As soon as it is certain where the skip goes, before Soloist is there, the
bridge sends a `track` marker (`durationMs` 0 if unknown) as the first thing in
the stream. **The first markers in the answer to a `skip` count at once**, not
with their first sound: the box then has the right Position whatever happens
next. Until then it keeps the one from before the skip. Another marker comes with
the sound.

`next` on the last Track of the Context goes on where it was heard. The bridge
knows the last Track from Soloist's queue: no Track of the Context is left in
it. While Soloist has not said what follows the current Track, the bridge asks
and waits; after 3 s it takes the Track for the last one, as Autoplay must never
be heard.

Soloist may have left the Context already when the box still hears the end of
the last Track: for Autoplay, which it may report as a Context of its own. Then
the bridge takes it back to the last Track first. This is no takeover, even if
Soloist cannot go back: then the skip ends in a `lost` without a reason, and the
box starts the Context anew where the skip went.

If Soloist shows no effect for 3 s, the bridge tries once more. After another
3 s it sends `lost`. It also answers a `skip` with `lost` if there is no Context
to go on with. After `lost` the box does not send `skip`.

### Spotify apps

Only a Card starts something. Whatever else Soloist plays, with or without a box
and also right after the service has started, is never sent and is paused, at
most every 2 s. Between `play` and Soloist's report that the Context plays,
nothing is paused, because that could hit the start the box is waiting for.

Within the Card's Context a Spotify app may be used, and that is no takeover:

- Another Track: the box plays it and counts its Position from there.
- Seeking: the sound follows, but the Position is off until the next Track,
  because it counts what was heard.
- Pausing: Soloist stays paused, and the box runs out of sound. If nobody lets
  it go on within 10 s, the box pauses, see [Interruptions](#interruptions).
- Play while the box is paused: Soloist is paused again.

The volume in a Spotify app has no effect: Soloist runs with
`--volume-passthrough`, and the bridge sets the volume it shows back to 100.

### Interruptions

Two rules, one on each side:

- **The bridge, after 5 s:** Soloist says that it plays, but only digital
  silence or nothing at all comes. The bridge sends it back (`seek`) to where
  the silence began, once until something is heard again. A `track` marker with
  the same `index` tells the box that the place has moved back. The first 5 s of
  silence are sent like any sound, as they may be music; what is still silent
  after the `seek` is not.
- **The box, after 10 s:** nothing was heard although it should have been:
  since the last sound (silence that is sent counts as sound), since Spotify
  accepted the start, or since `resume` or `skip`. The cause does not matter. A pause and
  the end of the Context do not count, and neither does waiting for the Web
  API's answer. The box sends `stop`, if the link is still there, pauses, keeps
  its Position and flashes red.

Nothing starts by itself after that. Play or the Card starts the Context anew
at the Position, as a new stream, and also if the stream was lost while paused;
Next and Prev do nothing until then. During a skip the Position is where it
goes, or the one before it if the bridge has not said that yet. The bridge's
rule does not apply on the way there; a skip has its own, see
[Skipping](#skipping).
A `track` marker that nothing followed counts for the Position then.

So music that is completely silent for longer than about 15 s may pause
(ADR 0005).

### Credit

A stream starts without credit. The box sends CREDIT right after asking and
then whenever it has room again, at least 16 KB at a time; the amounts add up.
Only the payload of SOUND counts, not markers. The bridge never sends more than
that; the box closes the connection if it does, and also if sound comes after
the end marker or is not made of whole sample frames. The bridge closes it on
a stream number that is not a new one.

The box counts room by what was *heard*: sound stays in the buffer until the
output has played it, so that pausing can silence the output at once and
resuming continues with exactly the next sound.

### Markers

They stand between the SOUND frames they belong between and count when the
sound before them has been heard (for a skip see [Skipping](#skipping)).

| `type` | Fields |
| --- | --- |
| `track` | `index` (0 = first in the Content), `offsetMs` and `durationMs` (both 0 if missing): the sound from here on belongs to this Track, from this offset. A stream starts with one, unless the Track is not known (see [Contexts](#contexts)). |
| `end` | The Content is over; nothing follows. |

Unknown types are ignored; markers that are not JSON, or lack a number, close
the connection.

### Pace and buffer

The box plays once 0.5 s is buffered (or the end has come) and holds 2.25 s:
2 s for gaps, the rest for what is in its output and under way. The bridge
sends the first 0.5 s at up to 4 times the speed of playback and the rest at
1.1 times, until the credit, and thus the box's clock, sets the pace. After a
dropout the box waits for 0.5 s again.

### Reports

The box sends `stats` every 10 s while it plays, after a dropout and at the end
of a stream. All fields are whole numbers:

| Field | |
| --- | --- |
| `heardMs` | heard of this stream |
| `bufferedMs`, `lowestMs` | sound left before silence: now, and the least since the last report |
| `dropouts`, `silentMs` | how often the sound ran out and how long it was silent altogether, since the box was switched on |
| `signal` | the Wi-Fi signal in dBm |
