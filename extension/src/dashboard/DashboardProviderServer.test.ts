import { DashboardCoreSession } from "./DashboardSimulationSession";
import { DashboardProviderServer } from "./DashboardProviderServer";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";

const { test, finish } = createTestRunner("Dashboard provider HTTP bridge");

(async () => {
  await test("authenticates a constrained parameter/state API on loopback and closes sessions", async () => {
    const calls: string[] = [];
    const fakeSession = {
      start: async () => { calls.push("start"); },
      close: async () => { calls.push("close"); },
      setProperty: async (componentId: string, property: string, value: unknown) => { calls.push(`set:${componentId}.${property}=${value}`); },
      getProperty: async (componentId: string, property: string) => `${componentId}.${property}`,
      getComponentState: async () => { const state = Buffer.alloc(8); state.writeDoubleLE(42.5); return state; },
      getComponentStates: async (componentIds: string[]) => {
        calls.push(`states:${componentIds.length}`);
        return new Map(componentIds.map((componentId) => { const state = Buffer.alloc(8); state.writeDoubleLE(42.5); return [componentId, state] as const; }));
      },
      pause: async () => { calls.push("pause"); },
      resume: async () => { calls.push("resume"); },
      reset: async () => { calls.push("reset"); },
      step: async () => { calls.push("step"); },
    } as unknown as DashboardCoreSession;
    const provider = new DashboardProviderServer({
      allowedOrigins: ["https://slideflow.example"],
      createSession: () => fakeSession,
    });
    try {
      const credential = await provider.createSession({
        components: [
          { id: "plant", typeId: "plant", properties: {}, pins: [] },
          { id: "probe", typeId: "meter.probe", properties: {}, pins: [] },
        ], wires: [],
      }, {
        parameters: { speed: { componentId: "plant", property: "speed", schema: { type: "number", minimum: 0, maximum: 100 } } },
        outputs: {
          level: { componentId: "plant", property: "level" },
          voltage: { componentId: "probe", typeId: "meter.probe", readoutFormat: { kind: "scalar" } },
        },
        capabilities: ["pause", "resume", "step"],
      });
      assert(new URL(credential.baseUrl).hostname === "127.0.0.1", "provider should bind only to IPv4 loopback");
      const headers = { Origin: "https://slideflow.example", Authorization: `Bearer ${credential.bearerToken}` };

      const noToken = await fetch(`${credential.baseUrl}/v1/sessions/${credential.sessionId}/state`, {
        headers: { Origin: headers.Origin },
      });
      assert(noToken.status === 401, "session state must require bearer authentication");
      const wrongOrigin = await fetch(`${credential.baseUrl}/v1/sessions/${credential.sessionId}/state`, {
        headers: { Origin: "https://attacker.example", Authorization: headers.Authorization },
      });
      assert(wrongOrigin.status === 403, "unlisted browser origins must be denied");

      const stateResponse = await fetch(`${credential.baseUrl}/v1/sessions/${credential.sessionId}/state`, { headers });
      const state = await stateResponse.json() as { state?: Record<string, unknown> };
      assert(stateResponse.status === 200 && state.state?.level === "plant.level" && state.state?.voltage === 42.5,
        `property and typed component-state outputs should decode only declared bindings (status ${stateResponse.status}, ${JSON.stringify(state)})`);
      assert(calls.includes("states:1"), "typed telemetry outputs should use one batched Core IPC request");

      const update = await fetch(`${credential.baseUrl}/v1/sessions/${credential.sessionId}/parameters/speed`, {
        method: "POST", headers: { ...headers, "Content-Type": "application/json" }, body: JSON.stringify({ value: 50 }),
      });
      assert(update.status === 204 && calls.includes("set:plant.speed=50"), "validated parameter should update its declared Core property");
      const invalid = await fetch(`${credential.baseUrl}/v1/sessions/${credential.sessionId}/parameters/speed`, {
        method: "POST", headers: { ...headers, "Content-Type": "application/json" }, body: JSON.stringify({ value: 500 }),
      });
      assert(invalid.status === 400, "out-of-range parameter values must be rejected");
      const deniedCommand = await fetch(`${credential.baseUrl}/v1/sessions/${credential.sessionId}/control`, {
        method: "POST", headers: { ...headers, "Content-Type": "application/json" }, body: JSON.stringify({ command: "reset" }),
      });
      assert(deniedCommand.status === 403, "undeclared runtime capabilities must be denied");
      const stepCommand = await fetch(`${credential.baseUrl}/v1/sessions/${credential.sessionId}/control`, {
        method: "POST", headers: { ...headers, "Content-Type": "application/json" }, body: JSON.stringify({ command: "step" }),
      });
      assert(stepCommand.status === 204 && calls.includes("step"), "declared step capability should execute exactly one Core step");
    } finally {
      await provider.close();
    }
    assert(calls.includes("close"), "provider shutdown must close registered Core sessions");
  });

  await test("rejects wildcard, opaque, and malformed origins at construction", () => {
    for (const origin of ["*", "null", "https://example.com/path", "javascript:alert(1)"]) {
      let rejected = false;
      try { new DashboardProviderServer({ allowedOrigins: [origin], createSession: () => { throw new Error("unused"); } }); } catch { rejected = true; }
      assert(rejected, `origin should be rejected: ${origin}`);
    }
  });

  process.exitCode = finish().failed ? 1 : 0;
})();
