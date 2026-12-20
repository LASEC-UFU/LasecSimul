import { RollingRateSampler } from "./rollingRateSampler";

// Half-integer factors are represented exactly; host pacing never changes Hz.
export const SIMULATION_SPEEDS = [1, 1.5, 2, 2.5, 3, 0] as const;

export function formatSpeed(rate: number): string {
  return `${rate.toFixed(2).replace(".", ",")}×`;
}

export function requestedSpeedLabel(rate: number): string {
  return rate === 0 ? "Livre" : formatSpeed(rate);
}

export class SimulationSpeedModel {
  private circuit = new RollingRateSampler(1000, false);
  private mcu = new RollingRateSampler(1000, false);
  private lastWallMs: number | undefined;
  private lastCircuitNs: number | undefined;
  private lastMcuNs: number | undefined;
  circuitRate: number | undefined;
  mcuRate: number | undefined;

  reset(): void {
    this.circuit.reset(); this.mcu.reset();
    this.lastWallMs = this.lastCircuitNs = undefined;
    this.lastMcuNs = undefined;
    this.circuitRate = this.mcuRate = undefined;
  }

  sample(wallMs: number, circuitNs: number, mcuNs?: number): void {
    if (!Number.isFinite(wallMs) || !Number.isFinite(circuitNs) || circuitNs < 0) {
      this.reset(); return;
    }
    if ((this.lastWallMs !== undefined && wallMs <= this.lastWallMs) ||
        (this.lastCircuitNs !== undefined && circuitNs < this.lastCircuitNs)) this.reset();
    this.lastWallMs = wallMs; this.lastCircuitNs = circuitNs;
    const circuit = this.circuit.sample(wallMs, circuitNs);
    if (circuit.report) this.circuitRate = circuit.rate;
    const validMcuNs = mcuNs !== undefined && Number.isFinite(mcuNs) && mcuNs >= 0 ? mcuNs : undefined;
    if (validMcuNs === undefined || (this.lastMcuNs !== undefined && validMcuNs < this.lastMcuNs)) {
      this.mcu.reset();
      this.mcuRate = undefined;
    }
    this.lastMcuNs = validMcuNs;
    const mcu = this.mcu.sample(wallMs, validMcuNs);
    if (mcu.report) this.mcuRate = mcu.rate !== undefined && mcu.rate >= 0 ? mcu.rate : undefined;
  }
}
