import * as net from "net";
import { CoreClient, LOAD_MCU_FIRMWARE_TIMEOUT_MS } from "./CoreClient";
import { PROTOCOL_VERSION, RequestEnvelope, ResponseEnvelope } from "./protocol";
import { MockCoreServer, serverPath, cleanupServerPath as cleanup, createTestRunner, assert } from "./testSupport/MockCoreServer";

// ── suite de testes ───────────────────────────────────────────────────────────

const { test, finish } = createTestRunner("CoreClient — testes de IPC");

(async () => {
  await test("Extension inicia Core (mock) e conecta", async () => {
    const name = `lasecsimul-test-start-${process.pid}`;
    const server = new MockCoreServer(name);
    await server.start();
    const client = new CoreClient(name, { requestTimeoutMs: 1_000 });
    await client.start();
    await client.stop();
    await server.stop();
  });

  await test("Handshake compatível passa", async () => {
    const name = `lasecsimul-test-compat-${process.pid}`;
    const server = new MockCoreServer(name, PROTOCOL_VERSION);
    await server.start();
    const client = new CoreClient(name, { requestTimeoutMs: 1_000 });
    await client.start(); // não deve lançar
    await client.stop();
    await server.stop();
  });

  await test("Handshake incompatível falha com erro de versão", async () => {
    const name = `lasecsimul-test-incompat-${process.pid}`;
    const server = new MockCoreServer(name, PROTOCOL_VERSION + 99);
    await server.start();
    const client = new CoreClient(name, { requestTimeoutMs: 1_000 });
    let threw = false;
    try { await client.start(); } catch { threw = true; }
    await server.stop();
    assert(threw, "deveria lançar erro de protocolo incompatível");
  });

  await test("Timeout retorna erro de requisição", async () => {
    const name = `lasecsimul-test-timeout-${process.pid}`;
    cleanup(name);
    // Servidor que responde ao hello mas ignora requisições seguintes
    let acceptedSocket: net.Socket | undefined;
    const srv = net.createServer((s) => {
      acceptedSocket = s;
      let buf = "";
      let handshakeDone = false;
      s.on("data", (d: Buffer) => {
        buf += d.toString();
        const lines = buf.split("\n");
        buf = lines.pop() ?? "";
        for (const line of lines) {
          const t = line.trim();
          if (!t) continue;
          const msg = JSON.parse(t) as RequestEnvelope;
          if (!handshakeDone && msg.type === "hello") {
            handshakeDone = true;
            const r: ResponseEnvelope = {
              id: msg.id, ok: true,
              payload: { serverVersion: "0.1.0", protocolVersion: PROTOCOL_VERSION },
            };
            s.write(JSON.stringify(r) + "\n");
          }
          // demais requisições são ignoradas → timeout
        }
      });
    });
    await new Promise<void>((r) => srv.listen(serverPath(name), r));

    const client = new CoreClient(name, { requestTimeoutMs: 200 }); // timeout curto para o teste
    await client.start();
    let threw = false;
    try { await client.request("pausar", {}); } catch { threw = true; }
    assert(threw, "request sem resposta deve expirar com erro");
    acceptedSocket?.destroy();
    await new Promise<void>((r) => srv.close(() => { cleanup(name); r(); }));
  });

  await test("loadMcuFirmware espera a partida lenta do QEMU além do prazo comum de IPC", async () => {
    const name = `lasecsimul-test-slow-qemu-${process.pid}`;
    cleanup(name);
    // O Core responde a loadMcuFirmware só depois de 600 ms (QEMU lento num PC
    // ocupado); o prazo comum do cliente é 200 ms neste teste.
    let acceptedSocket: net.Socket | undefined;
    const srv = net.createServer((s) => {
      acceptedSocket = s;
      let buf = "";
      s.on("data", (d: Buffer) => {
        buf += d.toString();
        const lines = buf.split("\n");
        buf = lines.pop() ?? "";
        for (const line of lines) {
          if (!line.trim()) continue;
          const msg = JSON.parse(line) as RequestEnvelope;
          const reply = (payload: unknown) => s.write(JSON.stringify({ id: msg.id, ok: true, payload }) + "\n");
          if (msg.type === "hello") reply({ serverVersion: "0.1.0", protocolVersion: PROTOCOL_VERSION });
          else setTimeout(() => reply({ gdbPort: 0, debug: false }), 600);
        }
      });
    });
    await new Promise<void>((r) => srv.listen(serverPath(name), r));
    const client = new CoreClient(name, { requestTimeoutMs: 200 });
    await client.start();
    let commonTimedOut = false;
    try { await client.request("pausar", {}); } catch { commonTimedOut = true; }
    const loaded = await client.loadMcuFirmware("mcu", "firmware.bin").then(() => true, () => false);
    assert(commonTimedOut, "uma requisição comum ainda expira no prazo curto");
    assert(loaded, "loadMcuFirmware não pode desistir antes do Core (handshake do QEMU até 30 s)");
    assert(LOAD_MCU_FIRMWARE_TIMEOUT_MS > 30_000, "prazo do cliente maior que o do handshake no Core");
    acceptedSocket?.destroy();
    await new Promise<void>((r) => srv.close(() => { cleanup(name); r(); }));
  });

  await test("Shutdown limpa socket e rejeita requisições futuras", async () => {
    const name = `lasecsimul-test-shutdown-${process.pid}`;
    const server = new MockCoreServer(name);
    await server.start();
    const client = new CoreClient(name, { requestTimeoutMs: 1_000 });
    await client.start();
    await client.stop();
    let threw = false;
    try { await client.request("hello", {}); } catch { threw = true; }
    assert(threw, "request após stop() deve lançar erro");
    await server.stop();
  });

  await test("Core encerrado inesperadamente rejeita requisições pendentes", async () => {
    const name = `lasecsimul-test-crash-${process.pid}`;
    cleanup(name);
    const srv = net.createServer((s) => {
      let buf = "";
      s.on("data", (d: Buffer) => {
        buf += d.toString();
        const lines = buf.split("\n");
        buf = lines.pop() ?? "";
        for (const line of lines) {
          const t = line.trim();
          if (!t) continue;
          const msg = JSON.parse(t) as RequestEnvelope;
          if (msg.type === "hello") {
            const r: ResponseEnvelope = {
              id: msg.id, ok: true,
              payload: { serverVersion: "0.1.0", protocolVersion: PROTOCOL_VERSION },
            };
            s.write(JSON.stringify(r) + "\n");
          } else {
            s.destroy(); // simula crash
          }
        }
      });
    });
    await new Promise<void>((r) => srv.listen(serverPath(name), r));
    const client = new CoreClient(name, { requestTimeoutMs: 2_000 });
    await client.start();
    let threw = false;
    try { await client.request("start", {}); } catch { threw = true; }
    assert(threw, "requisição pendente deve ser rejeitada quando Core fecha conexão");
    await new Promise<void>((r) => srv.close(() => { cleanup(name); r(); }));
  });

  // PC-4 (.spec/archive/legacy-v2/lasecsimul-native-devices.spec): um caractere UTF-8 multi-byte (ex: "ç" = 2 bytes,
  // 0xC3 0xA7) cortado bem na fronteira entre dois `socket.write()` -- antes, `Buffer.toString("utf8")`
  // por chunk decodificava o byte solto (0xC3, sem o par 0xA7 que só chega no próximo `data`) como
  // U+FFFD (replacement character), corrompendo qualquer texto acentuado que caísse nessa fronteira
  // (comum: praticamente todo texto deste app é pt-BR). `StringDecoder` deve reconstituir certo.
  await test("Caractere UTF-8 multi-byte cortado entre dois chunks de socket é decodificado corretamente (PC-4)", async () => {
    const name = `lasecsimul-test-utf8-split-${process.pid}`;
    cleanup(name);
    const srv = net.createServer((s) => {
      s.on("data", (d: Buffer) => {
        const msg = JSON.parse(d.toString("utf8").trim()) as RequestEnvelope;
        if (msg.type === "hello") {
          const r: ResponseEnvelope = {
            id: msg.id, ok: true,
            payload: { serverVersion: "0.1.0", protocolVersion: PROTOCOL_VERSION },
          };
          s.write(JSON.stringify(r) + "\n");
          return;
        }
        const label = "opção com acentuação ção ã õ ü 中文"; // várias sequências multi-byte de propósito
        const responseJson = JSON.stringify({ id: msg.id, ok: true, payload: { label } } satisfies ResponseEnvelope) + "\n";
        const fullBuffer = Buffer.from(responseJson, "utf8");
        // Corta bem no MEIO da primeira sequência multi-byte encontrada (0xC3 0xA7 de "ç"), não numa
        // fronteira arbitrária -- prova que é a fronteira do CARACTERE que importa, não só do chunk.
        const splitIndex = fullBuffer.indexOf(0xc3) + 1;
        s.write(fullBuffer.subarray(0, splitIndex));
        setTimeout(() => s.write(fullBuffer.subarray(splitIndex)), 10);
      });
    });
    await new Promise<void>((r) => srv.listen(serverPath(name), r));
    const client = new CoreClient(name, { requestTimeoutMs: 2_000 });
    await client.start();
    const payload = (await client.request("getLabel", {})) as { label: string };
    assert(
      payload.label === "opção com acentuação ção ã õ ü 中文",
      `texto UTF-8 deveria sobreviver intacto ao corte entre chunks, recebido: ${JSON.stringify(payload.label)}`
    );
    await client.stop();
    await new Promise<void>((r) => srv.close(() => { cleanup(name); r(); }));
  });

  await test("Debug MCU envia porta GDB e comando resume", async () => {
    const name = `lasecsimul-test-debug-${process.pid}`;
    const received: RequestEnvelope[] = [];
    const server = new MockCoreServer(name, PROTOCOL_VERSION, (msg) => {
      received.push(msg);
      return { id: msg.id, ok: true, payload: msg.type === "loadMcuFirmware" ? {
        gdbPort: 3333,
        debug: true,
        runtimeIdentity: { sessionExecutionId: "101", runtimeInstanceId: "202", launchGeneration: "3" },
      } : {} };
    });
    await server.start();
    const client = new CoreClient(name, { requestTimeoutMs: 1_000 });
    await client.start();
    const result = await client.loadMcuFirmware("7", "blink.bin", "qemu.exe", { gdbPort: 3333, startPaused: true });
    await client.resume();
    const load = received.find((message) => message.type === "loadMcuFirmware");
    assert(result.debug && result.gdbPort === 3333, "resposta deve preservar metadados GDB");
    assert(result.runtimeIdentity.sessionExecutionId === "101" &&
      result.runtimeIdentity.runtimeInstanceId === "202" && result.runtimeIdentity.launchGeneration === "3",
    "resposta deve preservar a identidade completa do launch sem perda de precisão");
    assert((load?.payload as { gdbPort?: number }).gdbPort === 3333, "payload deve transportar a porta GDB");
    assert(received.some((message) => message.type === "resume"), "continue DAP deve usar resume");
    await client.stop();
    await server.stop();
  });

  await test("LQEMU envia arquivos e base zero sem ativar GDB e preserva identidade", async () => {
    const name = `lasecsimul-test-checked-${process.pid}`;
    const received: RequestEnvelope[] = [];
    const server = new MockCoreServer(name, PROTOCOL_VERSION, msg => {
      received.push(msg);
      return { id: msg.id, ok: true, payload: msg.type === "loadMcuFirmware" ? {
        backend: "lqemu", debug: false, gdbPort: 0,
        runtimeIdentity: { sessionExecutionId: "9007199254740999", runtimeInstanceId: "202", launchGeneration: "1" },
      } : {} };
    });
    await server.start(); const client = new CoreClient(name); await client.start();
    const result = await client.loadCheckedMcuFirmware("7", "blink.bin", {
      cpuLibrary: "cpu.dll", chipDescriptor: "chip.lqchip", firmwareFormat: "bin", rawBase: 0,
    });
    const payload = received.find(m => m.type === "loadMcuFirmware")?.payload as Record<string, unknown>;
    assert(payload.backend === "lqemu" && payload.cpuLibrary === "cpu.dll" && payload.chipDescriptor === "chip.lqchip", "backend e arquivos devem chegar ao Core");
    assert(payload.rawBase === 0 && payload.firmwareFormat === "bin" && payload.gdbPort === 0, "base zero deve ser preservada sem GDB");
    assert(result.runtimeIdentity.sessionExecutionId === "9007199254740999", "identidade nao pode perder precisao");
    const count = received.length;
    const refused = await client.loadCheckedMcuFirmware("7", "blink.bin", { cpuLibrary: "", chipDescriptor: "chip" }).then(() => false, () => true);
    assert(refused && received.length === count, "configuracao incompleta deve falhar antes de enviar");
    await client.stop(); await server.stop();
  });

  await test("criação checked é explícita e não carrega biblioteca ou firmware", async () => {
    const received: RequestEnvelope[] = []; const name = `lasecsimul-test-checked-create-${process.pid}`;
    const server = new MockCoreServer(name, PROTOCOL_VERSION, msg => {
      received.push(msg); return { id: msg.id, ok: true, payload: msg.type === "addComponent" ? { instanceId: "8", topologyRevision: 4 } : {} };
    });
    await server.start(); const client = new CoreClient(name); await client.start();
    const created = await client.addCheckedMcu({ profile: "avr-gpio", chipDescriptor: "chip-á.lqchip" }, [{ id: "PB5", x: 1, y: 2 }], "AVR de laboratório");
    const payload = received.find(msg => msg.type === "addComponent")?.payload as Record<string, unknown>;
    assert(created.instanceId === "8" && payload.typeId === "mcu.checked", "tipo checked deve ser explícito");
    const config = payload.checkedMcu as Record<string, unknown>;
    assert(config.profile === "avr-gpio" && config.chipDescriptor === "chip-á.lqchip", "perfil e caminho Unicode devem ser preservados");
    await client.addCheckedMcu({ profile: "sam3x-pio-clock", chipDescriptor: "sam.lqchip" }, [{ id: "PB27", x: 0, y: 0 }]);
    const sam = received.filter(msg => msg.type === "addComponent").at(-1)?.payload as Record<string, unknown>;
    assert((sam.checkedMcu as Record<string, unknown>).profile === "sam3x-pio-clock", "perfil SAM deve atravessar a criação explícita");
    assert(!received.some(msg => msg.type === "loadMcuFirmware"), "criar componente não pode iniciar CPU");
    const count = received.length;
    assert(await client.addCheckedMcu({ profile: "avr-gpio", chipDescriptor: " " }).then(() => false, () => true), "descritor vazio deve ser recusado");
    assert(received.length === count, "configuração incompleta não pode enviar comando");
    await client.stop(); await server.stop();
  });

  await test("serviço checked preserva identidades e recusa membros inválidos antes do envio", async () => {
    const received: RequestEnvelope[] = []; const name = `lasecsimul-test-checked-group-${process.pid}`;
    const server = new MockCoreServer(name, PROTOCOL_VERSION, msg => {
      received.push(msg); return { id: msg.id, ok: true, payload: { backend: "lqemu-service", debug: false,
        instances: [{ instanceId: "7", runtimeIdentity: { sessionExecutionId: "9007199254740999", runtimeInstanceId: "8", launchGeneration: "9" } }] } };
    });
    await server.start(); const client = new CoreClient(name); await client.start();
    const member = { instanceId: "7", cpuLibrary: "arm.dll", chipDescriptor: "sam.lqchip", firmwarePath: "sdk.elf" };
    const result = await client.loadCheckedMcuFirmwareGroup([member]);
    assert(result.instances[0]?.runtimeIdentity.sessionExecutionId === "9007199254740999", "identidade não pode perder precisão");
    const payload = received.find(msg => msg.type === "loadMcuFirmwareGroup")?.payload as Record<string, unknown>;
    assert(payload.backend === "lqemu-service" && Array.isArray(payload.instances), "serviço exige seleção explícita");
    const count = received.length;
    for (const members of [[], [member, member], [member, { ...member, instanceId: "8" }, { ...member, instanceId: "9" }],
      [{ ...member, cpuLibrary: " " }], [{ ...member, gdbPort: 1 }]]) {
      assert(await client.loadCheckedMcuFirmwareGroup(members).then(() => false, () => true), "grupo inválido deve falhar antes do envio");
    }
    assert(received.length === count, "grupo inválido não pode enviar requisição");
    await client.stop(); await server.stop();
  });

  await test("canal UART usa lotes com timestamp/status, nunca uma requisição por byte", async () => {
    const name = `lasecsimul-test-uart-${process.pid}`;
    const received: RequestEnvelope[] = [];
    const server = new MockCoreServer(name, PROTOCOL_VERSION, (msg) => {
      received.push(msg);
      if (msg.type === "drainUart") return { id: msg.id, ok: true, payload: { dataHex: "0041ff", simulationTimeNs: 42, pending: 0, dropped: 0 } };
      return { id: msg.id, ok: true, payload: { pending: 3, dropped: 0 } };
    });
    await server.start();
    const client = new CoreClient(name); await client.start();
    const batch = await client.drainUart("7");
    const write = await client.writeUart("7", "0041ff");
    const status = await client.getUartStatus("7");
    assert(batch.dataHex === "0041ff" && batch.simulationTimeNs === 42, "lote UART perdeu bytes/timestamp");
    assert(write.pending === 3 && status.pending === 3, "status UART incorreto");
    assert(received.filter((message) => message.type === "writeUart").length === 1, "3 bytes viraram mais de uma mensagem IPC");
    await client.stop(); await server.stop();
  });

  await test("frame de telemetria preserva assinatura, gerações e decodifica blobs em lote", async () => {
    const name = `lasecsimul-test-telemetry-frame-${process.pid}`;
    const received: RequestEnvelope[] = [];
    const server = new MockCoreServer(name, PROTOCOL_VERSION, (msg) => {
      received.push(msg);
      return { id: msg.id, ok: true, payload: {
        planGeneration: 7,
        telemetryGeneration: 11,
        timestampNs: 1234,
        unchanged: false,
        groups: {
          componentStates: { led: "00ff41" },
          nodeVoltages: { wire: 3.3 },
          runtime: { simulatedNs: 1234, mcuVirtualNs: 1200 },
        },
        missingProbes: [],
      }};
    });
    await server.start();
    const client = new CoreClient(name); await client.start();
    const frame = await client.getTelemetryFrame(
      { items: [{ key: "led", instanceId: "4" }], probes: [{ key: "wire", instanceId: "4", pinId: "out" }] },
      10
    );
    const request = received.find((message) => message.type === "getTelemetryFrame");
    assert((request?.payload as { sinceGeneration?: number }).sinceGeneration === 10,
      "cliente deve enviar a última geração observada para coalescência");
    assert(frame.planGeneration === 7 && frame.telemetryGeneration === 11 && frame.timestampNs === 1234,
      "metadados do snapshot foram alterados");
    assert(frame.componentStates.led?.equals(Buffer.from([0, 255, 65])) === true && frame.nodeVoltages.wire === 3.3,
      "grupos batelados não foram decodificados corretamente");
    await client.stop(); await server.stop();
  });

  await test("histórico do Oscope por deltas: envia sinceNs no layout channelHistory e devolve filtered/latestNs", async () => {
    const name = `lasecsimul-test-history-since-${process.pid}`;
    const received: RequestEnvelope[] = [];
    const server = new MockCoreServer(name, PROTOCOL_VERSION, (msg) => {
      received.push(msg);
      return { id: msg.id, ok: true, payload: { stateHex: "00ff", filtered: true, latestNs: 1234 } };
    });
    await server.start();
    const client = new CoreClient(name); await client.start();
    const delta = await client.getComponentHistorySince("9", 4, 1000);
    const history = (received.find((m) => m.type === "getComponentState")?.payload as { history?: { kind: string; channels: number; sinceNs: number } }).history;
    assert(history?.kind === "channelHistory" && history.channels === 4 && history.sinceNs === 1000, "pedido com o layout e o instante");
    assert(delta.filtered && delta.latestNs === 1234 && delta.state.equals(Buffer.from([0, 255])), "resposta decodificada");
    await client.stop(); await server.stop();
  });

  await test("série sem perda exige confirmação explícita por sequência e geração", async () => {
    const name = `lasecsimul-test-lossless-series-${process.pid}`;
    const received: RequestEnvelope[] = [];
    const server = new MockCoreServer(name, PROTOCOL_VERSION, (msg) => {
      received.push(msg);
      return { id: msg.id, ok: true, payload: msg.type === "subscribeSeries" ? { subscriptionId: 42 } : { acknowledged: true } };
    });
    await server.start();const client = new CoreClient(name);await client.start();
    const id = await client.subscribeSeries([{ instanceId: "4", port: "out" }], { capacityRows: 8, lossless: true });
    assert(id === 42 && (received.find(m => m.type === "subscribeSeries")?.payload as { lossless?: boolean }).lossless === true,
      "opção sem perda precisa chegar ao Core");
    assert(await client.acknowledgeSeries(id, 7, 5, 2), "confirmação deve refletir resposta do Core");
    const ack = received.find(m => m.type === "acknowledgeSeries")?.payload as { generation: number; toSeq: number; nextEventSeq: number };
    assert(ack.generation === 7 && ack.toSeq === 5 && ack.nextEventSeq === 2, "cursor não pode ser trocado ou confirmado implicitamente");
    await client.stop();await server.stop();
  });

  await test("histórico nativo conserva geração, lacunas e fronteira imutável sem confirmar leitura", async () => {
    const name = `lasecsimul-test-instrument-history-${process.pid}`;
    const received: RequestEnvelope[] = [];
    const server = new MockCoreServer(name, PROTOCOL_VERSION, (msg) => {
      received.push(msg);
      return { id: msg.id, ok: true, payload: { stateHex: "0080ff", kind: "vectorHistory", generation: 3,
        fromSeq: 10, toSeq: 12, sealedToSeq: 12, availableToSeq: 13, lost: 2, reset: false, sealedOnly: true } };
    });
    await server.start();const client = new CoreClient(name);await client.start();
    const data = await client.getInstrumentHistory("4", { generation: 3, sinceSeq: 8, maxRows: 2 });
    assert(data.state.toString("hex") === "0080ff" && data.sealedToSeq === 12 && data.availableToSeq === 13 && data.lost === 2,
      "bytes compactados e metadados não podem ser convertidos ou descartados");
    const request = received.find((msg) => msg.type === "getInstrumentHistory")!.payload as { generation: number; sinceSeq: number; maxRows: number };
    assert(request.generation === 3 && request.sinceSeq === 8 && request.maxRows === 2, "cursor viaja sem inferência por timestamp");
    assert(!received.some((msg) => msg.type.startsWith("acknowledge")), "ler histórico não confirma retenção");
    for(const key of ["","x".repeat(129)]) {
      let rejected=false;try {await client.subscribeInstrumentHistory("4",key);} catch {rejected=true;}
      assert(rejected,"invalid capture key must fail before creating an uncancellable lease");
    }
    assert(!received.some(msg=>msg.type==="subscribeInstrumentHistory"),"invalid keys never reach the Core");
    await client.stop();await server.stop();
  });

  const { failed } = finish();
  process.exitCode = failed > 0 ? 1 : 0;
})();
