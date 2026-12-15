// A paleta carrega os ícones aba por aba (src/ui/webview/paletteIconQueue.ts): a aba na tela primeiro, depois as
// outras sozinhas; uma aba escolhida no meio passa à frente e a interrompida continua de onde parou. Cada ícone aqui
// demora 400 ms, como num PC ocupado.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const { chromium } = require("@playwright/test");

const extensionRoot = path.resolve(__dirname, "../..");
const SECTIONS = ["analog", "digital", "control", "misc"];
const PER_SECTION = 12;
const DELAY_MS = 400;
// PNG de 1x1 pixel.
const PIXEL = Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII=", "base64");

const catalog = SECTIONS.flatMap((section) => Array.from({ length: PER_SECTION }, (_, index) => ({
  typeId: `test.${section}.${index}`,
  label: `${section} ${index}`,
  category: "Pasta",
  // Os 4 últimos de cada aba ficam numa subpasta fechada: carregam depois dos que estão à mostra.
  folderPath: index < PER_SECTION - 4 ? ["Pasta"] : ["Pasta", "Fechada"],
  workspaceSection: section,
  pinCount: 2,
  defaultProperties: {},
  iconLightUri: `http://palette.test/icons/${section}-${index}.png`,
})));

const sectionOf = (url) => url.split("/icons/")[1].split("-")[0];
const indexOf = (url) => Number(url.split("-")[1].split(".")[0]);

(async () => {
  const browser = await chromium.launch({ executablePath: process.env.LASECSIMUL_BROWSER_EXECUTABLE || undefined, headless: true });
  try {
    const page = await browser.newPage({ viewport: { width: 400, height: 900 } });
    const errors = [];
    page.on("pageerror", (error) => errors.push(error.message));
    const requests = [];
    let digitalLoading;
    const digitalStarted = new Promise((resolve) => { digitalLoading = resolve; });
    await page.route("**/*", async (route) => {
      const url = route.request().url();
      const pathname = new URL(url).pathname;
      if (pathname.startsWith("/icons/")) {
        requests.push(url);
        if (requests.filter((seen) => sectionOf(seen) === "digital").length === 5) digitalLoading();
        await new Promise((resolve) => setTimeout(resolve, DELAY_MS));
        await route.fulfill({ contentType: "image/png", body: PIXEL });
        return;
      }
      if (pathname === "/") {
        await route.fulfill({ contentType: "text/html", body: `<html><head><link rel="stylesheet" href="/styles.css"></head><body><main id="app"></main><script>window.__LASECSIMUL_PALETTE_STATE__ = ${JSON.stringify({ catalog, language: "pt-BR" })};</script><script type="module" src="/palette.js"></script></body></html>` });
        return;
      }
      const file = pathname === "/styles.css" ? path.join(extensionRoot, "src/ui/palette/styles.css") : path.join(extensionRoot, "out-webview", pathname.slice(1));
      await route.fulfill({ contentType: pathname.endsWith(".css") ? "text/css" : "text/javascript", body: fs.readFileSync(file) });
    });
    await page.goto("http://palette.test/", { waitUntil: "domcontentloaded" });
    await page.locator(".palette-item").first().waitFor({ timeout: 10000 });

    // Sem clique nenhum, a fila passa da primeira aba para a segunda.
    await digitalStarted;
    const analog = requests.filter((url) => sectionOf(url) === "analog");
    assert.equal(analog.length, PER_SECTION, `a aba na tela carregou inteira antes da próxima: ${requests.join(" ")}`);
    assert.ok(requests.slice(0, PER_SECTION).every((url) => sectionOf(url) === "analog"), "a aba na tela vem primeiro");
    assert.ok(analog.slice(0, PER_SECTION - 4).every((url) => indexOf(url) < PER_SECTION - 4), `os ícones à mostra antes dos da pasta fechada: ${analog.join(" ")}`);

    // Com Digital carregando, Controle é escolhida. Os ícones saem em grupos, 400 ms um do outro: o que saiu até o
    // clique é o grupo que já estava a caminho.
    await page.locator(".palette-tabs__button").nth(2).click();
    const atClick = requests.length;
    const digitalBefore = requests.filter((url) => sectionOf(url) === "digital").length;
    assert.ok(digitalBefore < PER_SECTION, `Digital ainda estava carregando: ${digitalBefore}`);
    const tabItems = await page.locator(".palette__view:not([hidden]) .palette-item").count();
    assert.equal(tabItems, PER_SECTION, "a aba escolhida aparece na hora, com todos os itens");

    for (let tries = 0; tries < 400 && requests.length < SECTIONS.length * PER_SECTION; tries++) await page.waitForTimeout(25);
    await page.waitForTimeout(DELAY_MS * 2);
    const after = requests.slice(atClick).map(sectionOf);
    const expected = [...Array(PER_SECTION).fill("control"), ...Array(PER_SECTION - digitalBefore).fill("digital"), ...Array(PER_SECTION).fill("misc")];
    assert.deepEqual(after, expected, `depois do clique: Controle, o resto de Digital, Misc -- veio ${after.join(" ")}`);
    assert.equal(new Set(requests).size, requests.length, "nenhum ícone pedido duas vezes");
    assert.equal(requests.length, SECTIONS.length * PER_SECTION, "todos os ícones de todas as abas");

    // Voltar a uma aba já carregada não pede nada e mostra os ícones.
    await page.locator(".palette-tabs__button").nth(1).click();
    await page.locator(".palette-folder__summary").filter({ hasText: "Fechada" }).locator("visible=true").first().click();
    const shown = await page.evaluate(() => Array.from(document.querySelectorAll(".palette__view:not([hidden]) img.palette-item__icon"))
      .filter((image) => image.getClientRects().length).map((image) => image.complete && image.naturalWidth > 0));
    assert.ok(shown.length === PER_SECTION && shown.every(Boolean), `Digital com os ${PER_SECTION} ícones já prontos: ${JSON.stringify(shown)}`);
    assert.equal(requests.length, SECTIONS.length * PER_SECTION, "voltar a uma aba não pede de novo");

    // A busca atravessa as abas e mostra os ícones. Aqui o navegador não guarda cache (o Playwright o desliga ao
    // interceptar a rede), então ela os pede de novo; no VS Code eles vêm da memória.
    await page.locator(".palette__search-input").fill("misc 1");
    assert.equal(await page.locator(".palette__view:not([hidden]) .palette-item").count(), 3, "a busca acha misc 1, 10 e 11");
    await page.waitForFunction(() => Array.from(document.querySelectorAll(".palette__view:not([hidden]) img.palette-item__icon"))
      .every((image) => image.complete && image.naturalWidth > 0), undefined, { timeout: 5000 });
    assert.deepEqual(errors, [], "sem erro na página");
    console.log(`Paleta: ${SECTIONS.length * PER_SECTION} ícones, um pedido cada antes da busca; a aba escolhida passou à frente e Digital continuou do ${digitalBefore + 1}º.`);
  } finally {
    await browser.close();
  }
})().catch((error) => { console.error(error); process.exit(1); });
