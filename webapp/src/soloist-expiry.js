// What to tell a Parent about the Soloist on the Spotify Bridge: its builds
// expire 90 days after their build date, and the bridge normally renews it by
// itself every week.

const WARN_DAYS = 14;

// daysLeft: 0 once it has expired, null while unknown. Returns null if there
// is nothing to say.
export function soloistNotice(daysLeft) {
  if (daysLeft == null || daysLeft > WARN_DAYS) return null;
  if (daysLeft === 0) {
    return {
      expired: true,
      text: 'Soloist, das Spotify-Programm auf der Bridge, ist abgelaufen. Spotify-Karten spielen nicht, bis es erneuert ist. Gib auf der Bridge ein: sudo sanja-bridge update',
    };
  }
  const when = daysLeft === 1 ? 'in weniger als einem Tag' : `in ${daysLeft} Tagen`;
  return {
    expired: false,
    text: `Soloist, das Spotify-Programm auf der Bridge, läuft ${when} ab. Danach spielen Spotify-Karten nicht mehr. Die Bridge konnte es bisher nicht von selbst erneuern. Gib auf der Bridge ein: sudo sanja-bridge update`,
  };
}
