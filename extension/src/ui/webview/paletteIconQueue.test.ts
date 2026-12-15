import { createTestRunner, assert } from "../../ipc/testSupport/MockCoreServer";
import { TabLoadQueue } from "./paletteIconQueue";

/** Carregamento controlado pelo teste: cada ícone pedido fica esperando até `finish`. */
function harness(tabs: Record<string, string[]>, concurrency = 1) {
  const requested: string[] = [];
  const waiting = new Map<string, () => void>();
  const built: string[] = [];
  const queue = new TabLoadQueue(Object.keys(tabs), (tab) => { built.push(tab); return tabs[tab] ?? []; }, (url) => {
    requested.push(url);
    return new Promise<void>((resolve) => waiting.set(url, resolve));
  }, concurrency);
  const settle = () => new Promise((resolve) => setTimeout(resolve, 0));
  const finish = async (url: string) => {
    const resolve = waiting.get(url);
    assert(resolve !== undefined, `${url} não estava sendo carregado; pedidos: ${requested.join(" ")}`);
    waiting.delete(url);
    resolve!();
    await settle();
  };
  const finishAll = async () => { while (waiting.size) await finish([...waiting.keys()][0]!); };
  return { queue, requested, built, finish, finishAll };
}

const TABS = {
  analog: ["a1", "a2", "a3"],
  digital: ["d1", "d2", "d3"],
  control: ["c1", "c2"],
  misc: ["m1"],
};

(async () => {
  const { test, finish } = createTestRunner("paletteIconQueue");

  await test("a aba na tela carrega e a fila segue sozinha para as próximas, em ordem", async () => {
    const h = harness(TABS);
    h.queue.focus("analog");
    assert(h.requested.join(" ") === "a1", `só a primeira aba começa: ${h.requested.join(" ")}`);
    assert(h.built.join(" ") === "analog", `só a aba na tela é montada no início: ${h.built.join(" ")}`);
    await h.finishAll();
    assert(h.requested.join(" ") === "a1 a2 a3 d1 d2 d3 c1 c2 m1", `ordem: ${h.requested.join(" ")}`);
  });

  await test("outra aba escolhida passa à frente e a interrompida volta de onde parou", async () => {
    const h = harness(TABS);
    h.queue.focus("analog");
    await h.finish("a1"); await h.finish("a2"); await h.finish("a3");
    await h.finish("d1");
    // A fila está em Digital, por conta própria, quando Controle é escolhida.
    h.queue.focus("control");
    await h.finish("d2");
    await h.finishAll();
    assert(h.requested.join(" ") === "a1 a2 a3 d1 d2 c1 c2 d3 m1",
      `Controle primeiro, depois o resto de Digital, depois Misc: ${h.requested.join(" ")}`);
  });

  await test("a aba escolhida pelo usuário também volta se ele escolher outra no meio", async () => {
    const h = harness(TABS);
    h.queue.focus("analog");
    await h.finish("a1");
    h.queue.focus("misc");
    await h.finish("a2");
    await h.finishAll();
    assert(h.requested.join(" ") === "a1 a2 m1 a3 d1 d2 d3 c1 c2", `ordem: ${h.requested.join(" ")}`);
  });

  await test("um ícone carregado não é pedido de novo, nem em outra aba nem depois de montar tudo de novo", async () => {
    const h = harness({ analog: ["x", "a1"], digital: ["x", "d1"] }, 2);
    h.queue.focus("analog");
    await h.finishAll();
    assert(h.requested.join(" ") === "x a1 d1", `x só uma vez: ${h.requested.join(" ")}`);
    h.queue.reset(["analog", "digital"]);
    h.queue.focus("analog");
    await h.finishAll();
    assert(h.requested.join(" ") === "x a1 d1", `depois de montar de novo nada é pedido: ${h.requested.join(" ")}`);
    assert(h.queue.isLoaded("d1"), "d1 conta como carregado");
  });

  await test("uma pasta aberta passa à frente na fila da aba", async () => {
    const h = harness({ analog: ["a1", "a2", "a3", "a4"] });
    h.queue.focus("analog");
    h.queue.promote("analog", ["a4", "a1"]);
    await h.finishAll();
    assert(h.requested.join(" ") === "a1 a4 a2 a3", `a4 logo depois do que já estava a caminho: ${h.requested.join(" ")}`);
  });

  await test("reset não pede nada antes do próximo focus", async () => {
    const h = harness(TABS);
    h.queue.reset(Object.keys(TABS));
    assert(h.requested.length === 0 && h.built.length === 0, `nada antes do focus: ${h.requested.join(" ")} / ${h.built.join(" ")}`);
    h.queue.focus("control");
    assert(h.requested.join(" ") === "c1" && h.built.join(" ") === "control", `${h.requested.join(" ")} / ${h.built.join(" ")}`);
  });

  await test("uma lista esquecida é montada de novo, só com o que falta", async () => {
    const tabs: Record<string, string[]> = { search: ["s1", "s2"], analog: ["a1"] };
    const h = harness(tabs);
    h.queue.focus("search");
    await h.finish("s1");
    tabs.search = ["s2", "s3"];
    h.queue.forget("search");
    await h.finishAll();
    assert(h.requested.join(" ") === "s1 s2 s3 a1", `${h.requested.join(" ")}`);
  });

  await test("vários ao mesmo tempo, sem passar do limite", async () => {
    const h = harness(TABS, 4);
    h.queue.focus("digital");
    assert(h.requested.join(" ") === "d1 d2 d3 c1", `quatro de uma vez, Digital primeiro: ${h.requested.join(" ")}`);
    await h.finishAll();
    assert(h.requested.length === 9, `todos uma vez só: ${h.requested.join(" ")}`);
  });

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})();
