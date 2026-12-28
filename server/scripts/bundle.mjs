// Builds dist/, which the desktop app carries so that it can create a server
// for people who have never used a command line.
import { execFileSync } from "node:child_process";
import { copyFileSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { unstable_readConfig } from "wrangler";

process.chdir(fileURLToPath(new URL("..", import.meta.url)));
rmSync("dist", { recursive: true, force: true });
execFileSync(process.execPath, ["node_modules/wrangler/bin/wrangler.js", "deploy", "--dry-run", "--outdir", "dist"], {
  stdio: ["ignore", "ignore", "inherit"],
  env: { ...process.env, WRANGLER_HIDE_BANNER: "true" },
});
for (const extra of ["index.js.map", "README.md"]) rmSync(`dist/${extra}`, { force: true });
copyFileSync("../widget/widget.js", "dist/widget.js");

// The upload metadata, in the shape of Cloudflare's script upload API.
// wrangler.jsonc stays the only place where these things are decided.
const config = unstable_readConfig({ config: "wrangler.jsonc" });
writeFileSync("dist/metadata.json", JSON.stringify({
  main_module: "index.js",
  compatibility_date: config.compatibility_date,
  bindings: config.durable_objects.bindings.map(({ name, class_name }) => ({
    type: "durable_object_namespace", name, class_name,
  })),
  migrations: {
    new_tag: config.migrations.at(-1).tag,
    steps: config.migrations.map(({ tag, ...step }) => step),
  },
  observability: { enabled: config.observability.enabled },
  assets: { config: { _headers: readFileSync("../widget/_headers", "utf8") } },
}, null, 2) + "\n");
console.log("Created server/dist");
