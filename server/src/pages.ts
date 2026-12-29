import type { PublicState, SpotifyView } from "./now-playing";

/** Safe in HTML and XML, in text and in quoted attributes. */
export function escape(text: string): string {
  return text
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;")
    .replace(/'/g, "&#39;");
}

function shorten(text: string, max: number): string {
  // Wide characters (such as CJK) take about twice the room.
  let width = 0;
  let out = "";
  for (const char of text) {
    width += char.codePointAt(0)! >= 0x1100 ? 2 : 1;
    if (width > max) return out.trimEnd() + "…";
    out += char;
  }
  return out;
}

function base64(bytes: Uint8Array): string {
  let binary = "";
  for (let i = 0; i < bytes.length; i += 0x8000) {
    binary += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  }
  return btoa(binary);
}

/** An image cannot know the page behind it. This grey reads on white and on black. */
const INK = "#6e7781";

export function cardSvg(state: PublicState, art: Uint8Array | null): string {
  const label = { playing: "Listening now:", last: "Last played:", none: "Earshot" }[state.state];
  const title = state.track?.title ?? "Nothing played yet";
  const artist = state.track?.artist ?? "";
  const cover = art
    ? `<image x="21" y="21" width="78" height="78" preserveAspectRatio="xMidYMid slice" href="data:image/jpeg;base64,${base64(art)}"/>`
    : `<rect x="21" y="21" width="78" height="78" fill="${INK}" opacity=".2"/><text x="60" y="71" text-anchor="middle" font-size="32" fill="${INK}">♪</text>`;
  const summary = escape([label, title, artist && `by ${artist}`].filter(Boolean).join(" "));
  return `<svg xmlns="http://www.w3.org/2000/svg" width="400" height="120" viewBox="0 0 400 120" role="img" aria-label="${summary}">
<title>${summary}</title>
<clipPath id="text"><rect x="118" y="0" width="268" height="120"/></clipPath>
${cover}
<g clip-path="url(#text)" fill="${INK}" font-family="Roboto,-apple-system,'Segoe UI',Helvetica,Arial,sans-serif">
<text x="118" y="41" font-size="14">${label}</text>
<text x="118" y="67" font-size="18" font-weight="700">${escape(shorten(title, 28))}</text>
<text x="118" y="91" font-size="15">${escape(shorten(artist, 34))}</text>
</g>
</svg>`;
}

export function overlayHtml(history: number): string {
  return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Now playing overlay</title>
<style>:root{color-scheme:light dark}html,body{margin:0;background:transparent}</style>
<script src="/widget.js" defer></script>
</head>
<body><now-playing${history ? ` history="${history}"` : ""}></now-playing></body>
</html>`;
}

export interface SetupView {
  origin: string;
  devices: { id: number; name: string; lastSeen: number | null }[];
  spotify: SpotifyView;
  newDevice?: { name: string; token: string };
  pairing?: Pairing;
  message?: string;
}

export interface Pairing {
  pair: string;
  name: string;
}

const PAGE_STYLE = `
body{font:16px/1.5 system-ui,sans-serif;max-width:40rem;margin:2rem auto;padding:0 1rem;color:#1b1530;background:#fff}
h1{font-size:1.5rem}h2{font-size:1.15rem;margin-top:2.25rem}
input{font:inherit;padding:.4rem .6rem;border:1px solid #8a83a3;border-radius:6px;min-width:14rem;max-width:100%;box-sizing:border-box}
button{font:inherit;padding:.4rem .9rem;border:0;border-radius:6px;background:#3e02c7;color:#fff;cursor:pointer}
button.quiet{background:none;color:#a3123a;padding:.2rem .4rem;text-decoration:underline}
code{background:#efecf8;padding:.15rem .35rem;border-radius:4px;overflow-wrap:anywhere}
table{border-collapse:collapse;width:100%}td,th{text-align:left;padding:.4rem .5rem .4rem 0;border-bottom:1px solid #ddd8ea}
.note{border-left:4px solid #3e02c7;background:#f5f3fc;padding:.6rem .9rem;margin:1rem 0}
.note h2{margin-top:.25rem}.code{font:700 1.75rem ui-monospace,monospace;letter-spacing:.08em;margin:.25rem 0}
.warn{border-color:#a3123a;background:#fdf1f4}
form{margin:.5rem 0}`;

function page(title: string, body: string): string {
  return `<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<meta name="robots" content="noindex"><title>${escape(title)}</title><style>${PAGE_STYLE}</style></head>
<body>${body}</body></html>`;
}

const pairingFields = ({ pair }: Pairing) => `<input type="hidden" name="pair" value="${escape(pair)}">`;

export function loginPage({ message = "", pairing }: { message?: string; pairing?: Pairing } = {}): string {
  return page(
    "Earshot setup",
    `<h1>Earshot setup</h1>
${message ? `<p class="note warn">${escape(message)}</p>` : ""}
${pairing ? "<p>Sign in to connect your computer.</p>" : ""}
<form method="post" action="/setup/login">
${pairing ? `${pairingFields(pairing)}<input type="hidden" name="name" value="${escape(pairing.name)}">` : ""}
<p><label>Setup password<br><input type="password" name="token" required autofocus autocomplete="current-password"></label></p>
<button>Sign in</button></form>
<p>This is the password you chose when you created your server. Forgot it? In Earshot, choose
<strong>Settings → Change server → Create my server</strong> again. That sets a new one and keeps everything else.</p>`,
  );
}

function pairingSection(pairing: Pairing): string {
  // Someone could send the owner a link for a computer of their own.
  const code = pairing.pair.slice(0, 6).toUpperCase();
  return `<div class="note"><h2>Connect a computer</h2>
<p>Earshot on your computer shows a code. Continue only if it is the same as this one:</p>
<p class="code">${code.slice(0, 3)} ${code.slice(3)}</p>
<form method="post" action="/setup/devices/approve">${pairingFields(pairing)}
<p><label>Computer name<br><input name="name" maxlength="60" required value="${escape(pairing.name)}"></label></p>
<button>Codes match, connect</button></form></div>`;
}

export function setupPage(view: SetupView): string {
  const seen = (time: number | null) =>
    time ? new Date(time).toISOString().slice(0, 16).replace("T", " ") + " UTC" : "Not yet";
  const rows = view.devices
    .map(
      (d) => `<tr><td>${escape(d.name)}</td><td>${seen(d.lastSeen)}</td><td>
<form method="post" action="/setup/devices/remove"><input type="hidden" name="id" value="${d.id}"><button class="quiet">Remove</button></form></td></tr>`,
    )
    .join("");
  return page(
    "Earshot setup",
    `<h1>Earshot setup</h1>
${view.message ? `<p class="note">${escape(view.message)}</p>` : ""}
${view.pairing ? pairingSection(view.pairing) : ""}
<h2>Computers</h2>
${
  view.newDevice
    ? `<div class="note"><p>Enter these in Earshot on <strong>${escape(view.newDevice.name)}</strong>. The token is shown only once.</p>
<p>Server URL<br><code>${escape(view.origin)}</code></p><p>Device token<br><code>${escape(view.newDevice.token)}</code></p></div>`
    : ""
}
${rows ? `<table><tr><th>Name</th><th>Last sent a song</th><th></th></tr>${rows}</table>` : "<p>No computers yet.</p>"}
<p>To add a computer, open Earshot on it, choose <strong>I already have a server</strong> and enter<br><code>${escape(view.origin)}</code></p>
<details><summary>Add a computer without a screen</summary>
<form method="post" action="/setup/devices"><p><label>Computer name<br><input name="name" maxlength="60" required></label></p><button>Create a token</button></form></details>
<h2>Spotify</h2>
${spotifySection(view)}
<h2>Your website</h2>
<p>Paste this where the box should appear:</p>
<p><code>${escape(`<script src="${view.origin}/widget.js" defer></script>`)}</code><br><code>${escape("<now-playing></now-playing>")}</code></p>`,
  );
}

function spotifySection({ spotify, origin }: SetupView): string {
  const connect = (label: string) =>
    `<form method="post" action="/setup/spotify/connect"><button>${label}</button></form>`;
  if (spotify.state === "unconfigured") {
    return `<p>Optional. Shows what you play on your phone or speakers, even with every computer off.</p>
<p>To turn it on, create an app in the Spotify Developer Dashboard with this redirect URI:<br>
<code>${escape(origin)}/setup/spotify/callback</code></p>
<p>Then open your <a href="https://dash.cloudflare.com/?to=/:account/workers/services/view/earshot/production/settings" target="_blank" rel="noreferrer">server's settings in Cloudflare</a>.
Under <strong>Variables and Secrets</strong>, add two secrets with the values from Spotify:
<code>SPOTIFY_CLIENT_ID</code> and <code>SPOTIFY_CLIENT_SECRET</code>.</p>`;
  }
  if (spotify.state === "off") return `<p>Not connected.</p>${connect("Connect Spotify")}`;
  if (spotify.state === "reconnect") {
    return `<p class="note warn">Spotify ended the connection. It does this six months after you connect.</p>${connect("Reconnect Spotify")}`;
  }
  const ends = new Date(spotify.authorizedAt!);
  ends.setUTCMonth(ends.getUTCMonth() + 6);
  return `<p>Connected. You will need to reconnect around ${ends.toISOString().slice(0, 10)}, because Spotify's permission lasts six months.</p>
${spotify.problem ? `<p class="note warn">${escape(spotify.problem)}</p>` : ""}
${connect("Reconnect Spotify")}
<form method="post" action="/setup/spotify/disconnect"><button class="quiet">Disconnect</button></form>`;
}
