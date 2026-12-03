import { defaultFunctionsActivity, defaultTankActivity } from "../ui/webview/lab/activity";
import { createTestRunner, assert } from "../ipc/testSupport/MockCoreServer";
import { buildCalculusLabDashboardRuntime } from "./CalculusLabDashboardRuntime";

const { test, finish } = createTestRunner("Calculus Lab PowerPoint runtime");

(async () => {
  await test("reuses the Lab bundle for a read-only offline function activity", () => {
    const runtime = buildCalculusLabDashboardRuntime(process.cwd(), [defaultFunctionsActivity()]);
    const js = runtime.runtimeJs.toString("utf8");
    assert(js.includes("__labRequire('ui/main')"), "runtime should load the existing Lab UI module");
    assert(js.includes("labInit") && js.includes("student"), "runtime initializes the existing student-mode Lab protocol");
    assert(runtime.assets.some((asset) => asset.path === "runtime/lab-embed.js"), "compiled Lab view bundle should be a declared local package asset");
    assert(runtime.runtimeCss.length > 0, "Lab styles should ship inside the package");
  });

  await test("declares the Core process channels and parameter allowlist for a tank activity", () => {
    const activity = { ...defaultTankActivity(), plantComponentId: "plant-1" };
    const runtime = buildCalculusLabDashboardRuntime(process.cwd(), [activity]);
    const binding = runtime.processBindings[0];
    if (!binding) throw new Error("the tank process binding must be packaged");
    assert(binding.componentId === "plant-1" && binding.kind === "tank", "the process binding must point to the selected project plant");
    assert(binding.series.some((channel) => channel.id === "V" && channel.localId === "acc"), "the Core series channel mapping must be packaged");
    assert(binding.parameters.some((parameter) => parameter.id === "qIn" && parameter.policy === "live"), "the validated live parameter allowlist must be packaged");
    assert(runtime.runtimeJs.toString("utf8").includes("labSeries"), "the runtime must forward Core series to the official Lab view");
  });

  process.exitCode = finish().failed ? 1 : 0;
})();
