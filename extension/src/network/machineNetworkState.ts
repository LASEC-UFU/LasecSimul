export interface MachineNetworkConfig {
  schemaVersion?: number;
  gatewayPort?: number;
  productVersion?: string;
  /** O WinNAT ja' era de outra rede (Docker, WSL, Hyper-V): o ESP32 alcanca o computador, mas nao a internet. */
  natConflict?: boolean;
}

/** A linha que explica a falha do instalador, tirada do setup.log ("FALHA: System.X: mensagem"). */
export function setupFailureSummary(setupLog: string): string | undefined {
  const match = /FALHA: (?:[\w.]+(?:Exception|Error): )?([^\r\n]+)/.exec(setupLog);
  return match?.[1]?.trim() || undefined;
}

export interface MachineNetworkSetupOfferState {
  platform: NodeJS.Platform;
  infrastructureCurrent: boolean;
  extensionVersion: string;
  dismissedVersion?: string;
}

/** A oferta feita pela extensão instalada via Marketplace independe do modo de rede atual.
 *
 * Uma instalação nova começa em `disabled`, portanto condicionar a pergunta a `lab-bridge`
 * tornaria o onboarding inalcançável justamente para quem acabou de instalar a extensão. */
export function shouldOfferMachineNetworkSetup(state: MachineNetworkSetupOfferState): boolean {
  return (state.platform === "win32" || state.platform === "linux")
    && !state.infrastructureCurrent
    && state.dismissedVersion !== state.extensionVersion;
}

/** A infraestrutura global só está atual quando schema, porta e versão do produto coincidem.
 *
 * Até a v0.0.13, network.json não registrava a versão. Depois de uma atualização pelo
 * Marketplace, a Extension confundia "há alguma infraestrutura" com "a infraestrutura desta
 * versão está instalada" e nunca buscava o setup.exe correspondente no GitHub Release.
 *
 * `expectedProductVersion` ausente aceita qualquer versão: no Linux não há driver, e o serviço já
 * instalado atende as versões seguintes da extensão. */
export function isMachineNetworkConfigCurrent(
  value: unknown,
  expectedGatewayPort: number,
  expectedProductVersion?: string,
): boolean {
  if (!value || typeof value !== "object" || Array.isArray(value)) return false;
  const config = value as MachineNetworkConfig;
  return config.schemaVersion === 2
    && config.gatewayPort === expectedGatewayPort
    && (expectedProductVersion === undefined || config.productVersion === expectedProductVersion);
}

/** Comando que instala a rede `lab-router` no Linux (packaging/linux-network/lab-network.sh). */
export function linuxLabNetworkCommand(options: {
  script: string;
  core: string;
  gatewayPort: number;
  namespace: number;
  version: string;
}): string {
  const quote = (text: string): string => `'${text.replace(/'/g, "'\\''")}'`;
  // -1 é "não configurado": o Core usa 42 (McuController.cpp::labRouterOpenEthArgument).
  const namespace = options.namespace >= 0 ? options.namespace : 42;
  return `sudo bash ${quote(options.script)} install --port ${options.gatewayPort} --namespace ${namespace}`
    + ` --version ${quote(options.version)} --core ${quote(options.core)}`;
}
