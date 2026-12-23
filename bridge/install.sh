#!/usr/bin/env bash
# Turns a Raspberry Pi 5 with Raspberry Pi OS Lite (64-bit, Trixie) into the
# Spotify Bridge. Run it again to repair or update; the Pairing Code, the API
# key and the Spotify login stay.
# Usage: sudo bash bridge/install.sh
#
# Tests only: SANJA_TEST_SOLOIST_ARCHIVE=<archive> installs a stand-in instead of
# downloading Soloist. It works in containers only and is shown wherever the
# state of the installation is.
set -euo pipefail
umask 022

SOURCE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP=/opt/sanja-bridge
STATE=/var/lib/sanja-bridge
STAND_IN="${SANJA_TEST_SOLOIST_ARCHIVE:-}"
LOG=""

fail() {
    echo "$*" >&2
    exit 1
}

step() {
    echo
    echo "[$1/5] $2"
}

# Shows what a command says only if it fails.
quietly() {
    "$@" >"$LOG" 2>&1 || {
        tail -n 20 "$LOG" >&2
        return 1
    }
}

on_exit() {
    local status=$?
    [[ -z $LOG ]] || rm -f "$LOG"
    if ((status != 0)); then
        echo "Die Installation ist nicht fertig. Ihr könnt das Skript einfach noch einmal starten." >&2
    fi
}

check_machine() {
    ((EUID == 0)) || fail "Bitte mit sudo starten: sudo bash $0"
    [[ -t 0 ]] || fail "Bitte in einem Terminal starten, das Skript stellt Fragen."
    local ID="" VERSION_ID=0
    # shellcheck source=/dev/null
    . /etc/os-release
    # Older versions have a glibc that is too old for Soloist.
    if [[ $ID != debian ]] || ((${VERSION_ID%%.*} < 13)) || [[ ! -d /run/systemd/system ]]; then
        fail "Dieses Skript braucht Raspberry Pi OS Lite (64 Bit) auf Basis von Debian Trixie."
    fi
    case "$(dpkg --print-architecture)" in
        arm64 | amd64) ;;
        *) fail "Dieses Skript braucht die 64-Bit-Version von Raspberry Pi OS." ;;
    esac
    if [[ -n $STAND_IN ]]; then
        systemd-detect-virt -q --container || fail "SANJA_TEST_SOLOIST_ARCHIVE ist nur für Tests in Containern."
        echo "ACHTUNG: TESTINSTALLATION, KEIN ECHTES SOLOIST"
    fi
}

ask_consent() {
    [[ ! -e $STATE/terms-accepted ]] || return 0
    cat <<'TEXT'
Dieses Skript macht aus diesem Gerät die Spotify Bridge der Sanja Box.

Es lädt dafür Soloist von Spotify herunter. Wer Soloist benutzt, stimmt den
Bedingungen von Spotify zu:
  https://www.spotify.com/legal/end-user-agreement/
  https://developer.spotify.com/terms
TEXT
    local answer=""
    read -rp "Seid ihr damit einverstanden? [j/N] " answer || true
    [[ $answer == [jJ]* ]] || {
        trap - EXIT
        fail "Dann wird nichts installiert."
    }
}

install_packages() {
    export DEBIAN_FRONTEND=noninteractive
    quietly apt-get update
    quietly apt-get install -y --no-install-recommends -o DPkg::Lock::Timeout=300 \
        python3 python3-websockets pulseaudio avahi-daemon avahi-utils curl ca-certificates
}

install_service() {
    id -u sanja-bridge >/dev/null 2>&1 || useradd --system --user-group --no-create-home \
        --home-dir "$STATE" --shell /usr/sbin/nologin sanja-bridge
    install -d -m 700 -o sanja-bridge -g sanja-bridge "$STATE" "$STATE/soloist"
    [[ -e $STATE/terms-accepted ]] || install -m 600 -o sanja-bridge -g sanja-bridge /dev/null "$STATE/terms-accepted"

    # An update in the middle goes back to the old Soloist first.
    systemctl stop sanja-soloist-update.timer sanja-soloist-update.service 2>/dev/null || true

    install -d -m 755 "$APP"
    rm -rf "$APP/service.new"
    install -d -m 755 "$APP/service.new/sanja_bridge"
    install -m 644 "$SOURCE"/sanja_bridge/*.py "$APP/service.new/sanja_bridge/"
    rm -rf "$APP/service"
    mv "$APP/service.new" "$APP/service"
    install -m 644 "$SOURCE/system/bridge.pa" "$APP/bridge.pa"
    install -m 755 "$SOURCE/system/sanja-bridge" "$APP/sanja-bridge"
    ln -sfn "$APP/sanja-bridge" /usr/local/bin/sanja-bridge
    install -m 644 "$SOURCE"/system/*.{service,target,timer} /etc/systemd/system/
    systemctl daemon-reload
}

# Soloist is there and can run. Then a newer build has to prove itself first,
# as in every update, and the one that works returns if it does not.
soloist_works() {
    [[ -z $STAND_IN && -x $APP/soloist/current/soloist && -e $STATE/key-saved ]]
}

install_soloist() {
    local archive=()
    if [[ -n $STAND_IN ]]; then
        archive=(--archive "$STAND_IN")
        install -d -m 755 "$APP/soloist"
        touch "$APP/soloist/TEST-STAND-IN"
    fi
    if (cd "$APP/service" && PYTHONDONTWRITEBYTECODE=1 python3 -m sanja_bridge.soloist_builds \
        --root "$APP/soloist" --user sanja-bridge "${archive[@]}"); then
        [[ -n $STAND_IN ]] || rm -f "$APP/soloist/TEST-STAND-IN"
    elif [[ -x $APP/soloist/current/soloist ]]; then
        echo "Das neue Soloist geht nicht, die bisherige Version bleibt."
    else
        fail "Soloist konnte nicht installiert werden. Ist das Internet erreichbar?"
    fi
}

main() {
    local update=0
    check_machine
    trap on_exit EXIT
    LOG=$(mktemp)
    ask_consent

    step 1 "Programme aus Raspberry Pi OS installieren (dauert ein paar Minuten)"
    install_packages
    step 2 "Bridge-Dienst einrichten"
    install_service
    step 3 "Soloist von Spotify holen"
    if soloist_works; then
        update=1
        echo "Schon da. Ob es eine neuere Version gibt, zeigt sich zum Schluss."
    else
        install_soloist
    fi
    step 4 "API-Schlüssel"
    if [[ -e $STATE/key-saved ]]; then
        echo "Schon gespeichert. Einen neuen speichert: sudo sanja-bridge key"
    else
        "$APP/sanja-bridge" key
    fi

    step 5 "Starten"
    quietly systemctl enable avahi-daemon.service sanja-bridge.target
    systemctl restart sanja-pulseaudio.service sanja-bridge.service sanja-soloist.service
    systemctl start sanja-bridge.target
    if ((update)); then
        # Whatever comes of it, a Soloist that runs is left; status shows it.
        if "$APP/sanja-bridge" update; then rm -f "$APP/soloist/TEST-STAND-IN"; fi
    fi
    if [[ ! -e $STATE/soloist/spotify-connected ]]; then
        local answer=""
        read -rp "Die Bridge jetzt mit dem Spotify-Konto des Kindes verbinden? [J/n] " answer || true
        if [[ $answer == [nN]* ]]; then
            echo "Später geht das mit: sudo sanja-bridge spotify"
        else
            "$APP/sanja-bridge" spotify || true
        fi
    fi

    echo
    sleep 3 # a Soloist that cannot start has given up by then
    "$APP/sanja-bridge" status || fail "Es läuft nicht alles."
    echo
    echo "Fertig. Die Bridge startet ab jetzt von allein."
    "$APP/sanja-bridge" code
    echo "Der Code lässt sich jederzeit wieder anzeigen: sudo sanja-bridge code"
}

main "$@"
exit
