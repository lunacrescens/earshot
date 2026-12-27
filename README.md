# Earshot

Shows what you are listening to on your website. A small app on each computer
watches your music players and tells your own Cloudflare Worker, which feeds a
widget on your site. No paid service is involved.

```
music player → agent (Windows, macOS, Linux) ─┐
                                              ├→ Worker + Durable Object → <now-playing> widget
Spotify on a phone or speaker (optional) ─────┘
```

| Folder | What it is |
|---|---|
| `server/` | Cloudflare Worker and one SQLite-backed Durable Object, in TypeScript |
| `widget/` | `widget.js`, one file without dependencies, served by the Worker |
| `agent/` | Desktop app in C++20 and Qt 6 Widgets |

## 1. Deploy the server

You need a free [Cloudflare account](https://dash.cloudflare.com/sign-up) and
[Node.js](https://nodejs.org) 22 or newer.

```bash
cd server && npm ci
```

```bash
npx wrangler login
```

```bash
npx wrangler deploy
```

The last command prints your address, for example
`https://earshot.YOUR-NAME.workers.dev`. Now choose an admin token. It protects
the setup page, so make it long and random, and keep it in a password manager:

```bash
openssl rand -hex 24
```

```bash
npx wrangler secret put ADMIN_TOKEN
```

Everything fits the Workers Free plan.

## 2. Add your computers

1. Open `https://YOUR-WORKER/setup` and sign in with the admin token.
2. Enter a name and press **Add computer**. Each computer gets its own token,
   which is shown once. If a computer is lost, remove it here and its token
   stops working.
3. On that computer, start Earshot and enter the server URL and the token.

Names, tokens and app IDs never appear in public responses.

### Windows (10 version 1809 or newer)

Unzip `Earshot-windows-x64.zip` anywhere and run `Earshot.exe`. SmartScreen may
warn, because the app is not signed: choose **More info**, then **Run anyway**.

### macOS (12 or newer, Intel and Apple silicon)

Open the `.dmg` and drag Earshot to Applications. The app is signed ad hoc, not
notarized by Apple, so the first launch takes a few extra steps:

1. Open Earshot. macOS refuses, so close the message.
2. Open **System Settings → Privacy & Security** and scroll down to the message
   about Earshot.
3. Click **Open Anyway** and confirm. On macOS 12 to 14 you can instead
   right-click the app and choose **Open**.

Earshot lives in the menu bar and has no Dock icon.

macOS has no public way to see what is playing. Earshot uses
[mediaremote-adapter](https://github.com/ungive/mediaremote-adapter), which
relies on a private framework that Apple may break. If it stops working, Earshot
switches to AppleScript, which only covers Spotify and Music. macOS then asks
for permission to control them. On macOS 26 and newer, AppleScript also misses
Apple Music songs that are not in your library. **Settings → Detection** shows
which method is active.

### Linux

```bash
chmod +x Earshot-linux-x86_64.AppImage && ./Earshot-linux-x86_64.AppImage
```

GNOME needs an extension such as AppIndicator to show tray icons. Without a
tray, set Earshot up in a terminal and run it as a user service:

```bash
./Earshot-linux-x86_64.AppImage --configure
```

```ini
# ~/.config/systemd/user/earshot.service
[Service]
ExecStart=%h/Applications/Earshot-linux-x86_64.AppImage --headless
Restart=on-failure

[Install]
WantedBy=default.target
```

```bash
systemctl --user enable --now earshot
```

New players are not shared by default. In headless mode the log names their app
ID; share one with `--share APP-ID` and restart the service.

## 3. Put it on your site

```html
<script src="https://YOUR-WORKER/widget.js" defer></script>
<now-playing></now-playing>
```

This replaces the old Last.fm script and the elements it filled in
(`#lastPlayedText` and `#listening`). `history="5"` adds a list of recent songs.

The widget uses Roboto if your page loads it, and a system font otherwise.
Change the look with CSS:

```css
now-playing {
  --np-background: #3e02c7;
  --np-color: #fff;
  --np-font: Roboto, sans-serif;
  --np-width: 255px;
  --np-min-height: 214px;
  --np-padding: 15px 16px 18px;
  --np-radius: 0;
  --np-art-size: 64px;
  --np-art-border: 1px solid #000;
  --np-progress: #fff;
  --np-progress-track: rgb(255 255 255 / .28);
}
```

If your site sends a Content-Security-Policy, allow your Worker in `script-src`,
`img-src` and `connect-src` (for the last one, both `https://` and `wss://`).

**OBS:** add a browser source with `https://YOUR-WORKER/overlay` (add
`?history=3` for recent songs). For a see-through box, set the source's custom
CSS to `now-playing { --np-background: transparent; }`.

**GitHub profile:** `![Listening to](https://YOUR-WORKER/card.svg)`

## 4. Spotify on phones and speakers (optional)

The server can ask Spotify directly, so music shows up with every computer off.
Checked against Spotify's documentation in December 2026:

- The owner of the Spotify app needs **Premium**.
- What used to be Development Mode is now the **Personal tier**. It allows the
  owner and up to five other users.
- Permission ends **six months** after you connect, no matter how often it is
  used. `/setup` and the tray menu then show **Reconnect Spotify**.

To set it up:

1. Create an app in the [Spotify Developer Dashboard](https://developer.spotify.com/dashboard)
   and select the Web API.
2. Add the redirect URI `https://YOUR-WORKER/setup/spotify/callback`, exactly.
3. Store the app's two values:

```bash
npx wrangler secret put SPOTIFY_CLIENT_ID
```

```bash
npx wrangler secret put SPOTIFY_CLIENT_SECRET
```

4. Open `/setup` and press **Connect Spotify**.

The server asks about every 20 seconds while music plays and every 60 seconds
otherwise. Podcasts are skipped. Songs you hide in the agent stay hidden here
too, until another song plays.

## What gets shared

- Known music apps are shared. Browsers, video players and unknown apps are not:
  Earshot asks once when a new one plays something, and shares nothing unless
  you say yes.
- A song is sent after 5 seconds, and enters the history after 30 seconds or
  half its length. Ads are skipped.
- **Hide current track** removes a song from the site and the history.
  **Pause sharing** sends nothing until you turn it off again.
- If a player has no cover, Earshot asks Apple's iTunes Search with the artist
  and title. You can turn that off in Settings.
- The device token is stored in a settings file only your user can read.

If two computers play at once, the one that started most recently wins.

## API

| Request | Access | |
|---|---|---|
| `GET /api/now` | public | `state` (`playing`, `last`, `none`), `track`, `startedAt`, `endedAt`, `history`, `now` |
| `GET /api/live` | public | the same JSON over WebSocket, on every change |
| `GET /art/:hash`, `/widget.js`, `/overlay`, `/card.svg` | public | |
| `POST /api/update`, `DELETE /api/current`, `PUT /art/:hash`, `GET /api/status` | device token | used by the agent |
| `/setup` | admin token | |

Times are in milliseconds since 1970.

## Development

```bash
cd server && npm ci && cp .dev.vars.example .dev.vars && npm run dev
```

With that running, `npm run fake` plays made-up songs (watch them at
<http://127.0.0.1:8787/overlay?history=3>), and `npm run smoke` checks every
endpoint. `npm test` covers the state rules and the Spotify connector.

The agent needs CMake 3.22+, Ninja and Qt 6.8:

```bash
cmake -G Ninja -S agent -B agent/build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/macos && cmake --build agent/build && ctest --test-dir agent/build
```

`--simulate` plays made-up songs, `--config FILE` uses separate settings, and
`--help` lists the rest. Plain `http://` servers are only accepted on your own
computer, because the device token would otherwise travel unprotected.

GitHub Actions builds the Windows zip, the macOS `.dmg` and the Linux AppImage.
[docs/TESTING.md](docs/TESTING.md) lists what to check by hand on each system.

mediaremote-adapter is included under the BSD 3-Clause License; see
[agent/third_party](agent/third_party/README.md).
