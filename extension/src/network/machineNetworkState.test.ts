import * as assert from "assert";
import * as fs from "fs";
import * as path from "path";
import {
  DEFAULT_GATEWAY_PORT,
  groupsIncludeAdministrators,
  isMachineNetworkConfigCurrent,
  linuxLabNetworkCommand,
  machineGatewayPort,
  NETWORK_SCHEMA_VERSION,
  REQUIRED_NETWORK_INFRASTRUCTURE,
  setupFailureSummary,
  shouldOfferMachineNetworkSetup,
} from "./machineNetworkState";

const current = { schemaVersion: NETWORK_SCHEMA_VERSION, infrastructureVersion: REQUIRED_NETWORK_INFRASTRUCTURE, gatewayPort: 9011 };

assert.strictEqual(
  shouldOfferMachineNetworkSetup({ platform: "win32", infrastructureCurrent: false }),
  true,
  "sem a rede (ou com a de uma versão antiga), a extensão oferece instalar, sem depender de modo",
);
assert.strictEqual(
  shouldOfferMachineNetworkSetup({ platform: "win32", infrastructureCurrent: true }),
  false,
  "rede atual: nada a oferecer, mesmo depois de atualizar a extensão",
);
assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "win32",
    infrastructureCurrent: false,
    dismissedInfrastructure: REQUIRED_NETWORK_INFRASTRUCTURE,
  }),
  false,
  "a recusa vale até a rede mudar de novo",
);
assert.strictEqual(
  shouldOfferMachineNetworkSetup({
    platform: "win32",
    infrastructureCurrent: false,
    dismissedInfrastructure: REQUIRED_NETWORK_INFRASTRUCTURE - 1,
  }),
  true,
  "uma rede nova volta a ser oferecida a quem recusou a anterior",
);
assert.strictEqual(shouldOfferMachineNetworkSetup({ platform: "linux", infrastructureCurrent: false }), true);
assert.strictEqual(
  shouldOfferMachineNetworkSetup({ platform: "darwin", infrastructureCurrent: false }),
  false,
  "no macOS não há rede para oferecer",
);

assert.strictEqual(isMachineNetworkConfigCurrent(current), true);
assert.strictEqual(
  isMachineNetworkConfigCurrent({ ...current, infrastructureVersion: REQUIRED_NETWORK_INFRASTRUCTURE + 3, productVersion: "0.0.200" }),
  true,
  "uma rede instalada por uma versão mais nova atende esta",
);
assert.strictEqual(
  isMachineNetworkConfigCurrent({ ...current, infrastructureVersion: REQUIRED_NETWORK_INFRASTRUCTURE - 1 }),
  false,
  "rede mais antiga que a necessária precisa ser instalada de novo",
);
assert.strictEqual(
  isMachineNetworkConfigCurrent({ schemaVersion: 2, gatewayPort: 9011, productVersion: "0.0.129", natConflict: true }),
  false,
  "a rede de antes (modos, WinNAT, bridge) precisa da instalação nova",
);
assert.strictEqual(isMachineNetworkConfigCurrent({ ...current, gatewayPort: 0 }), false);
assert.strictEqual(isMachineNetworkConfigCurrent(undefined), false);
assert.strictEqual(isMachineNetworkConfigCurrent("invalid"), false);

assert.strictEqual(machineGatewayPort({ ...current, gatewayPort: 9123 }), 9123);
assert.strictEqual(machineGatewayPort(undefined), DEFAULT_GATEWAY_PORT);

assert.strictEqual(
  groupsIncludeAdministrators(
    '"Todos","Grupo bem-conhecido","S-1-1-0","Grupo obrigatório, Habilitado por padrão, Grupo habilitado"\r\n' +
      '"BUILTIN\\Administradores","Alias","S-1-5-32-544","Grupo usado somente para negação"\r\n',
  ),
  true,
  "um administrador com o UAC ligado também é administrador",
);
assert.strictEqual(
  groupsIncludeAdministrators('"BUILTIN\\Usuários","Alias","S-1-5-32-545","Grupo obrigatório"\r\n'),
  false,
);

assert.strictEqual(
  linuxLabNetworkCommand({ script: "/home/ana d'arc/ext/lab-network.sh", core: "/home/ana/core", version: "0.0.130" }),
  "sudo bash '/home/ana d'\\''arc/ext/lab-network.sh' install --version '0.0.130' --core '/home/ana/core'",
  "espaço e aspas no caminho chegam inteiros ao shell",
);

// A versão da rede é a mesma nos três lugares que a gravam ou exigem.
const repository = path.resolve(__dirname, "..", "..", "..", "..");
const bootstrapper = fs.readFileSync(path.join(repository, "packaging", "windows-bootstrapper", "Program.cs"), "utf8");
const linuxScript = fs.readFileSync(path.join(repository, "packaging", "linux-network", "lab-network.sh"), "utf8");
assert.strictEqual(
  Number(/NetworkInfrastructureVersion = (\d+);/.exec(bootstrapper)?.[1]),
  REQUIRED_NETWORK_INFRASTRUCTURE,
  "o instalador do Windows grava a versão da rede que a extensão exige",
);
assert.strictEqual(Number(/NetworkSchemaVersion = (\d+);/.exec(bootstrapper)?.[1]), NETWORK_SCHEMA_VERSION);
assert.strictEqual(
  Number(/^INFRASTRUCTURE=(\d+)$/m.exec(linuxScript)?.[1]),
  REQUIRED_NETWORK_INFRASTRUCTURE,
  "o script do Linux grava a versão da rede que a extensão exige",
);

// O motivo de uma falha do instalador, como o setup.log o grava (Program.cs, Main).
assert.strictEqual(
  setupFailureSummary(
    "2026-12-14T07:06:27 BEGIN: --provision-network\n" +
      "2026-12-14T07:06:54 FALHA: System.InvalidOperationException: Falha ao configurar a TAP: acesso negado\n" +
      "   at LasecSimul.Setup.Program.ConfigureTap(String tapName, Int32 networkNamespace)\n",
  ),
  "Falha ao configurar a TAP: acesso negado",
);
assert.strictEqual(setupFailureSummary("2026-12-14T07:06:54 COMMAND: schtasks.exe /Run; exit=0\n"), undefined);

console.log("machineNetworkState tests passed");
