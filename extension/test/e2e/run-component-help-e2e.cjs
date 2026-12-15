"use strict";
const assert = require("assert/strict");
const fs = require("fs");
const path = require("path");
const os = require("os");
const { pathToFileURL } = require("url");
const { chromium } = require("playwright");
const root = path.resolve(__dirname, "../..");

(async () => {
  const browser = await chromium.launch({ headless: true });
  try {
    const context = await browser.newContext({ offline: true, viewport: { width: 1440, height: 1000 } });
    const page = await context.newPage();
    const errors = [];
    page.on("pageerror", (err) => errors.push(err.message));
    await page.goto(pathToFileURL(path.join(root, "media/help/component-manager/index.html")).href);
    assert.equal(await page.getByRole("heading", { level: 1 }).textContent(), "Componentes e instalação");
    assert.equal(await page.locator("figure img").count(), 7);
    for (const image of await page.locator("figure img").all()) {
      await image.scrollIntoViewIfNeeded();
      await image.evaluate(async (img) => {
        if (img.complete && img.naturalWidth > 0) return;
        await new Promise((resolve, reject) => { img.onload = resolve; img.onerror = () => reject(new Error(img.src)); });
      });
      assert(await image.evaluate((img) => img.naturalWidth > 0), "imagem disponível sem conexão");
      assert(await image.getAttribute("alt"), "imagem com texto alternativo");
    }
    const anchors = await page.locator('nav a[href^="#"]').evaluateAll((links) => links.map((a) => a.hash.slice(1)));
    for (const id of anchors) assert.equal(await page.locator(`[id="${id}"]`).count(), 1, `destino do índice: ${id}`);
    await page.getByRole("link", { name: "4. Adicionar componentes próprios", exact: true }).click();
    assert(page.url().endsWith("#importar"));
    const previews = fs.mkdtempSync(path.join(os.tmpdir(), "lasecsimul-component-help-preview-"));
    await page.evaluate(() => window.scrollTo(0, 0));
    await page.screenshot({ path: path.join(previews, "guia-desktop.png") });
    await page.setViewportSize({ width: 390, height: 844 });
    await page.evaluate(() => window.scrollTo(0, 0));
    assert(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth), "guia cabe na tela estreita sem transbordamento");
    await page.screenshot({ path: path.join(previews, "guia-mobile.png") });
    assert.deepEqual(errors, []);
    console.log("PASS: offline guide, seven local images, index anchors and responsive layout");
    console.log("Previews:", previews);

    const index = await browser.newPage();
    await index.goto(pathToFileURL(path.join(root, "site/index.html")).href);
    await index.getByRole("searchbox").fill("personalize sua biblioteca");
    await index.waitForFunction(() => document.getElementById("count").textContent === "1 resultado(s)");
    assert.equal(await index.locator(".card:visible").count(), 1);
    assert.equal(await index.locator('.guide-card a[href="guides/component-manager/"]').count(), 1);
    console.log("PASS: Help Center search discovers the illustrated guide");
  } finally { await browser.close(); }
})().catch((err) => { console.error(err); process.exitCode = 1; });
