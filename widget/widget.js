/*! Earshot <now-playing> widget.
 *
 *  <script src="https://YOUR-WORKER/widget.js" defer></script>
 *  <now-playing></now-playing>
 *
 *  Attributes:
 *    history="5"    also list up to 10 recent songs
 *    server="URL"   use another server than the one this script came from
 *
 *  The box has no background and takes its text color from your page.
 *
 *  CSS custom properties: --np-background, --np-color, --np-font, --np-width,
 *  --np-min-height, --np-padding, --np-radius, --np-art-size, --np-art-border,
 *  --np-progress, --np-progress-track
 */
(() => {
  "use strict";
  if (customElements.get("now-playing")) return;

  const SCRIPT_URL = document.currentScript?.src || location.href;
  const POLL_MS = 30_000;
  const PING_MS = 60_000;
  const RETRY_MIN_MS = 2_000;
  const RETRY_MAX_MS = 5 * 60_000;
  const LABELS = { playing: "Listening now:", last: "Last played:", none: "Nothing played yet" };
  const UNAVAILABLE = "Not available right now";

  const CSS = `
    :host { display: inline-block; width: var(--np-width, 255px); max-width: 100%; }
    :host([hidden]) { display: none; }
    .box {
      box-sizing: border-box; position: relative; overflow: hidden;
      min-height: var(--np-min-height, 214px); padding: var(--np-padding, 15px 16px 18px);
      background: var(--np-background, transparent); color: var(--np-color, inherit);
      border-radius: var(--np-radius, 0);
      font: 16px/19px var(--np-font, Roboto, system-ui, -apple-system, "Segoe UI", "Helvetica Neue", Arial, sans-serif);
      text-align: center; overflow-wrap: anywhere;
    }
    p { margin: 0; }
    .art {
      display: block; box-sizing: border-box; object-fit: cover;
      background: color-mix(in srgb, currentColor 15%, transparent);
      width: var(--np-art-size, 64px); height: var(--np-art-size, 64px);
      margin: 16px auto 23px; border: var(--np-art-border, 1px solid #000);
    }
    .title, .artist {
      display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 2; overflow: hidden;
    }
    .title { font-size: 18px; line-height: 21px; font-weight: 700; }
    .artist { margin-top: 19px; }
    a { color: inherit; text-decoration: none; }
    a:hover, a:focus-visible { text-decoration: underline; }
    .ago { position: absolute; left: 0; right: 0; bottom: 3px; font-size: 11px; line-height: 13px; opacity: .8; }
    .progress {
      position: absolute; left: 16px; right: 16px; bottom: 8px; height: 2px; border-radius: 1px;
      background: var(--np-progress-track, color-mix(in srgb, currentColor 28%, transparent)); overflow: hidden;
    }
    .bar { height: 100%; width: 100%; background: var(--np-progress, currentColor); transform-origin: left; }
    .none { display: grid; place-items: center; }
    .none p { opacity: .75; }
    ol { list-style: none; margin: 18px 0 0; padding: 12px 0 0; border-top: 1px solid color-mix(in srgb, currentColor 25%, transparent); text-align: left; }
    li { display: flex; align-items: center; gap: 8px; padding: 4px 0; font-size: 13px; line-height: 16px; }
    li .art { flex: none; width: 32px; height: 32px; margin: 0; border-width: 1px; }
    li div { min-width: 0; flex: 1; }
    li b, li span { display: block; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
    li span { opacity: .85; }
    .with-history { padding-bottom: 14px; }
    .with-history .ago, .with-history .progress { position: static; margin-top: 12px; }
  `;

  /** Track data is untrusted, so text only ever goes in as text. */
  const el = (tag, className, ...children) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    node.append(...children);
    return node;
  };

  const ago = (ms) => {
    const minutes = Math.floor(ms / 60_000);
    if (minutes < 1) return "just now";
    const [n, unit] =
      minutes < 60 ? [minutes, "minute"]
      : minutes < 1440 ? [Math.floor(minutes / 60), "hour"]
      : [Math.floor(minutes / 1440), "day"];
    return `${n} ${unit}${n === 1 ? "" : "s"} ago`;
  };

  class NowPlaying extends HTMLElement {
    static observedAttributes = ["history", "server"];

    #root = this.attachShadow({ mode: "open" });
    #data = null;
    #clockOffset = 0;
    #socket = null;
    #running = false;
    #retryMs = RETRY_MIN_MS;
    #timers = { tick: 0, poll: 0, retry: 0, ping: 0, pong: 0 };
    #onVisibility = () => (document.hidden ? this.#stop() : this.#start());

    connectedCallback() {
      document.addEventListener("visibilitychange", this.#onVisibility);
      this.#render();
      this.#onVisibility();
    }

    disconnectedCallback() {
      document.removeEventListener("visibilitychange", this.#onVisibility);
      this.#stop();
    }

    attributeChangedCallback(name, before, after) {
      if (!this.isConnected || before === after) return;
      if (name === "server" && this.#running) {
        this.#stop();
        this.#start();
      }
      this.#render();
    }

    #url(path) {
      return new URL(path, new URL(this.getAttribute("server") || SCRIPT_URL, location.href));
    }

    // --- Connection: WebSocket first, polling while it is unavailable ---

    #start() {
      if (this.#running) return;
      this.#running = true;
      this.#retryMs = RETRY_MIN_MS;
      this.#timers.tick = setInterval(() => this.#tick(), 1000);
      this.#connect();
    }

    #stop() {
      this.#running = false;
      for (const key in this.#timers) {
        clearTimeout(this.#timers[key]);
        this.#timers[key] = 0;
      }
      const socket = this.#socket;
      this.#socket = null;
      socket?.close();
    }

    #connect() {
      let socket;
      try {
        const url = this.#url("/api/live");
        url.protocol = url.protocol === "http:" ? "ws:" : "wss:";
        socket = new WebSocket(url);
      } catch {
        this.#lost(null);
        return;
      }
      this.#socket = socket;
      socket.onmessage = ({ data }) => {
        if (socket !== this.#socket) return;
        clearTimeout(this.#timers.pong);
        if (data === "pong") return;
        this.#retryMs = RETRY_MIN_MS;
        clearInterval(this.#timers.poll);
        this.#timers.poll = 0;
        this.#receive(JSON.parse(data));
      };
      socket.onopen = () => {
        if (socket !== this.#socket) return;
        // Notices connections that died without closing, for example after sleep.
        this.#timers.ping = setInterval(() => {
          socket.send("ping");
          clearTimeout(this.#timers.pong);
          this.#timers.pong = setTimeout(() => this.#lost(socket), 10_000);
        }, PING_MS);
      };
      socket.onclose = () => this.#lost(socket);
    }

    #lost(socket) {
      if (!this.#running || socket !== this.#socket) return;
      this.#socket = null;
      socket?.close();
      clearInterval(this.#timers.ping);
      clearTimeout(this.#timers.pong);
      if (!this.#timers.poll) {
        this.#poll();
        this.#timers.poll = setInterval(() => this.#poll(), POLL_MS);
      }
      this.#timers.retry = setTimeout(() => this.#connect(), this.#retryMs);
      this.#retryMs = Math.min(this.#retryMs * 2, RETRY_MAX_MS);
    }

    async #poll() {
      try {
        const response = await fetch(this.#url("/api/now"), { cache: "no-store" });
        if (response.ok) {
          const data = await response.json();
          if (this.#running) this.#receive(data);
        }
      } catch {
        // Offline. Keep showing the last known song.
      }
      if (!this.#data) this.#root.querySelector(".label").textContent = UNAVAILABLE;
    }

    #receive(data) {
      this.#clockOffset = data.now - Date.now();
      this.#data = data;
      this.#render();
    }

    // --- Drawing ---

    #link(track) {
      if (!track.url?.startsWith("https://")) return track.title;
      const link = el("a", "", track.title);
      link.href = track.url;
      link.target = "_blank";
      link.rel = "noopener noreferrer";
      return link;
    }

    #art(track) {
      if (!track.art) return el("div", "art");
      const image = el("img", "art");
      image.alt = "";
      image.src = this.#url(track.art);
      return image;
    }

    #render() {
      const { state = "none", track, history = [] } = this.#data ?? {};
      const box = el("div", `box ${state}`);
      box.part = "box";
      if (track) {
        const title = el("p", "title", this.#link(track));
        title.dir = "auto";
        const artist = el("p", "artist", track.artist);
        artist.dir = "auto";
        box.append(el("p", "label", LABELS[state]), this.#art(track), title, artist);
        if (state === "last") box.append(el("p", "ago"));
        else if (track.durationMs) {
          const progress = el("div", "progress", el("div", "bar"));
          progress.setAttribute("aria-hidden", "true");
          box.append(progress);
        }
      } else {
        // Blank while loading, so the page does not flash a wrong message.
        box.append(el("p", "label", this.#data ? LABELS.none : ""));
      }

      const count = Math.min(10, Number.parseInt(this.getAttribute("history"), 10) || 0);
      const recent = history.slice(0, Math.max(0, count));
      if (recent.length) {
        box.classList.add("with-history");
        const list = el("ol", "history");
        list.setAttribute("aria-label", "Recently played");
        for (const item of recent) {
          list.append(
            el("li", "", this.#art(item), el("div", "", el("b", "", this.#link(item)), el("span", "", item.artist))),
          );
        }
        box.append(list);
      }

      this.#root.replaceChildren(el("style", "", CSS), box);
      this.#tick();
    }

    #tick() {
      if (!this.#data?.track) return;
      const now = Date.now() + this.#clockOffset;
      const { startedAt, endedAt, track } = this.#data;
      const bar = this.#root.querySelector(".bar");
      if (bar) {
        const done = Math.min(1, Math.max(0, (now - startedAt) / track.durationMs));
        bar.style.transform = `scaleX(${done})`;
      }
      const label = this.#root.querySelector(".ago");
      if (label && endedAt) {
        const text = ago(now - endedAt);
        if (label.textContent !== text) label.textContent = text;
      }
    }
  }

  customElements.define("now-playing", NowPlaying);
})();
