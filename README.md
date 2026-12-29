# Earshot

Shows what you are listening to on your website. A small app watches the music
players on your computer and puts the current song in a box on your site. It
works with Spotify, Apple Music and most other players, on Windows, macOS and
Linux, and it is free.

## Get started

You need a website you can edit and about five minutes. You do not need to know
anything about servers.

1. **[Download Earshot](../../releases/latest)** and open it. See the notes for
   [Windows](#windows), [macOS](#macos) or [Linux](#linux), because your system
   warns about apps from small developers.
2. Choose **Create my server**. Earshot opens Cloudflare, which runs your server
   on its free plan. Sign in or sign up, copy the token it offers you and paste
   it into Earshot.
3. Keep the setup password somewhere safe. You need it to add another computer.
4. Copy the code Earshot shows you and paste it into your site, where the box
   should appear.

Play a song. After about five seconds it is on your site.

**Another computer?** Install Earshot there, choose **I already have a server**
and enter your server's address, which is in Settings on the first computer.
Your browser opens. Sign in with the setup password, check that both codes
match, and that computer is connected.

**Forgot the setup password, or want the newest server?** Choose **Settings →
Change server → Create my server** again. Earshot updates the server you have
and sets a new password. Your songs and connected computers stay.

### Who can see what

Your server is yours alone, on your own Cloudflare account. The makers of
Earshot receive nothing. Anyone who visits your site sees your current song and
the last few. Names of computers and apps are never public.

Earshot uses the Cloudflare token once and does not save it. You can delete it
afterwards under [API Tokens](https://dash.cloudflare.com/profile/api-tokens).

### Windows

For Windows 10 version 1809 or newer. Unzip `Earshot-windows-x64.zip` anywhere
and run `Earshot.exe`. SmartScreen may warn, because the app is not signed:
choose **More info**, then **Run anyway**.

### macOS

For macOS 12 or newer, Intel and Apple silicon. Open the `.dmg` and drag Earshot
to Applications. The app is not notarized by Apple, so the first launch takes a
few extra steps:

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

Make the downloaded file executable and start it:

```bash
chmod +x Earshot-linux-x86_64.AppImage && ./Earshot-linux-x86_64.AppImage
```

GNOME needs an extension such as AppIndicator to show tray icons.

On a computer without a screen, open `https://YOUR-WORKER/setup`, choose **Add a
computer without a screen**, and enter the address and token here:

```bash
./Earshot-linux-x86_64.AppImage --configure
```

Then run it as a user service:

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

## The box on your site

Earshot fills in your own address. **Copy website code** in its menu copies it again.

```html
<script src="https://YOUR-WORKER/widget.js" defer></script>
<now-playing></now-playing>
```

This replaces the old Last.fm script and the elements it filled in
(`#lastPlayedText` and `#listening`). `history="5"` adds a list of recent songs.

The box has no background and uses your page's text color, so it fits in
anywhere. It uses Roboto if your page loads it, and a system font otherwise. To
change the look, set any of these in your CSS. For example, white on purple:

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
  --np-progress: #fff;                           /* default: the text color */
  --np-progress-track: rgb(255 255 255 / .28);   /* default: the same, faint */
}
```

If your site sends a Content-Security-Policy, allow your Worker in `script-src`,
`img-src` and `connect-src` (for the last one, both `https://` and `wss://`).

**OBS:** add a browser source with `https://YOUR-WORKER/overlay` (add
`?history=3` for recent songs). The box is see-through. For white text, add
`now-playing { --np-color: #fff; }` to the source's custom CSS.

**GitHub profile:** `![Listening to](https://YOUR-WORKER/card.svg)`. It is
see-through too, with grey text that reads on light and dark pages.

## Spotify on phones and speakers (optional)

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
3. In the [Cloudflare dashboard](https://dash.cloudflare.com), open **Workers &
   Pages → earshot → Settings → Variables and Secrets**. Add two secrets with the
   values from Spotify: `SPOTIFY_CLIENT_ID` and `SPOTIFY_CLIENT_SECRET`.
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
| `/setup` | setup password | |

Times are in milliseconds since 1970.

## Development

```
music player → agent (Windows, macOS, Linux) ─┐
                                              ├→ Worker + Durable Object → <now-playing> widget
Spotify on a phone or speaker (optional) ─────┘
```

| Folder | What it is |
|---|---|
| `server/` | Cloudflare Worker and one SQLite-backed Durable Object, in TypeScript |
| `widget/` | `widget.js`, one file without dependencies, served by the Worker |
| `agent/` | Desktop app in C++20 and Qt 6 Widgets. It carries the built server |

You need [Node.js](https://nodejs.org) 22 or newer.

```bash
cd server && npm ci && cp .dev.vars.example .dev.vars && npm run dev
```

With that running, `npm run fake` plays made-up songs (watch them at
<http://127.0.0.1:8787/overlay?history=3>), and `npm run smoke` checks every
endpoint. `npm test` covers the state rules and the Spotify connector.

To deploy the server yourself instead of from the app, run `npx wrangler login`,
`npx wrangler deploy` and `npx wrangler secret put ADMIN_TOKEN` in `server/`.
`ADMIN_TOKEN` is the setup password and needs at least 16 characters.

The agent needs CMake 3.22+, Ninja and Qt 6.8, and the server it carries:

```bash
cd server && npm run bundle
```

```bash
cmake -G Ninja -S agent -B agent/build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/macos && cmake --build agent/build && ctest --test-dir agent/build
```

`npm run fake-cloudflare` stands in for Cloudflare, so you can try the whole
setup without an account. Its first lines explain how.

`--simulate` plays made-up songs, `--config FILE` uses separate settings, and
`--help` lists the rest. Plain `http://` servers are only accepted on your own
computer, because the device token would otherwise travel unprotected.

GitHub Actions builds the Windows zip, the macOS `.dmg` and the Linux AppImage.
Pushing a tag such as `v0.2.0` collects them in a draft release.
[docs/TESTING.md](docs/TESTING.md) lists what to check by hand on each system.

## License

[MIT](LICENSE). The app also contains [Qt 6](https://www.qt.io) under the LGPL
version 3, as separate libraries you can replace, and on macOS
mediaremote-adapter under the BSD 3-Clause License; see
[agent/third_party](agent/third_party/README.md).
