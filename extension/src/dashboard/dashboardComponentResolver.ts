import type { WebviewComponentCatalogEntry } from "../ui/webview/model";
import { pinsForCatalogTypeId } from "../catalog/componentPins";
import { buildFpgaPins } from "../fpga/fpgaPins";
import { childPropertyOverrides, withoutChildPropertyOverrides } from "../ui/webview/childPropertyOverrides";
import type { ProjectComponent, ProjectPlcConfig } from "../project/ProjectTypes";
import type { DashboardCoreComponent } from "./DashboardSimulationSession";

export interface DashboardComponentResolutionPolicy {
  /** Snapshot captured from the installed catalog for this export/session, never the editor's globals. */
  catalog: readonly WebviewComponentCatalogEntry[];
  /** Required for native plugins, PLC/FPGA/Python and other components with environment-specific runtime setup. */
  authorizeAndResolve?: (component: ProjectComponent, entry: WebviewComponentCatalogEntry) => {
    fpga?: NonNullable<DashboardCoreComponent["fpga"]>;
    plc?: ProjectPlcConfig;
    signalAliases?: string[];
  };
}

/** Creates the resolver passed to projectDashboardModel. Unsupported runtime dependencies fail
 * before any Core process launches; an installed catalog entry alone is not proof of portability. */
export function dashboardComponentResolver(policy: DashboardComponentResolutionPolicy): (component: ProjectComponent) => DashboardCoreComponent {
  const byTypeId = new Map(policy.catalog.map((entry) => [entry.typeId, entry]));
  return (component) => {
    const entry = byTypeId.get(component.typeId);
    if (!entry || entry.disabled || entry.paletteActionCommand) {
      throw new Error(`Dashboard dependency is not available in the installed catalog: ${component.typeId}`);
    }
    const specialRuntime = component.typeId === "digital.generic_fpga" || component.typeId === "plc.instance" ||
      component.typeId === "python.programmable" || Boolean(entry.registeredSourceKind);
    const runtime = specialRuntime ? policy.authorizeAndResolve?.(component, entry) : undefined;
    if (specialRuntime && !runtime) {
      throw new Error(`Dashboard dependency requires an explicit runtime policy: ${component.typeId}`);
    }
    if (component.typeId === "digital.generic_fpga" && (!component.fpga || !runtime?.fpga)) {
      throw new Error(`Dashboard FPGA component is missing an authorized toolchain: ${component.id}`);
    }
    if (component.typeId === "plc.instance" && (!component.plc || !runtime?.plc)) {
      throw new Error(`Dashboard PLC component is missing an authorized artifact: ${component.id}`);
    }

    const pins = component.typeId === "digital.generic_fpga"
      ? buildFpgaPins(component.fpga!.ports)
      : component.typeId === "plc.instance"
        ? (component.plc!.exportedIo ?? []).map((io, index) => ({ id: io.ioId, x: 0, y: index * 12 }))
        : pinsForCatalogTypeId(component.typeId, component.properties, policy.catalog);
    if (pins.length === 0) throw new Error(`Dashboard component has no resolvable Core pins: ${component.id}`);

    const properties = Object.fromEntries(
      Object.entries({ ...(entry.defaultProperties ?? {}), ...withoutChildPropertyOverrides(component.properties) })
        .filter(([key]) => !key.startsWith("__ui_")),
    );
    return {
      id: component.id,
      typeId: component.typeId,
      properties,
      childPropertyOverrides: childPropertyOverrides(component.properties),
      pins,
      instanceName: component.label || component.id,
      signalAliases: runtime?.signalAliases ?? (component.label ? [component.label] : []),
      ...(runtime?.fpga ? { fpga: runtime.fpga } : {}),
      ...(runtime?.plc ? { plc: runtime.plc } : {}),
    };
  };
}
