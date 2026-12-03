import { assert, createTestRunner } from "../ipc/testSupport/MockCoreServer";
import { dispatchSubcircuitMessage } from "./subcircuitMessageRouter";

(async () => {
  const { test, finish } = createTestRunner("subcircuitMessageRouter");
  const calls: Array<[string, ...unknown[]]> = [];
  const handlers = {
    createFromSelection: (ids: string[]) => { calls.push(["create", ids]); },
    openForEditing: (sourceId: string, mode?: "circuit" | "symbol") => { calls.push(["open", sourceId, mode]); },
    openInstanceFaceplate: (id: string) => { calls.push(["instanceFaceplate", id]); },
    openDefinitionFaceplate: (typeId: string) => { calls.push(["definitionFaceplate", typeId]); },
    insertInstance: (typeId: string) => { calls.push(["insert", typeId]); },
    duplicateDefinition: (id: string) => { calls.push(["duplicate", id]); },
    renameDefinition: (typeId: string) => { calls.push(["rename", typeId]); },
    exportDefinition: (typeId: string) => { calls.push(["export", typeId]); },
    embedExternalSystem: (id: string) => { calls.push(["embed", id]); },
    addExternalToPalette: (id: string) => { calls.push(["addExternal", id]); },
    closeEditor: () => { calls.push(["close"]); },
  };
  const dispatch = (message: Parameters<typeof dispatchSubcircuitMessage>[0]) =>
    dispatchSubcircuitMessage(message, handlers);

  await test("routes every subcircuit command to its domain handler", () => {
    const cases: Array<[Parameters<typeof dispatchSubcircuitMessage>[0], string]> = [
      [{ version: 1, type: "requestCreateSubcircuitFromSelection", componentIds: ["a", "b"] }, "create"],
      [{ version: 1, type: "requestOpenSubcircuit", sourceId: "source" }, "open"],
      [{ version: 1, type: "requestOpenSubsystemPanel", sourceId: "source" }, "open"],
      [{ version: 1, type: "requestOpenInstanceFaceplate", componentId: "c" }, "instanceFaceplate"],
      [{ version: 1, type: "requestOpenDefinitionFaceplate", typeId: "d" }, "definitionFaceplate"],
      [{ version: 1, type: "requestInsertSubsystemInstance", typeId: "i" }, "insert"],
      [{ version: 1, type: "requestDuplicateSubsystem", componentId: "d" }, "duplicate"],
      [{ version: 1, type: "requestRenameSubsystem", typeId: "r" }, "rename"],
      [{ version: 1, type: "requestExportSubsystem", typeId: "e" }, "export"],
      [{ version: 1, type: "requestEmbedExternalSystem", componentId: "x" }, "embed"],
      [{ version: 1, type: "requestAddExternalToPalette", componentId: "x" }, "addExternal"],
      [{ version: 1, type: "requestCloseSubcircuitEditor" }, "close"],
    ];
    for (const [message, expected] of cases) {
      const before = calls.length;
      assert(dispatch(message), `${message.type} was not handled`);
      const call = calls[before];
      assert(calls.length === before + 1 && call?.[0] === expected,
        `${message.type} routed to the wrong handler`);
    }
  });

  await test("passes symbol mode explicitly and leaves unrelated messages to the main dispatcher", () => {
    calls.length = 0;
    assert(dispatch({ version: 1, type: "requestOpenSubsystemPanel", sourceId: "library:abc" }), "symbol-panel request was not handled");
    const openCall = calls[0];
    assert(openCall?.[0] === "open" && openCall[1] === "library:abc" && openCall[2] === "symbol",
      "symbol-panel request did not select symbol mode");
    assert(!dispatch({ version: 1, type: "requestRunSimulation" }), "simulation request should remain with the main dispatcher");
  });

  finish();
})();
