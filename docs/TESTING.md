# Manual tests

Do these on a real machine before trusting a build. Keep your site or
`/overlay` open next to the player.

## Setting up, on every system

`npm run fake-cloudflare` rehearses this without an account, but only the real
Cloudflare proves it.

- [ ] Start Earshot for the first time. The setup window opens by itself, in
      front of other windows.
- [ ] **Open Cloudflare** leads to a token page with "Workers Scripts: Edit" and
      "Account Settings: Read" already chosen.
- [ ] Do it with a brand-new Cloudflare account too: one that has no Worker and
      has just confirmed its email address.
- [ ] **Create my server** ends with "You are connected" within 5 minutes.
- [ ] Do it again with the same account. Earshot asks before it updates the
      server, and the first computer stays connected.
- [ ] Connect a second computer with **I already have a server**. Both codes are
      the same.
- [ ] Paste the code into a real website, and into one made with a site builder.

## Every system

- [ ] Play a song in a music app. It appears after about 5 seconds, with the
      right title, artist and cover.
- [ ] The progress bar matches the player, also after seeking.
- [ ] Pause. The site says "Last played:" within about 3 seconds.
- [ ] Skip through three songs quickly. None of them appears.
- [ ] Play a video in a browser. Earshot asks once, and nothing shows up on the
      site if you decline.
- [ ] **Hide current track** removes the song, and it stays away while it plays.
- [ ] Turn Wi-Fi off, change songs, turn it on again. Within 2 minutes only the
      newest song appears.
- [ ] Turn on **Start Earshot when I log in**, log out and back in.
- [ ] Start Earshot a second time. The first one opens its settings.

## Windows

GitHub Actions compiles the Windows version and runs its tests, but nobody has
tried it with a real player yet.

- [ ] Settings shows "Windows media controls (all apps)".
- [ ] **Apple Music:** artist and album are separated. If the artist still reads
      "Artist — Album", note the exact text and the app ID (hover over the app
      in Settings).
- [ ] **Spotify:** the cover fills the square. Some versions of Spotify add a
      border and a logo to it.
- [ ] Play music in Spotify, then a video in a browser. The music stays on the
      site while both play.
- [ ] Close a player while it plays. The site changes to "Last played:".
- [ ] It works on Windows 10 1809, if you have one.

## Linux

GitHub Actions runs the tests against a real session bus with a pretend player.
Nobody has tried it on a real desktop yet.

- [ ] Settings shows "MPRIS (all apps)".
- [ ] Try one player with a `file://` cover (Strawberry, Rhythmbox) and one with
      an `https://` cover (Spotify).
- [ ] With `playerctld` running, nothing appears twice.
- [ ] `--headless` works on a machine without a display, started by systemd.
- [ ] The AppImage starts on your distribution, and the tray icon is visible.

## macOS

- [ ] **2015 MacBook Pro (Sequoia, OpenCore):** the menu and the settings window
      draw correctly, and Settings shows "MediaRemote (all apps)".
- [ ] Follow the first-launch steps in the README on a Mac that has never run
      Earshot.
- [ ] Spotify and Music both work, including an Apple Music song that is not in
      your library.
- [ ] **AppleScript fallback:** in a copy of the app, delete
      `Contents/Resources/mediaremote-adapter.pl` and start it. Within about 10
      seconds Settings shows "AppleScript, partial". Allow access when macOS
      asks, and check that Spotify works.
- [ ] Play music, then start a video in a browser. The music stays on the site.

## Spotify connector

- [ ] Connect on `/setup`. Turn off every computer and play on a phone. The song
      appears within about a minute.
- [ ] Play in the Spotify desktop app with the agent running. Each song appears
      once in the history.
- [ ] Remove Earshot at <https://www.spotify.com/account/apps/>. Within about an
      hour `/setup` shows **Reconnect Spotify**, and the tray menu follows.
