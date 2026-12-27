// Shared by the development scripts. Talks to `wrangler dev` by default.
import { createHash } from "node:crypto";
import { existsSync, readFileSync } from "node:fs";

export const server = process.env.EARSHOT_SERVER ?? "http://127.0.0.1:8787";

function adminToken() {
  if (process.env.ADMIN_TOKEN) return process.env.ADMIN_TOKEN;
  const file = new URL("../.dev.vars", import.meta.url);
  if (!existsSync(file)) throw new Error("Copy .dev.vars.example to .dev.vars first");
  return readFileSync(file, "utf8").match(/^ADMIN_TOKEN=(.+)$/m)[1].trim();
}

export async function addDevice(name) {
  const response = await fetch(`${server}/setup/devices`, {
    method: "POST",
    headers: { authorization: `Bearer ${adminToken()}` },
    body: JSON.stringify({ name }),
  });
  if (!response.ok) throw new Error(`Adding a device failed: ${response.status}`);
  return new Device((await response.json()).token);
}

export class Device {
  constructor(token) {
    this.headers = { authorization: `Bearer ${token}` };
  }

  async update(body, image) {
    const art = image ? createHash("sha256").update(image).digest("hex") : null;
    const response = await fetch(`${server}/api/update`, {
      method: "POST",
      headers: this.headers,
      body: JSON.stringify({ art, ...body }),
    });
    const result = { status: response.status, ...(await response.json()) };
    if (result.needArt && image) await this.putArt(art, image);
    return result;
  }

  async putArt(hash, image) {
    return (await fetch(`${server}/art/${hash}`, { method: "PUT", headers: this.headers, body: image })).status;
  }

  async hide(track) {
    const body = track ? JSON.stringify(track) : undefined;
    return (await fetch(`${server}/api/current`, { method: "DELETE", headers: this.headers, body })).status;
  }
}

export const now = async () => (await fetch(`${server}/api/now`)).json();

export const cover = (name) => readFileSync(new URL(`./covers/${name}.jpg`, import.meta.url));

export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
