import { randomUUID } from "crypto";
import { CoreClient } from "../ipc/CoreClient";
import { CoreProcess } from "../ipc/CoreProcess";
import { subsystemTopologicalOrder } from "../ui/webview/subsystemModel";
import { materializeEmbeddedSubcircuit } from "../project/embeddedSubcircuits";
import type { SubsystemDefinition } from "../ui/webview/subsystemModel";
import type { ProjectPlcConfig } from "../project/ProjectTypes";
import type { ChildPropertyOverride } from "../ui/webview/childPropertyOverrides";

export interface DashboardCoreComponent {
  id: string;
  typeId: string;
  properties: Record<string, unknown>;
  childPropertyOverrides?: readonly ChildPropertyOverride[];
  pins: Array<{ id: string; x: number; y: number }>;
  instanceName?: string;
  signalAliases?: string[];
  fpga?: {
    sources: string[];
    top: string;
    standard: string;
    ports: Array<{ name: string; direction: "in" | "out"; width: number; downto: boolean; leftIndex?: number; rightIndex?: number }>;
    ghdlBinary: string;
    vpiModulePath: string;
    cacheRootDir: string;
    sourceRootDir: string;
  };
  /** Prepared only by the package provider; applied by prepareComponent after Core instance creation. */
  plc?: ProjectPlcConfig;
}

export interface DashboardCoreEndpoint {
  componentId: string;
  pinId: string;
}

export interface DashboardCoreModel {
  components: readonly DashboardCoreComponent[];
  wires: readonly { from: DashboardCoreEndpoint; to: DashboardCoreEndpoint }[];
  /** Embedded subsystem definitions, registered before components are created. */
  subcircuits?: readonly SubsystemDefinition[];
  workspace?: readonly { name: string; value: string }[];
  simulationConfig?: Parameters<CoreClient["setSimulationConfig"]>[0];
}

export interface DashboardCoreClientPort {
  start(): Promise<void>;
  stop(): Promise<void>;
  setSimulationConfig(config: Parameters<CoreClient["setSimulationConfig"]>[0]): Promise<void>;
  setModelWorkspace(variables: Array<{ name: string; value: string }>): Promise<unknown>;
  registerAdhocSubcircuitDefinition(manifestPath: string, options?: { replace?: boolean }): Promise<unknown>;
  addComponent: CoreClient["addComponent"];
  connectWire(componentA: string, pinA: string, componentB: string, pinB: string): Promise<void>;
  run(): Promise<void>;
  pause(): Promise<void>;
  resume(): Promise<void>;
  step(): Promise<void>;
  stopSimulation(): Promise<void>;
  setProperty(instanceId: string, name: string, value: unknown): Promise<unknown>;
  setSubcircuitChildProperty(instanceId: string, localId: string, name: string, value: unknown): Promise<unknown>;
  getProperty(instanceId: string, name: string): Promise<unknown>;
  getComponentState(instanceId: string): Promise<Buffer>;
  getComponentStates(items: Array<{ key: string; instanceId: string }>): Promise<Record<string, Buffer>>;
}

export interface DashboardCoreProcessPort {
  start(): void;
  kill(): void;
  onExit(listener: (code: number | null) => void): void;
  onError(listener: (error: Error) => void): void;
}

export interface DashboardCoreSessionOptions {
  executablePath: string;
  model: DashboardCoreModel;
  /** Register only dependencies already validated and authorized by the package provider. */
  prepareDependencies?: (client: DashboardCoreClientPort) => Promise<void>;
  /** Additional component-specific runtime setup (for example, a validated PLC artifact). */
  prepareComponent?: (client: DashboardCoreClientPort, component: DashboardCoreComponent, instanceId: string) => Promise<void>;
  createProcess?: (executablePath: string, pipeName: string) => DashboardCoreProcessPort;
  createClient?: (pipeName: string) => DashboardCoreClientPort;
}

/** Owns a fresh Core process for one dashboard; never uses the schematic editor's global Core. */
export class DashboardCoreSession {
  private readonly options: DashboardCoreSessionOptions;
  private pipeName = "";
  private process?: DashboardCoreProcessPort;
  private client?: DashboardCoreClientPort;
  private readonly instanceByComponent = new Map<string, string>();
  private readonly boundaryByComponent = new Map<string, Record<string, { instanceId: string; pinId: string }>>();
  private _started = false;
  private _closed = false;

  constructor(options: DashboardCoreSessionOptions) {
    this.options = options;
    this.validateModel(options.model);
  }

  get started(): boolean { return this._started && !this._closed; }

  async start(): Promise<void> {
    if (this._closed) throw new Error("Dashboard Core session is closed.");
    if (this._started) return;
    const processFactory = this.options.createProcess ??
      ((executable, pipe) => new CoreProcess({ executablePath: executable, pipeName: pipe }));
    const clientFactory = this.options.createClient ?? ((pipe) => new CoreClient(pipe));
    this.pipeName = `lasecsimul-dashboard-${process.pid}-${randomUUID()}`;
    const coreProcess = processFactory(this.options.executablePath, this.pipeName);
    const client = clientFactory(this.pipeName);
    this.process = coreProcess;
    this.client = client;
    coreProcess.onExit(() => { this._started = false; });
    coreProcess.onError(() => { this._started = false; });
    try {
      coreProcess.start();
      await client.start();
      await this.options.prepareDependencies?.(client);
      for (const definition of subsystemTopologicalOrder(this.options.model.subcircuits ?? [])) {
        await client.registerAdhocSubcircuitDefinition(
          materializeEmbeddedSubcircuit(definition),
          { replace: true },
        );
      }
      await client.setSimulationConfig(this.options.model.simulationConfig ?? {});
      await client.setModelWorkspace([...(this.options.model.workspace ?? [])]);
      for (const component of this.options.model.components) {
        const response = await client.addComponent(
          component.typeId,
          { ...component.properties },
          component.pins.map((pin) => ({ ...pin })),
          component.instanceName ?? component.id,
          [...(component.signalAliases ?? [])],
          component.fpga,
        );
        this.instanceByComponent.set(component.id, response.instanceId);
        const boundary = { ...response.exposedPins, ...response.exposedSignalPins };
        if (Object.keys(boundary).length) this.boundaryByComponent.set(component.id, boundary);
        for (const override of component.childPropertyOverrides ?? []) {
          await client.setSubcircuitChildProperty(response.instanceId, override.innerComponentId, override.name, override.value);
        }
        await this.options.prepareComponent?.(client, component, response.instanceId);
      }
      for (const wire of this.options.model.wires) {
        const from = this.resolve(wire.from);
        const to = this.resolve(wire.to);
        await client.connectWire(from.instanceId, from.pinId, to.instanceId, to.pinId);
      }
      await client.run();
      this._started = true;
    } catch (error) {
      await this.destroyCore();
      throw error;
    }
  }

  async pause(): Promise<void> { await this.requireClient().pause(); }
  async resume(): Promise<void> { await this.requireClient().resume(); }
  async step(): Promise<void> { await this.requireClient().step(); }
  async stopSimulation(): Promise<void> { await this.requireClient().stopSimulation(); }

  async reset(): Promise<void> {
    if (this._closed) throw new Error("Dashboard Core session is closed.");
    await this.destroyCore();
    this._started = false;
    await this.start();
  }

  async setProperty(componentId: string, property: string, value: unknown): Promise<unknown> {
    const instanceId = this.instanceByComponent.get(componentId);
    if (!instanceId) throw new Error(`Dashboard component not found: ${componentId}`);
    return this.requireClient().setProperty(instanceId, property, value);
  }

  async getProperty(componentId: string, property: string): Promise<unknown> {
    const instanceId = this.instanceByComponent.get(componentId);
    if (!instanceId) throw new Error(`Dashboard component not found: ${componentId}`);
    return this.requireClient().getProperty(instanceId, property);
  }

  async getComponentState(componentId: string): Promise<Buffer> {
    const instanceId = this.instanceByComponent.get(componentId);
    if (!instanceId) throw new Error(`Dashboard component not found: ${componentId}`);
    return this.requireClient().getComponentState(instanceId);
  }

  async getComponentStates(componentIds: readonly string[]): Promise<ReadonlyMap<string, Buffer>> {
    const items = componentIds.map((componentId, index) => {
      const instanceId = this.instanceByComponent.get(componentId);
      if (!instanceId) throw new Error(`Dashboard component not found: ${componentId}`);
      return { key: `output_${index}`, instanceId };
    });
    const states = await this.requireClient().getComponentStates(items);
    return new Map(items.map(({ key }, index) => [componentIds[index]!, states[key]!]));
  }

  async close(): Promise<void> {
    if (this._closed) return;
    this._closed = true;
    await this.destroyCore();
    this._started = false;
  }

  private resolve(endpoint: DashboardCoreEndpoint): { instanceId: string; pinId: string } {
    const boundary = this.boundaryByComponent.get(endpoint.componentId)?.[endpoint.pinId];
    if (boundary) return boundary;
    const instanceId = this.instanceByComponent.get(endpoint.componentId);
    if (!instanceId) throw new Error(`Dashboard wire references unknown component: ${endpoint.componentId}`);
    return { instanceId, pinId: endpoint.pinId };
  }

  private requireClient(): DashboardCoreClientPort {
    if (!this.started || !this.client) throw new Error("Dashboard Core session is not running.");
    return this.client;
  }

  private validateModel(model: DashboardCoreModel): void {
    if (model.components.length > 10_000 || model.wires.length > 50_000) {
      throw new Error("Dashboard model exceeds the Core session limits.");
    }
    const ids = new Set<string>();
    for (const component of model.components) {
      if (!component.id || ids.has(component.id) || !component.typeId || component.typeId.length > 256 ||
          component.pins.length > 256 || component.properties === null || typeof component.properties !== "object") {
        throw new Error("Dashboard model has an invalid or duplicate component ID.");
      }
      const pinIds = new Set<string>();
      for (const pin of component.pins) {
        if (!pin.id || pinIds.has(pin.id) || !Number.isFinite(pin.x) || !Number.isFinite(pin.y)) {
          throw new Error(`Dashboard component has invalid pin data: ${component.id}`);
        }
        pinIds.add(pin.id);
      }
      ids.add(component.id);
    }
    for (const wire of model.wires) {
      if (!ids.has(wire.from.componentId) || !ids.has(wire.to.componentId) ||
          !wire.from.pinId || !wire.to.pinId) {
        throw new Error("Dashboard model contains an unresolved wire endpoint.");
      }
    }
  }

  private async destroyCore(): Promise<void> {
    const client = this.client;
    const process = this.process;
    this.client = undefined;
    this.process = undefined;
    this.instanceByComponent.clear();
    this.boundaryByComponent.clear();
    try { await client?.stop(); } catch { /* Core may have exited already. */ }
    try { process?.kill(); } catch { /* Best effort process cleanup. */ }
  }
}
