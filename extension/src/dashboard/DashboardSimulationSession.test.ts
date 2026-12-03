import { DashboardCoreClientPort, DashboardCoreProcessPort, DashboardCoreSessionOptions, DashboardCoreSession } from "./DashboardSimulationSession";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";

const { test, finish } = createTestRunner("Dashboard Core isolated session");

(async () => {
  await test("builds an isolated Core graph and resolves subcircuit boundary pins", async () => {
    const calls: string[] = [];
    let processStarts = 0;
    let processKills = 0;
    const processPort: DashboardCoreProcessPort = {
      start: () => { processStarts++; },
      kill: () => { processKills++; },
      onExit: () => undefined,
      onError: () => undefined,
    };
    const client = {
      start: async () => { calls.push("handshake"); },
      stop: async () => { calls.push("shutdown"); },
      setSimulationConfig: async () => { calls.push("config"); },
      setModelWorkspace: async () => { calls.push("workspace"); return []; },
      registerAdhocSubcircuitDefinition: async (manifestPath: string) => { calls.push(`register:${manifestPath}`); },
      addComponent: async (typeId: string) => {
        calls.push(`add:${typeId}`);
        return typeId === "subcircuit.tank"
          ? { instanceId: "outer", exposedPins: { input: { instanceId: "inner-input", pinId: "p" } } }
          : { instanceId: "source" };
      },
      setSubcircuitChildProperty: async (_id: string, localId: string, name: string, value: unknown) => { calls.push(`child:${localId}.${name}=${String(value)}`); },
      connectWire: async (a: string, ap: string, b: string, bp: string) => {
        calls.push(`wire:${a}.${ap}->${b}.${bp}`);
      },
      run: async () => { calls.push("run"); },
      pause: async () => { calls.push("pause"); },
      resume: async () => { calls.push("resume"); },
      stopSimulation: async () => { calls.push("stop-simulation"); },
      setProperty: async (id: string, name: string, value: unknown) => ({ id, name, value }),
      getProperty: async () => 42,
      getComponentState: async () => Buffer.from([1, 2]),
      getComponentStates: async (items: Array<{ key: string }>) => Object.fromEntries(items.map(({ key }) => [key, Buffer.from([1, 2])])),
    } as unknown as DashboardCoreClientPort;
    const options: DashboardCoreSessionOptions = {
      executablePath: "lasecsimul-core",
      model: {
        subcircuits: [
          { typeId: "subsystem.plant", name: "Plant", components: [{ id: "nested", typeId: "subsystem.inner", properties: {} }] },
          { typeId: "subsystem.inner", name: "Inner", components: [] },
        ],
        components: [
          { id: "tank", typeId: "subcircuit.tank", properties: {}, childPropertyOverrides: [{ innerComponentId: "sensor", name: "range", value: 100 }], pins: [{ id: "in", x: 0, y: 0 }] },
          { id: "source", typeId: "sources.step", properties: {}, pins: [{ id: "out", x: 0, y: 0 }] },
        ],
        wires: [{ from: { componentId: "source", pinId: "out" }, to: { componentId: "tank", pinId: "input" } }],
      },
      prepareDependencies: async () => { calls.push("dependencies"); },
      createProcess: () => processPort,
      createClient: () => client,
    };
    const session = new DashboardCoreSession(options);
    await session.start();
    assert(session.started, "session should be running");
    const innerRegistration = calls.findIndex((call) => call.startsWith("register:") && call.includes("subcircuit-"));
    const firstComponent = calls.findIndex((call) => call.startsWith("add:"));
    assert(innerRegistration >= 0 && innerRegistration < firstComponent, "embedded definitions must be registered before Core components are created");
    assert(calls.includes("wire:source.out->inner-input.p"), "boundary endpoint should resolve to its real Core pin");
    assert(calls.includes("child:sensor.range=100"), "instance-level child property overrides must be applied to Core");
    assert(calls.at(-1) === "run", "the isolated simulation starts after model construction");
    const states = await session.getComponentStates(["source", "tank"]);
    assert(states.get("source")?.equals(Buffer.from([1, 2])) === true && states.get("tank")?.equals(Buffer.from([1, 2])) === true, "batched readouts should map back to dashboard component IDs");
    await session.pause();
    await session.resume();
    await session.reset();
    assert(processStarts === 2, "reset should create a new Core process");
    await session.close();
    assert(processKills === 2, "reset and close should terminate both Core processes");
    assert(!session.started, "closed session must not be live");
  });

  await test("rejects unresolved wire references before starting Core", async () => {
    let started = false;
    let threw = false;
    try {
      new DashboardCoreSession({
        executablePath: "lasecsimul-core",
        model: {
          components: [],
          wires: [{ from: { componentId: "missing", pinId: "p" }, to: { componentId: "missing", pinId: "q" } }],
        },
        createProcess: () => ({
          start: () => { started = true; },
          kill: () => undefined,
          onExit: () => undefined,
          onError: () => undefined,
        }),
      });
    } catch { threw = true; }
    assert(threw, "invalid model should fail validation");
    assert(!started, "invalid model must not launch Core");
  });

  process.exitCode = finish().failed ? 1 : 0;
})();
