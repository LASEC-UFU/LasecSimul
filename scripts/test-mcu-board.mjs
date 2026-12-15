#!/usr/bin/env node
// Autoteste de placa: sobe o Core, poe uma ou mais placas num circuito e roda em cada uma o firmware de autoteste da familia
// dela (scripts/lib/esp-board.mjs, scripts/lib/stm32-board.mjs). Placas de familias diferentes cabem na mesma sessao.
//
// Uso: node scripts/test-mcu-board.mjs [--boards esp32s3,esp32,stm32f405] [--qemu <qemu-system-xtensa>]
//      [--qemu-arm <qemu-system-arm>] [--firmware-dir <pasta .pio/build do ESP>] [--core <lasecsimul-core>] [--rate 1]
//      [--timeout 60] [--verbose] [--log <arquivo>: o log do Core]
// Repetir um chip em --boards poe duas placas dele na mesma sessao.
import { check, option, result, sleep, startCore, verbose } from "./lib/board-session.mjs";
import { CHIPS, EspBoard } from "./lib/esp-board.mjs";
import { STM32_CHIPS, Stm32Board } from "./lib/stm32-board.mjs";

const family = (chip) => (CHIPS[chip] ? EspBoard : STM32_CHIPS[chip] ? Stm32Board : undefined);
const boards = option("boards", "esp32,esp32s3,esp32s3_otg,stm32f405").split(",").filter(Boolean);
const rate = Number(option("rate", "1"));
for (const chip of boards) {
  if (!family(chip)) throw new Error(`Chip sem tabela de pinos: ${chip}. Ha': ${Object.keys({ ...CHIPS, ...STM32_CHIPS }).join(", ")}`);
  const missing = family(chip).missing(chip);
  if (missing) throw new Error(missing);
}

let session;
try {
  session = await startCore();
  const { client } = session;
  for (const file of new Set(boards.map((chip) => family(chip).definition(chip)).filter(Boolean)))
    await client.registerAdhocSubcircuitDefinition(file);
  const placed = boards.map((chip, index) => new (family(chip))(client, chip, index));
  for (const board of placed) await board.build();
  await client.setSimulationConfig({
    targetStepUs: 0, realTimeRate: rate, maxNonLinearIterations: 0, performanceProfiling: false, integrationMethod: "automatic",
    adaptiveTimeStep: true, initialStepNs: 100, minimumStepNs: 1, maximumStepNs: 100000, relativeTolerance: 1e-4, absoluteTolerance: 1e-9,
  });
  await client.run();
  const started = Date.now();
  await Promise.all(placed.map((board) => board.start()));
  await Promise.all(placed.map((board) => board.verify()));

  // Pausar congela o programa; seguir continua de onde parou.
  const before = (await client.getSimulationTime()).simulatedNs;
  await client.pause();
  await sleep(100);
  const paused = (await client.getSimulationTime()).simulatedNs;
  await sleep(300);
  const later = (await client.getSimulationTime()).simulatedNs;
  check("sessao", "pausa", paused === later, `${paused} ns e depois ${later} ns`);
  await client.run();
  for (const board of placed) await board.echo("segue");

  // Recarregar uma placa nao mexe nas outras. O log do QEMU e' o da ultima carga: numa falha, mostra tambem o de antes.
  const logTail = async (board) => `${(await client.getMcuLogs(board.mcu)).slice(-Number(option("mcu-log", "3000")))}`;
  if (placed.length) {
    if (verbose && result.failures) console.log(`---- ${placed[0].name}, antes da recarga\n${placed[0].text}\n${await logTail(placed[0])}`);
    await placed[0].start();
    const again = await placed[0].waitFor("[PRONTO]");
    check(placed[0].name, "recarga do firmware", again, again ? "rodou de novo" : placed[0].text.slice(-300));
    for (const board of placed.slice(1)) await board.echo("sigo aqui");
  }
  const time = await client.getSimulationTime();
  console.log(`${boards.join(" + ")}: ${((time.simulatedNs) / 1e9).toFixed(2)} s simulados em ${((Date.now() - started) / 1000).toFixed(2)} s`);
  if (verbose && result.failures) for (const board of placed) console.log(`---- ${board.name}\n${board.text}\n${await logTail(board)}`);
  await client.stopSimulation(20000);
} catch (error) {
  result.failures++;
  console.log("ERRO", error, session?.log().slice(-3000));
} finally {
  session?.stop();
}
console.log(result.failures ? `${result.failures} verificacao(oes) falharam` : "tudo certo");
process.exitCode = result.failures ? 1 : 0;
