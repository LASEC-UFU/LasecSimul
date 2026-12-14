import * as assert from "assert";
import { isMachineNetworkConfigCurrent, linuxLabNetworkCommand, setupFailureSummary, shouldOfferMachineNetworkSetup } from "./machineNetworkState";

assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "win32",
    infrastructureCurrent: false,
    extensionVersion: "0.0.23",
  }),
  true,
  "instalação nova do Marketplace deve oferecer a infraestrutura com o modo padrão disabled",
);

assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "win32",
    infrastructureCurrent: true,
    extensionVersion: "0.0.23",
  }),
  false,
  "infraestrutura atual não deve gerar uma oferta redundante",
);

assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "win32",
    infrastructureCurrent: false,
    extensionVersion: "0.0.23",
    dismissedVersion: "0.0.23",
  }),
  false,
  "recusa explícita continua valendo para a versão atual",
);

assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "win32",
    infrastructureCurrent: false,
    extensionVersion: "0.0.23",
    dismissedVersion: "0.0.22",
  }),
  true,
  "uma nova versão pode oferecer a infraestrutura novamente",
);

assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "linux",
    infrastructureCurrent: false,
    extensionVersion: "0.0.23",
  }),
  true,
  "no Linux a rede do laboratório também é oferecida",
);

assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "darwin",
    infrastructureCurrent: false,
    extensionVersion: "0.0.23",
  }),
  false,
  "no macOS não há rede de laboratório para oferecer",
);

assert.strictEqual(
  isMachineNetworkConfigCurrent({ schemaVersion: 2, gatewayPort: 9011, productVersion: "0.0.126" }, 9011),
  true,
  "sem versão esperada (Linux), o serviço já instalado continua valendo depois de atualizar a extensão",
);

assert.strictEqual(
  linuxLabNetworkCommand({
    script: "/home/ana d'arc/ext/lab-network.sh",
    core: "/home/ana/core",
    gatewayPort: 9011,
    namespace: -1,
    version: "0.0.127",
  }),
  "sudo bash '/home/ana d'\\''arc/ext/lab-network.sh' install --port 9011 --namespace 42 --version '0.0.127' --core '/home/ana/core'",
  "espaço e aspas no caminho chegam inteiros ao shell; namespace não configurado é o 42 do Core",
);

assert.strictEqual(
  isMachineNetworkConfigCurrent(
    { schemaVersion: 2, gatewayPort: 9011, productVersion: "0.0.15" },
    9011,
    "0.0.15",
  ),
  true,
  "schema, porta e versão exatos devem dispensar novo download",
);

assert.strictEqual(
  isMachineNetworkConfigCurrent({ schemaVersion: 1, gatewayPort: 9011 }, 9011, "0.0.15"),
  false,
  "configuração legada da v0.0.13 sem versão precisa baixar o setup atual",
);

assert.strictEqual(
  isMachineNetworkConfigCurrent(
    { schemaVersion: 2, gatewayPort: 9011, productVersion: "0.0.13" },
    9011,
    "0.0.15",
  ),
  false,
  "infraestrutura de versão anterior precisa ser atualizada",
);

assert.strictEqual(
  isMachineNetworkConfigCurrent(
    { schemaVersion: 2, gatewayPort: 9012, productVersion: "0.0.15" },
    9011,
    "0.0.15",
  ),
  false,
  "porta divergente continua exigindo reparo",
);

assert.strictEqual(isMachineNetworkConfigCurrent(undefined, 9011, "0.0.15"), false);
assert.strictEqual(isMachineNetworkConfigCurrent("invalid", 9011, "0.0.15"), false);

// O motivo de uma falha do instalador, como o setup.log o grava (Program.cs, Main).
assert.strictEqual(
  setupFailureSummary(
    "2026-12-14T07:06:27 BEGIN: --provision-network\n" +
      "2026-12-14T07:06:54 FALHA: System.InvalidOperationException: Falha ao configurar a TAP roteada: acesso negado\n" +
      "   at LasecSimul.Setup.Program.ConfigureRoutedTap(String tapName, Int32 networkNamespace)\n",
  ),
  "Falha ao configurar a TAP roteada: acesso negado",
);
assert.strictEqual(setupFailureSummary("2026-12-14T07:06:54 COMMAND: schtasks.exe /Run; exit=0\n"), undefined);

console.log("machineNetworkState tests passed");
