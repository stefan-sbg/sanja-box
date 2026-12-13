// Spotify Contexts from the share links a Parent pastes, and their names.

const LINK =
  /^(?:https?:\/\/open\.spotify\.com\/(?:intl-[a-z]{2}(?:-[a-z]{2})?\/)?(?:embed\/)?|spotify:)(playlist|album|show)[/:]([0-9A-Za-z]{22})(?:[/?#].*)?$/i;

// "https://open.spotify.com/playlist/<id>?si=..." or "spotify:playlist:<id>"
// -> "spotify:playlist:<id>"; null for anything that is not a playlist,
// album or show (tracks, audiobooks, spotify.link short links, ...).
export function contextUriOf(text) {
  const match = LINK.exec(text.trim());
  return match ? `spotify:${match[1].toLowerCase()}:${match[2]}` : null;
}

// The Context's name at Spotify, looked up with an access token from the
// box; null if Spotify does not tell (e.g. Spotify's own editorial
// playlists, which apps cannot read).
export async function contextNameOf(uri, accessToken) {
  const [, type, id] = uri.split(':');
  const query = type === 'playlist' ? '?fields=name' : type === 'show' ? '?market=from_token' : '';
  try {
    const response = await fetch(`https://api.spotify.com/v1/${type}s/${id}${query}`, {
      headers: { Authorization: `Bearer ${accessToken}` },
    });
    if (!response.ok) return null;
    const data = await response.json();
    return typeof data.name === 'string' ? data.name : null;
  } catch {
    return null;
  }
}
