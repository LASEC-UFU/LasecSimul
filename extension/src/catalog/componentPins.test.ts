import type { WebviewComponentCatalogEntry } from "../ui/webview/model";
import { pinsForCatalogTypeId } from "./componentPins";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";

const { test, finish } = createTestRunner("Catalog-based pin resolution");

(async () => {
  await test("uses a captured catalog snapshot for static and dynamic component pins", () => {
    const catalog = [
      { typeId: "passive.custom", label: "Custom", category: "Test", pinCount: 2, pinIds: ["left", "right"] },
      {
        typeId: "switches.bus", label: "Bus", category: "Test", pinCount: 0,
        package: {
          width: 20, height: 20, pins: [{ id: "enable" }],
          dynamicLayout: { pinGroups: [{ countProp: "bits", idPrefix: "bit-", x: 0, y: 0 }] },
        },
      },
    ] as WebviewComponentCatalogEntry[];
    const staticPins = pinsForCatalogTypeId("passive.custom", {}, catalog);
    assert(staticPins.map((pin) => pin.id).join(",") === "left,right", "static IDs should come from the provided catalog");
    const dynamicPins = pinsForCatalogTypeId("switches.bus", { bits: 3 }, catalog);
    assert(dynamicPins.map((pin) => pin.id).join(",") === "enable,bit-1,bit-2,bit-3", "dynamic pin groups should use instance properties");
    assert(pinsForCatalogTypeId("passive.custom", {}, []).map((pin) => pin.id).join(",") === "pin-1,pin-2", "legacy unknown fallback should remain stable for editor callers");
  });

  await test("preserves dynamic block-library input names", () => {
    const catalog = [{
      typeId: "sl.dynamic", label: "Dynamic", category: "Test", pinCount: 0,
      blockSpec: {
        id: "dynamic", name: "Dynamic", sampleTime: { fixed: "continuous" }, params: [],
        inputs: [{ repeat: { param: "count", rule: "count" }, prefix: "u" }], outputs: [{ id: "y" }],
      },
    }] as unknown as WebviewComponentCatalogEntry[];
    const pins = pinsForCatalogTypeId("sl.dynamic", { count: 2 }, catalog);
    assert(pins.map((pin) => pin.id).join(",") === "u1,u2,y", "block port rules must match project properties");
  });

  process.exitCode = finish().failed ? 1 : 0;
})();
