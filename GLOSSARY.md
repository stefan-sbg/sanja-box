# Sanja Box

A child's audio player built on ESPuino Complete hardware: placing a Card on the box plays its Content, from the SD card or from Spotify.

## Language

### Playback

**Card**:
An RFID tag that a Child places on the box to start its Content.
_Avoid_: Tag, chip, figure, token

**Content**:
What a Card plays: either an SD Folder or a Spotify Context.
_Avoid_: Media, item, playlist (as the general term)

**SD Folder**:
Content made of the audio files in one folder on the box's SD card; a single file is a folder with one file.
_Avoid_: Album, audiobook (as type names)

**Spotify Context**:
Content that is a Spotify playlist, album or show, played on the box itself.
_Avoid_: Spotify playlist (as the general term)

**Spotify Account**:
The Child's own Spotify Premium account that the box plays Spotify Contents with; never a Parent's account.
_Avoid_: Spotify user, Spotify login

**Spotify Bridge**:
The device at home that receives Spotify Contexts for the box and sends it their sound; the box decides what plays, and the sound comes out of the box.
_Avoid_: Relay, server, Raspberry Pi, Soloist (as the general term)

**Pairing Code**:
The code the Spotify Bridge makes up once and a Parent enters in the Web App, so that the box and the bridge accept only each other.
_Avoid_: Password, PIN, token

**Track**:
One audio file of an SD Folder, or one song or episode of a Spotify Context; Content plays its Tracks in order.
_Avoid_: Song, title, file (as the general term)

**Position**:
Where playback of a Card's Content last stopped; remembered per Card, so placing the Card again continues there.
_Avoid_: Bookmark, progress, resume point

**Now Playing**:
What the box is doing at the moment, as the Web App's "Jetzt" view shows it: the Card, its Content and Track, and whether it plays or is paused.
_Avoid_: Status, current track

**Learning**:
Teaching the box a new Card: a Parent starts it in the Web App, the next Card placed on the box is held instead of played, and the Parent assigns it a name and Content.
_Avoid_: Pairing, registering, scanning

### People

**Child**:
The person who operates the box only through Cards, buttons and the rotary encoder.
_Avoid_: User, listener

**Parent**:
A person who configures the box through the Web App; each Parent has a Parent Account.
_Avoid_: Admin, user

**Parent Account**:
The account a Parent logs in to the Web App with; the box has at most two.
_Avoid_: User account, login (as a noun)

**Web App**:
The configuration interface the box serves itself, meant to be pinned to a phone's home screen.
_Avoid_: Web UI, dashboard, admin panel
