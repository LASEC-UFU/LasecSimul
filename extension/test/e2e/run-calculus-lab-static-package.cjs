#!/usr/bin/env node
"use strict";

const fs = require("fs");
const http = require("http");
const path = require("path");
const yauzl = require("yauzl");
const { chromium } = require("@playwright/test");

const archivePath = process.argv[2] || path.resolve(__dirname, "../../../../LasecSlideFlow/integration_test/fixtures/calculus-lab-static.lazecdashboard");

async function readArchive(filePath) {
  const bytes = fs.readFileSync(filePath);
  return new Promise((resolve, reject) => {
    yauzl.fromBuffer(bytes, { lazyEntries: true }, (error, zip) => {
      if (error || !zip) return reject(error || new Error("Could not open package."));
      const files = new Map();
      zip.on("error", reject);
      zip.on("entry", (entry) => zip.openReadStream(entry, (streamError, stream) => {
        if (streamError || !stream) return reject(streamError || new Error("Could not read package file."));
        const chunks = [];
        stream.on("data", (chunk) => chunks.push(Buffer.from(chunk)));
        stream.on("error", reject);
        stream.on("end", () => { files.set(entry.fileName, Buffer.concat(chunks)); zip.readEntry(); });
      }));
      zip.on("end", () => resolve(files));
      zip.readEntry();
    });
  });
}

async function main() {
  const files = await readArchive(archivePath);
  const server = http.createServer((request, response) => {
    const requested = decodeURIComponent(new URL(request.url, "http://localhost").pathname).replace(/^\/+/, "") || "index.html";
    const content = files.get(requested);
    if (!content) { response.writeHead(404).end(); return; }
    const type = requested.endsWith(".html") ? "text/html" : requested.endsWith(".css") ? "text/css" : requested.endsWith(".js") ? "text/javascript" : "application/octet-stream";
    response.writeHead(200, { "Content-Type": type, "X-Content-Type-Options": "nosniff" }).end(content);
  });
  await new Promise((resolve) => server.listen(0, "127.0.0.1", resolve));
  const browser = await chromium.launch({ headless: true });
  const errors = [];
  try {
    const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
    page.on("pageerror", (error) => errors.push(error.message));
    await page.goto(`http://127.0.0.1:${server.address().port}/`, { waitUntil: "networkidle" });
    const tabs = page.locator("#labTabs button");
    if (await tabs.count() !== 3) throw new Error(`Expected three offline Lab tabs, found ${await tabs.count()}.`);
    await page.locator('#labTabs button[data-kind="functions"]').click();
    const parameter = page.locator("#fnParam_a");
    if (await parameter.count() !== 1) throw new Error("The official Functions activity did not mount.");
    await parameter.evaluate((element) => { element.value = "2"; element.dispatchEvent(new Event("input", { bubbles: true })); });
    await page.waitForFunction(() => document.querySelector("#fnOut_a")?.textContent === "2");
    await page.locator('#labTabs button[data-kind="limits"]').click();
    await page.waitForFunction(() => document.querySelector('#labTabs button[data-kind="limits"]')?.getAttribute("aria-current") === "true");
    await page.locator('#labTabs button[data-kind="axis"]').click();
    await page.waitForFunction(() => document.querySelector('#labTabs button[data-kind="axis"]')?.getAttribute("aria-current") === "true");
    if (errors.length) throw new Error(`Lab runtime errors: ${errors.join(" | ")}`);
    process.stdout.write("PASS: packaged Lab renders three activities, switches pages and updates the function parameter without the VS Code host.\n");
  } finally {
    await browser.close();
    await new Promise((resolve) => server.close(resolve));
  }
}

main().catch((error) => { process.stderr.write(`${error.stack || error}\n`); process.exitCode = 1; });
