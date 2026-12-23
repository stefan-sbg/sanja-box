# Test 1: Soloist on the Raspberry Pi

A guided script that tells a Parent whether Spotify's Soloist works with the
Child's Spotify Account, before the Spotify Bridge is built on it
([ADR 0005](../../docs/adr/0005-spotify-through-a-bridge-with-soloist.md)).
It needs a Raspberry Pi 5 with Raspberry Pi OS Lite 64-bit (Trixie), no box.
Its prompts and its report are in German.

## Running it on the Raspberry Pi

    sudo apt install git
    git clone https://github.com/stefan-sbg/sanja-box.git
    sanja-box/bridge/test1/test1.sh

Have ready: a phone with the Spotify app logged in with the Child's account, in
the same network; a Soloist API key; the Client ID of the Spotify developer app;
links to a playlist (25 Tracks or more), an album and a show. The script explains
where each comes from. Start it without `sudo`, it asks when it needs it.

| Test (`--test`) | What it checks | Time |
| --- | --- | --- |
| `kopplung` | pairing as "Sanja Box", login survives two restarts | 3 min |
| `start` | playlist, album and show start through the Web API at a Track and offset | 3 min |
| `uebergang` | the next Track follows by itself and is heard (spotify/soloist#15) | 3 min |
| `weiter` | 20 skips | 2 min |
| `ereignisse` | records Soloist's events at start, pause, skip, end and Autoplay | 2 min |
| `dauer` | an hour of sound without gaps or stalls | 1 h |

`--test` can be given several times, `--minuten 5` makes the long test a trial
run (reported as such, never as a pass), `--tempo 1.0` reads at normal speed
instead of 1.1x, `--bericht` shows the last report, `--aufraeumen` removes
credentials, Soloist and packages. The exit code is 0 if no test that ran
failed, 1 if one did, 2 if the script was aborted.

### What it leaves behind

Packages `pulseaudio` and `python3-websockets` with their dependencies, and
everything else in `~/.local/state/sanja-box-test1` (mode 0700): Soloist, its
data directory with API key and login, the Web API tokens (`web-api.json`, mode
0600), the links, the results, the report (`bericht.txt`), Soloist's messages
(`soloist.log`) and the recorded events (`ereignisse.jsonl`). The last three hold
no account names, titles, keys or tokens. At the end the script offers to delete
the credentials and to remove the programs. No sound is written anywhere by the
script; Soloist's own playback cache is deleted at the end.

avahi is stopped only while pairing. A small guard running as root starts it
again as soon as the script ends that step or dies, however it dies.

### How gaps are told from music

A silence is a run of zero samples of 50 ms or more. Within 3 s of a Track
change it belongs to the change. Elsewhere it is a gap if it cuts the sound off,
and "unclear" if the sound had faded out before (0.5 s or more; an audio play may
simply be quiet). 5 s without sound, or a pause nobody asked for, is a stall.
Digital silence cannot be told from an interruption with certainty, so listen to
the places the report names if in doubt.

## Development

`run-tests.sh` runs all tests in a Debian Trixie container with real PulseAudio
and the simulated Soloist, in three parts at the same time (about 3.5 minutes,
up to 1 GB of memory each; `tests/part.py` says what runs where). CI runs the
same. Arguments go to `unittest` in a single container, for example
`run-tests.sh tests.test_judging`.

`simulated_soloist/` stands in for Soloist and for Spotify's login, Web API and
download. It does not depend on the script. `SANJA_TEST1_SPOTIFY=<address>` makes
the script use it; the report then says that it was a rehearsal.
