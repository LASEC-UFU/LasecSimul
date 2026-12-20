// As placas STM32 no teste de placas: o chip avulso, com o circuito em volta do firmware vnext_prototype/guest_stm32_selftest.
import { existsSync, readFileSync } from "node:fs";
import path from "node:path";
import { assets, Board, check, exe, option, root, sleep, whenFree } from "./board-session.mjs";

export const STM32_CHIPS = {
  stm32f405: {
    typeId: "st.stm32f405", manifest: "st-stm32f405", led: "PC12", button: "PC13",
    wires: [["PB0", "PB1"], ["PA2", "PA3"], ["PA6", "PB6"], ["PC0", "PA0"], ["PC1", "PA1"], ["PC2", "PB12"],
      ["PA5", "PB10"], ["PB4", "PB14"], ["PA7", "PB15"], ["PA4", "PB12"],
      ["PA8", "PB10"], ["PC9", "PB11"]],
    tests: ["relogio_hsi", "relogio_pll", "reinicio", "gpio", "dreno_aberto_e_pulls", "modo_analogico", "clock_da_porta", "lckr",
      "exti_bordas", "exti_pendente", "nvic_prioridade", "systick", "wfi", "fpu", "falhas", "hardfault", "sonda_de_endereco",
      "acesso_desalinhado", "instrucoes", "mpu", "fpu_arredondamento", "fpu_na_interrupcao", "troca_de_tarefas", "interrupcoes_aninhadas",
      "sono_na_saida", "uart_115200_8N1", "uart_921600_8E2", "uart_9600_7O1",
      "uart_57600_9N1", "uart_overrun", "espera_contada", "timer_periodo", "pwm_medido", "timer_pulso_unico", "wfe", "timer_encoder", "timer_relogio_externo",
      "timer_break", "spi_modo0", "spi_modo1", "spi_modo2", "spi_modo3", "spi_16_bits", "spi_lsb_primeiro", "spi_so_recebe",
      "spi_crc", "spi_overrun", "spi_modf", "spi_dma", "rcc_reset_de_um", "i2c_memoria_100k", "i2c_memoria_400k", "i2c_sem_resposta",
      "i2c_interrupcao", "i2c_dma", "i2c_escravo_recebe", "i2c_escravo_envia", "i2c_scl_seguro", "i2c_dual_e_geral", "i2c_10_bits",
      "i2c_barramento_ocupado", "i2c_arbitragem", "adc", "adc_timer_dma"],
  },
};

const qemu = path.resolve(assets, option("qemu-arm", process.env.LASECSIMUL_TEST_QEMU_ARM || `devices/qemu-esp32/bin/qemu-system-arm${exe}`));
// --stm32-image: um nome em vnext_prototype/guest_stm32_selftest/build (selftest.elf, bench-*.elf) ou um caminho a partir da raiz
// (vnext_prototype/guest_stm32_hal/build/hal.elf, o mesmo teste pelo STM32Cube/HAL).
const imageOption = option("stm32-image", "selftest.elf");
const image = /[\\/]/.test(imageOption) ? path.resolve(root, imageOption) : path.join(root, "vnext_prototype/guest_stm32_selftest/build", imageOption);
// As linhas "[T]" do firmware pelo HAL; as verificacoes de fora sao as mesmas.
const HAL_TESTS = ["hal_relogio", "hal_gpio", "hal_exti", "hal_uart", "hal_adc", "hal_adc_dma", "hal_spi", "hal_i2c", "hal_pwm"];

// O que o analisador logico gravou num canal (LogicAnalyzer::getState, versao 2): os instantes em que ele mudou, em ns.
export function channelEdges(state, channel) {
  const edges = [];
  if (!state || state.length < 12 || state.readUInt16LE(8) !== 2) return edges;
  const channels = state.readUInt16LE(10), widths = [];
  let o = 12;
  for (let ch = 0; ch < channels; ch++) {
    widths.push(state.readUInt16LE(o + 6));
    o += 14 + state.readUInt16LE(o) + state.readUInt16LE(o + 2) + state.readUInt16LE(o + 4);
  }
  const count = state.readUInt32LE(o);
  o += 4;
  let previous;
  for (let i = 0; i < count; i++) {
    const t = Number(state.readBigUInt64LE(o));
    o += 8;
    let level;
    for (let ch = 0; ch < channels; ch++) {
      if (ch === channel) level = state[o] & 1;
      o += Math.max(1, Math.ceil(widths[ch] / 8));
    }
    if (previous !== undefined && level !== previous) edges.push({ t, level });
    previous = level;
  }
  return edges;
}

export class Stm32Board extends Board {
  pins = STM32_CHIPS[this.chip];
  static definition() { return undefined; } // um componente da biblioteca, sem subcircuito
  static missing() {
    if (!existsSync(image)) return `Falta ${image}. Compile com: make -C vnext_prototype/guest_stm32_selftest`;
    return existsSync(qemu) ? undefined : `Falta ${qemu}`;
  }
  firmware() { return image; }
  qemu() { return qemu; }

  async build() {
    const { pins } = this;
    const ids = Object.keys(JSON.parse(readFileSync(path.join(assets, "mcu-adapters", pins.manifest, "mcu.lsdevice"), "utf8")).pinMap);
    const chip = await this.part(pins.typeId, ids);
    this.mcu = chip("").instanceId;
    this.pin = (id) => {
      if (!ids.includes(id)) throw new Error(`${pins.typeId} nao tem o pino ${id}`);
      return chip(id);
    };
    const ground = (await this.part("other.ground", ["pin"]))("pin");
    // --cut PA5-PB10,PA7-PB15: sem estes fios (medir um periferico que nada no circuito escuta).
    const cut = new Set(option("cut", "").split(","));
    for (const [a, b] of pins.wires) if (!cut.has(`${a}-${b}`)) await this.wire(this.pin(a), this.pin(b));
    this.button = await this.part("switches.push", ["p1", "p2"]);
    await this.wire(this.button("p1"), this.pin(pins.button));
    await this.wire(this.button("p2"), ground);
    this.reset = await this.part("switches.push", ["p1", "p2"]); // o botao de reset da placa, do NRST ao GND
    await this.wire(this.reset("p1"), this.pin("NRST"));
    await this.wire(this.reset("p2"), ground);
    // O ADC: um divisor em PC3 e a carga de 100 nF por 10k de PC4 a PC5.
    const rail = (await this.part("sources.rail", ["out"], { voltage: 3.3 }))("out");
    const resistor = async (ohms, a, b) => {
      const r = await this.part("passive.resistor", ["p1", "p2"], { resistance: ohms });
      await this.wire(r("p1"), a);
      await this.wire(r("p2"), b);
    };
    await resistor(10000, rail, this.pin("PC3"));
    await resistor(10000, this.pin("PC3"), ground);
    await resistor(10000, this.pin("PC4"), this.pin("PC5"));
    const capacitor = await this.part("passive.capacitor", ["p1", "p2"], { capacitance: 100e-9 });
    await this.wire(capacitor("p1"), this.pin("PC5"));
    await this.wire(capacitor("p2"), ground);
    // O I2C1 com uma memoria de 256 bytes em 0x50.
    const memory = await this.part("logic.i2c_ram", ["sda", "scl"], { sizeBytes: 256, controlCode: 0x50 });
    for (const [pin, line] of [["PB8", "scl"], ["PB9", "sda"]]) {
      await this.wire(this.pin(pin), memory(line));
      await resistor(4700, rail, this.pin(pin));
    }
    const channels = ["d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7"];
    const analyzer = await this.part("meters.logic_analyzer", channels, { thresholdRising: 1.6, thresholdFalling: 1.6 });
    this.analyzer = analyzer("d0").instanceId;
    await this.wire(this.pin(pins.led), analyzer("d0"));
    await this.wire(this.pin("PA9"), analyzer("d1")); // o TX da USART1
    await this.wire(this.pin("PA8"), analyzer("d2")); // TIM1_CH1 e CH1N
    await this.wire(this.pin("PB13"), analyzer("d3"));
  }
  async verify() {
    const ready = await this.waitFor("[PRONTO]");
    check(this.name, "chegou ao fim", ready, ready ? "sim" : `ultimas linhas: ${this.text.slice(-400)}`);
    this.checkTests(path.basename(image).startsWith("hal") ? HAL_TESTS : this.pins.tests);
    if (!ready) return;
    await this.ledTest(this.pins.led);
    await this.waveTest();
    await this.echo("abc xyz");
    check(this.name, "sem erros na serial", !this.text.includes("[SERIAL]"), this.text.match(/\[SERIAL\].*/)?.[0] ?? "nenhum");
    await this.buttonTest();
    await this.lockupTest();
  }
  // Um defeito que falha dentro do HardFault trava o nucleo (Lockup): o QEMU segue de pe', o chip para, e so' o NRST o
  // tira dai. Segurado, o pino deixa os pads no estado de reset; solto, o chip recomeca com a SRAM como estava.
  async lockupTest() {
    const inject = (text) => whenFree(() => this.client.setProperty(this.mcu, "uart0_rx_inject_hex", Buffer.from(text).toString("hex")));
    const press = (closed) => whenFree(() => this.client.setProperty(this.reset("p1").instanceId, "closed", closed));
    const simulated = async () => (await this.client.getSimulationTime()).simulatedNs;
    const advance = async (ns) => { const from = await simulated(); while (await simulated() < from + ns) await sleep(5); };
    let from = this.text.length;
    await inject("!");
    const locked = await this.waitFor("[TRAVANDO]", 3000);
    await advance(20e6);
    const logs = String(await this.client.getMcuLogs(this.mcu));
    const reported = logs.match(/Cortex-M Lockup[^\r\n]*/)?.[0];
    from = this.text.length;
    await inject("abc");
    await advance(20e6);
    await this.poll();
    const silent = !this.text.slice(from).includes("ABC");
    check(this.name, "lockup", locked && !!reported && silent, `${reported ?? "sem o aviso no log do QEMU"}; eco depois: ${JSON.stringify(this.text.slice(from))}`);

    await press(true);
    await advance(5e6);
    const held = await this.voltage(this.pins.led);
    from = this.text.length;
    await advance(20e6);
    await this.poll();
    const quiet = this.text.length === from, spoken = this.text.slice(from);
    await press(false);
    let back = false; // o [PRONTO] do boot que o NRST fez, nao o do primeiro
    for (const start = Date.now(); !back && Date.now() - start < 5000; await sleep(20)) {
      await this.poll();
      back = this.text.slice(from).includes("[PRONTO]");
    }
    const line = this.text.slice(from).match(/\[NRST\][^\r\n]*/)?.[0];
    check(this.name, "NRST", held < 0.3 && quiet && back && line?.includes("RCC_CSR=04000000, a SRAM ficou"),
          `segurado: LED a ${held.toFixed(2)} V, ${quiet ? "calado" : `falou ${JSON.stringify(spoken)}`}; solto: ${line ?? JSON.stringify(this.text.slice(from, from + 200))}`);
    await this.echo("de volta");
  }
  // De fora, no tempo do circuito: o SysTick no LED (1 ms por mudanca), o bit da serial (115200: 8,68 us) e o par complementar
  // do TIM1 (10 kHz, 25 %, 595 ns entre um desligar e o outro ligar).
  async waveTest() {
    const interval = (ns) => whenFree(() => this.client.setProperty(this.analyzer, "sampleIntervalNs", ns));
    const now = async () => (await this.client.getSimulationTime()).simulatedNs;
    // `from`: o comeco da janela, se ela comeca antes do pedido que gera as bordas.
    const record = async (simulatedNs, from = undefined) => {
      from ??= await now();
      // A espera encurta com o que falta: a memoria guarda uns 4 ms com o PWM nos dois canais, e uma pausa que chegasse 5 ms
      // depois do fim da janela ja' nao acharia o comeco dela.
      for (;;) {
        const missing = from + simulatedNs - (await this.client.getSimulationTime()).simulatedNs;
        if (missing <= 0) break;
        await sleep(Math.max(1, Math.min(5, missing / 2e6)));
      }
      // Parada: andando, as bordas do PWM enchem a memoria do analisador antes de a leitura chegar.
      await this.client.pause();
      const state = await whenFree(() => this.client.getComponentState(this.analyzer));
      await this.client.run();
      return { state, from };
    };
    // So' as bordas da janela: a memoria ainda tem amostras de antes, anotadas com o intervalo de amostragem anterior (ate'
    // 50 us depois da borda), e a primeira amostra da janela pode ser uma delas. 100 us de folga.
    const within = ({ state, from }, channel) => channelEdges(state, channel).filter((edge) => edge.t >= from + 100_000);
    await interval(1000); // o de fabrica (50 us) anota a borda ate' 50 us depois
    // A memoria do analisador (1024 amostras) guarda poucos ms com o PWM e as outras placas da sessao gravando: quatro
    // gravacoes curtas, cada uma com os intervalos que viu inteiros.
    const measured = [], tickWindows = [];
    for (let turn = 0; turn < 4; turn++) {
      const led = within(await record(5e6), 0);
      tickWindows.push(led);
      measured.push(...led.slice(1).map((edge, i) => edge.t - led[i].t));
    }
    const gaps = [...measured].sort((a, b) => a - b);
    const median = gaps[gaps.length >> 1];
    const off = measured.filter((gap) => Math.abs(gap - 1e6) >= 2000);
    check(this.name, "SysTick no pino", gaps.length >= 5 && Math.abs(median - 1e6) < 2000,
          `${gaps.length} mudancas, mediana de ${median} ns${off.length ? `, ${off.length} fora: ${off.slice(0, 12).join(" ")}` : ""}`);
    await interval(200);
    const message = "u".repeat(8); // 0x55 em maiuscula: uma mudanca por bit
    const injected = await now(); // o eco pode acabar antes de a gravacao comecar
    await whenFree(() => this.client.setProperty(this.mcu, "uart0_rx_inject_hex", Buffer.from(message).toString("hex")));
    // O primeiro byte chega ao guest 5 ms depois do pedido (LSDN_GUEST_MAX_LEAD_NS); os oito, e o eco, em mais 0,8 ms.
    const tx = within(await record(6.5e6, injected), 1);
    await interval(20);
    const pwm = await record(1e6), main = within(pwm, 2), pair = within(pwm, 3);
    await interval(50000);
    const middle = (values) => values.sort((a, b) => a - b)[values.length >> 1];
    const spans = (edges, level) => edges.slice(1).flatMap((edge, i) => (edges[i].level === level ? [edge.t - edges[i].t] : []));
    const dead = (from, to) => middle(from.filter((e) => !e.level).map((e) => (to.find((other) => other.level && other.t >= e.t)?.t ?? NaN) - e.t).filter(Number.isFinite));
    const high = middle(spans(main, 1)), low = middle(spans(main, 0)), gaps2 = [dead(main, pair), dead(pair, main)];
    // O tempo morto sai do trecho alto: 25 us - 595 ns. Amostras de 20 ns.
    check(this.name, "PWM complementar no pino", Math.abs(high - 24405) <= 40 && Math.abs(high + low - 100000) <= 40 && gaps2.every((gap) => Math.abs(gap - 595) <= 40),
      `${main.length} mudancas, alto ${high} ns, periodo ${high + low} ns, tempo morto ${gaps2} ns`);
    const bits = tx.slice(1).map((edge, i) => edge.t - tx[i].t).sort((a, b) => a - b);
    const bit = bits[bits.length >> 1];
    check(this.name, "bit da serial no pino", bits.length > 20 && Math.abs(bit - 8678) < 100, `${bits.length} mudancas, mediana de ${bit} ns (8678)`);
    return { systick: { edges: gaps.length, medianNs: median, outsideTolerance: off.length,
      intervalsNs: measured, windows: tickWindows },
      uart: { edges: bits.length, medianBitNs: bit },
      pwm: { edges: main.length, highNs: high, periodNs: high + low, deadTimeNs: gaps2 } };
  }
}
