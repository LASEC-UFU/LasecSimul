/** A versão da rede do LasecSimul que esta extensão precisa: no Windows o driver TAP, a placa LasecSimul TAP
 * (10.42.0.1) e a tarefa do gateway; no Linux a interface lasecsimul0 e o serviço. Independe da versão do produto: a
 * extensão só pede para instalar de novo quando a rede instalada é mais antiga que esta. Aumente junto com
 * `NetworkInfrastructureVersion` (packaging/windows-bootstrapper/Program.cs) e `INFRASTRUCTURE`
 * (packaging/linux-network/lab-network.sh) quando a rede mudar; machineNetworkState.test.ts confere os três. */
/* 2 (2026-12-15): o gateway faz a rede de cada softAP e o endereco de laboratorio 10.42.<slot>.1 (docs/74). */
export const REQUIRED_NETWORK_INFRASTRUCTURE = 2;
/** O formato do network.json desde a rede única (antes, 2: com modo, bridge e WinNAT). */
export const NETWORK_SCHEMA_VERSION = 3;
export const DEFAULT_GATEWAY_PORT = 9011;

export interface MachineNetworkConfig {
  schemaVersion?: number;
  infrastructureVersion?: number;
  gatewayPort?: number;
  productVersion?: string;
}

/** A linha que explica a falha do instalador, tirada do setup.log ("FALHA: System.X: mensagem"). */
export function setupFailureSummary(setupLog: string): string | undefined {
  const match = /FALHA: (?:[\w.]+(?:Exception|Error): )?([^\r\n]+)/.exec(setupLog);
  return match?.[1]?.trim() || undefined;
}

export interface MachineNetworkSetupOfferState {
  platform: NodeJS.Platform;
  infrastructureCurrent: boolean;
  /** A versão da rede cuja oferta o usuário dispensou ("Não perguntar novamente"). */
  dismissedInfrastructure?: number;
}

/** A rede é uma só e vale para todos: a oferta não depende de modo nem da versão da extensão, só de a rede instalada
 * ser mais antiga que a necessária. Uma atualização que não mexe na rede não pergunta nada. */
export function shouldOfferMachineNetworkSetup(state: MachineNetworkSetupOfferState): boolean {
  return (state.platform === "win32" || state.platform === "linux")
    && !state.infrastructureCurrent
    && state.dismissedInfrastructure !== REQUIRED_NETWORK_INFRASTRUCTURE;
}

/** Instalada e nova o bastante: o formato da rede única e uma versão igual ou mais nova que a necessária (uma
 * instalação feita por uma versão mais nova do LasecSimul atende esta). */
export function isMachineNetworkConfigCurrent(value: unknown): boolean {
  if (!value || typeof value !== "object" || Array.isArray(value)) return false;
  const config = value as MachineNetworkConfig;
  return config.schemaVersion === NETWORK_SCHEMA_VERSION
    && typeof config.infrastructureVersion === "number"
    && config.infrastructureVersion >= REQUIRED_NETWORK_INFRASTRUCTURE
    && validPort(config.gatewayPort);
}

/** A porta onde o gateway desta máquina escuta: a do network.json, ou a de sempre. */
export function machineGatewayPort(config: MachineNetworkConfig | undefined): number {
  return validPort(config?.gatewayPort) ? config!.gatewayPort! : DEFAULT_GATEWAY_PORT;
}

function validPort(port: unknown): port is number {
  return typeof port === "number" && Number.isInteger(port) && port > 0 && port <= 65535;
}

/** `whoami /groups /fo csv /nh`: o grupo Administradores (S-1-5-32-544) aparece para um administrador, mesmo com o
 * UAC (então marcado "usado somente para negação"); para os outros usuários, não aparece. */
export function groupsIncludeAdministrators(whoamiGroups: string): boolean {
  return /"S-1-5-32-544"/i.test(whoamiGroups);
}

/** Comando que instala a rede no Linux (packaging/linux-network/lab-network.sh). */
export function linuxLabNetworkCommand(options: {
  script: string;
  core: string;
  version: string;
}): string {
  const quote = (text: string): string => `'${text.replace(/'/g, "'\\''")}'`;
  return `sudo bash ${quote(options.script)} install --version ${quote(options.version)} --core ${quote(options.core)}`;
}
