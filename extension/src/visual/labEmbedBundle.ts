import * as fs from "fs";
import * as path from "path";

let bundleCache: { key: string; script: string; style: string } | undefined;

/** Single-file Lab view and CSS exported from the extension build for Lab embeds. */
export function labEmbedBundle(extensionPath: string): { script: string; style: string } | undefined {
  const scriptPath = path.join(extensionPath, "out-webview", "lab-embed", "lab.js");
  const stylePath = path.join(extensionPath, "media", "lab", "lab.css");
  try {
    const key = `${fs.statSync(scriptPath).mtimeMs}:${fs.statSync(stylePath).mtimeMs}`;
    if (bundleCache?.key !== key) bundleCache = { key, script: fs.readFileSync(scriptPath, "utf8"), style: fs.readFileSync(stylePath, "utf8") };
    return bundleCache;
  } catch {
    return undefined;
  }
}
