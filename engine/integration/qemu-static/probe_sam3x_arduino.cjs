// SPDX-License-Identifier: GPL-3.0-or-later
// Diagnostic only: collect the first real Core/Arduino boundary, never approve boot.
const fs = require('fs'), path = require('path'), crypto = require('crypto');
const [ts, host, provider, descriptor, elf, output] = process.argv.slice(2).map(name => path.resolve(name));
const { CoreClient } = require(path.join(ts, 'src/ipc/CoreClient.js'));
const { CoreProcess } = require(path.join(ts, 'src/ipc/CoreProcess.js'));
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
(async () => {
  fs.mkdirSync(output, { recursive: false });
  const pipe = `sam-arduino-boundary-${process.pid}`, processHost = new CoreProcess({ executablePath: host, pipeName: pipe });
  const client = new CoreClient(pipe, { connectTimeoutMs: 15000 });let logs = '', exitCode;
  processHost.onExit(code => { exitCode = code; });
  try {
    processHost.start();await client.start();
    const chip = await client.addCheckedMcu({ profile: 'sam3x-pio-clock', chipDescriptor: descriptor });
    await client.setSimulationConfig({ realTimeRate: 0 });await client.run({ startPaused: true });
    await client.loadCheckedMcuFirmwareGroup([{ instanceId: chip.instanceId, cpuLibrary: provider,
      chipDescriptor: descriptor, firmwarePath: elf, firmwareFormat: 'elf' }]);
    await client.resume();
    for (let i = 0; i < 100; ++i) {
      await new Promise(resolve => setTimeout(resolve, 100));logs = await client.getMcuLogs(chip.instanceId);
      if (/unsupported|not implemented|routing is not|fault|failed/i.test(logs)) break;
    }
    await client.pause();const time = await client.getSimulationTime();
    fs.writeFileSync(path.join(output, 'mcu.log'), logs);
    await client.stopSimulation();await client.stop();
    const end = Date.now() + 10000;while (exitCode === undefined && Date.now() < end) await new Promise(resolve => setTimeout(resolve, 10));
    if (exitCode !== 0) throw new Error(`Core exit ${exitCode}`);
    const report = { diagnostic: true, runtimeAccepted: false, fullAuditComplete: false, time,
      inputs: Object.fromEntries([__filename, host, provider, descriptor, elf].map(file => [file, hash(file)])),
      logSha256: hash(path.join(output, 'mcu.log')), logs, shutdownClean: true };
    fs.writeFileSync(path.join(output, 'report.json'), JSON.stringify(report, null, 2));console.log(JSON.stringify(report));
  } finally { await client.stop().catch(() => {});if (processHost.isRunning) processHost.forceKill(); }
})().catch(error => { console.error(error);process.exitCode = 1; });
