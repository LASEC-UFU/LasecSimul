import type { WebviewComponentCatalogEntry } from "../ui/webview/model";
import { dashboardComponentResolver } from "./dashboardComponentResolver";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";

const { test, finish } = createTestRunner("Dashboard component resolution policy");

(async () => {
  await test("resolves ordinary components against a captured catalog and strips editor-only properties", () => {
    const resolve = dashboardComponentResolver({ catalog: [{
      typeId: "passive.resistor", label: "Resistor", category: "Passives", pinCount: 2, pinIds: ["left", "right"],
    }] as WebviewComponentCatalogEntry[] });
    const result = resolve({
      id: "r1", typeId: "passive.resistor", label: "R1",
      properties: { resistance: 1000, __ui_selected: true, "@inner.value": 5 },
    });
    assert(result.pins.map((pin) => pin.id).join(",") === "left,right", "pins should come from installed catalog snapshot");
    assert(result.instanceName === "R1", "instance label should be retained for Core aliasing");
    assert(!("__ui_selected" in result.properties) && !("@inner.value" in result.properties), "editor-only properties must not enter runtime Core");
    assert(result.childPropertyOverrides?.[0]?.innerComponentId === "inner" && result.childPropertyOverrides[0].value === 5, "subcircuit instance overrides must be retained for Core setup");
  });

  await test("rejects absent catalog entries and dependencies without explicit runtime policy", () => {
    const resolve = dashboardComponentResolver({ catalog: [{
      typeId: "custom.device", label: "Device", category: "Devices", pinCount: 1, pinIds: ["io"], registeredSourceKind: "abi-device",
    }] as WebviewComponentCatalogEntry[] });
    let denied = false;
    try { resolve({ id: "d1", typeId: "custom.device", properties: {} }); } catch { denied = true; }
    assert(denied, "native device dependency must be denied without runtime preparation");
    let missing = false;
    try { dashboardComponentResolver({ catalog: [] })({ id: "ghost", typeId: "missing", properties: {} }); } catch { missing = true; }
    assert(missing, "unknown component type must fail closed");
  });

  process.exitCode = finish().failed ? 1 : 0;
})();
