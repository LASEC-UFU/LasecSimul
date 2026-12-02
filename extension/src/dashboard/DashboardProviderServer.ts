import * as http from "http";
import { randomBytes, timingSafeEqual } from "crypto";
import type { AddressInfo } from "net";
import { DashboardCoreModel, DashboardCoreSession } from "./DashboardSimulationSession";

export type DashboardValueSchema =
  | { type: "number"; minimum?: number; maximum?: number }
  | { type: "string"; values?: string[]; maxLength?: number }
  | { type: "boolean" };

export interface DashboardParameterBinding {
  componentId: string;
  property: string;
  schema: DashboardValueSchema;
}

export interface DashboardOutputBinding {
  componentId: string;
  /** Simple Core property output, or a typed getComponentState decoder from the component catalog. */
  property?: string;
  typeId?: string;
  readoutFormat?: { kind: "scalar" } | { kind: "channelHistory" | "bitmaskHistory" | "vectorHistory"; channels: number };
}

export interface DashboardProviderPolicy {
  parameters: Readonly<Record<string, DashboardParameterBinding>>;
  outputs: Readonly<Record<string, DashboardOutputBinding>>;
  capabilities: readonly ("pause" | "resume" | "reset" | "step")[];
}

export interface DashboardProviderSessionFactory {
  (model: DashboardCoreModel): DashboardCoreSession;
}

export interface DashboardProviderOptions {
  /** Exact web origins supplied by the trusted native host; wildcard and opaque `null` are rejected. */
  allowedOrigins: readonly string[];
  /** Must resolve the installed Core executable and validated model dependencies for this host. */
  createSession: DashboardProviderSessionFactory;
  requestsPerMinute?: number;
  maxRequestBytes?: number;
}

export interface DashboardProviderCredential {
  sessionId: string;
  baseUrl: string;
  /** Returned once to the trusted host and never retrievable from this provider again. */
  bearerToken: string;
}

interface SessionRecord {
  session: DashboardCoreSession;
  policy: DashboardProviderPolicy;
  token: Buffer;
  requestTimes: number[];
}

/** Authenticated, loopback-only bridge. Dashboard source never chooses a model or arbitrary Core property. */
export class DashboardProviderServer {
  private readonly options: DashboardProviderOptions;
  private readonly sessions = new Map<string, SessionRecord>();
  private server?: http.Server;
  private baseUrl?: string;
  private closed = false;

  constructor(options: DashboardProviderOptions) {
    if (!options.allowedOrigins.length || options.allowedOrigins.some((origin) => !isWebOrigin(origin))) {
      throw new Error("Dashboard provider requires exact, non-opaque web origins.");
    }
    this.options = options;
  }

  async listen(): Promise<string> {
    if (this.closed) throw new Error("Dashboard provider is closed.");
    if (this.server && this.baseUrl) return this.baseUrl;
    const server = http.createServer((request, response) => { void this.handle(request, response); });
    server.requestTimeout = 10_000;
    server.headersTimeout = 12_000;
    server.maxHeadersCount = 32;
    await new Promise<void>((resolve, reject) => {
      server.once("error", reject);
      server.listen(0, "127.0.0.1", () => {
        server.removeListener("error", reject);
        resolve();
      });
    });
    const address = server.address() as AddressInfo;
    this.server = server;
    this.baseUrl = `http://127.0.0.1:${address.port}`;
    return this.baseUrl;
  }

  async createSession(model: DashboardCoreModel, policy: DashboardProviderPolicy): Promise<DashboardProviderCredential> {
    const baseUrl = await this.listen();
    this.validatePolicy(policy, model);
    const sessionId = randomBytes(16).toString("hex");
    const token = randomBytes(32);
    const session = this.options.createSession(model);
    const record: SessionRecord = { session, policy, token, requestTimes: [] };
    await session.start();
    this.sessions.set(sessionId, record);
    return { sessionId, baseUrl, bearerToken: token.toString("base64url") };
  }

  async closeSession(sessionId: string): Promise<void> {
    const record = this.sessions.get(sessionId);
    if (!record) return;
    this.sessions.delete(sessionId);
    record.token.fill(0);
    await record.session.close();
  }

  async close(): Promise<void> {
    if (this.closed) return;
    this.closed = true;
    await Promise.all([...this.sessions.keys()].map((id) => this.closeSession(id)));
    const server = this.server;
    this.server = undefined;
    this.baseUrl = undefined;
    if (server) await new Promise<void>((resolve) => server.close(() => resolve()));
  }

  private async handle(request: http.IncomingMessage, response: http.ServerResponse): Promise<void> {
    response.setHeader("Cache-Control", "no-store");
    response.setHeader("X-Content-Type-Options", "nosniff");
    response.setHeader("Referrer-Policy", "no-referrer");
    const origin = request.headers.origin;
    if (typeof origin !== "string" || !this.options.allowedOrigins.includes(origin)) {
      this.reply(response, 403, { error: "origin_denied" });
      return;
    }
    response.setHeader("Access-Control-Allow-Origin", origin);
    response.setHeader("Vary", "Origin");
    if (request.method === "OPTIONS") {
      response.setHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
      response.setHeader("Access-Control-Allow-Headers", "Authorization, Content-Type");
      response.setHeader("Access-Control-Max-Age", "60");
      response.writeHead(204).end();
      return;
    }
    if (request.method !== "GET" && request.method !== "POST") {
      this.reply(response, 405, { error: "method_not_allowed" });
      return;
    }
    const url = new URL(request.url ?? "/", "http://127.0.0.1");
    const match = /^\/v1\/sessions\/([a-f0-9]{32})(?:\/(state|parameters\/([A-Za-z][A-Za-z0-9_.-]{0,63})|control))?$/.exec(url.pathname);
    if (!match) { this.reply(response, 404, { error: "not_found" }); return; }
    const record = this.sessions.get(match[1]!);
    if (!record || !this.authorized(request, record.token)) {
      this.reply(response, 401, { error: "unauthorized" });
      return;
    }
    if (!this.consumeRate(record)) { this.reply(response, 429, { error: "rate_limited" }); return; }

    try {
      if (match[2] === "state" && request.method === "GET") {
        const state: Record<string, unknown> = {};
        const readouts = Object.entries(record.policy.outputs).filter(([, binding]) => binding.readoutFormat);
        const readoutStates = readouts.length
          ? await record.session.getComponentStates(readouts.map(([, binding]) => binding.componentId))
          : new Map<string, Buffer>();
        for (const [name, binding] of Object.entries(record.policy.outputs)) {
          state[name] = binding.readoutFormat
            ? decodeReadout(readoutStates.get(binding.componentId)!, binding.readoutFormat)
            : await record.session.getProperty(binding.componentId, binding.property!);
        }
        this.reply(response, 200, { state });
        return;
      }
      if (match[3] && request.method === "POST") {
        const binding = record.policy.parameters[match[3]];
        if (!binding) { this.reply(response, 403, { error: "parameter_denied" }); return; }
        const body = await this.readJson(request);
        if (!isRecord(body) || Object.keys(body).length !== 1 || !("value" in body) || !validValue(body.value, binding.schema)) {
          this.reply(response, 400, { error: "invalid_value" });
          return;
        }
        await record.session.setProperty(binding.componentId, binding.property, body.value);
        this.reply(response, 204);
        return;
      }
      if (match[2] === "control" && request.method === "POST") {
        const body = await this.readJson(request);
        const command = isRecord(body) && typeof body.command === "string" ? body.command : "";
        if (!record.policy.capabilities.includes(command as "pause" | "resume" | "reset" | "step")) {
          this.reply(response, 403, { error: "capability_denied" });
          return;
        }
        if (command === "pause") await record.session.pause();
        else if (command === "resume") await record.session.resume();
        else if (command === "reset") await record.session.reset();
        else if (command === "step") await record.session.step();
        this.reply(response, 204);
        return;
      }
      this.reply(response, 405, { error: "method_not_allowed" });
    } catch (error) {
      const status = error instanceof RangeError ? 413 : 400;
      this.reply(response, status, { error: status === 413 ? "request_too_large" : "request_failed" });
    }
  }

  private validatePolicy(policy: DashboardProviderPolicy, model: DashboardCoreModel): void {
    const ids = new Set(model.components.map((component) => component.id));
    for (const [name, binding] of Object.entries(policy.parameters)) {
      if (!isBindingName(name) || !ids.has(binding.componentId) || !isCoreProperty(binding.property) || !isSchema(binding.schema)) {
        throw new Error(`Invalid dashboard parameter binding: ${name}`);
      }
    }
    for (const [name, binding] of Object.entries(policy.outputs)) {
      const propertyOutput = typeof binding.property === "string" && isCoreProperty(binding.property) && !binding.readoutFormat;
      const format = binding.readoutFormat;
      const stateOutput = typeof binding.typeId === "string" && /^[A-Za-z0-9._-]{1,256}$/.test(binding.typeId) &&
        Boolean(format && (format.kind === "scalar" || ["channelHistory", "bitmaskHistory", "vectorHistory"].includes(format.kind) && Number.isInteger(format.channels) && format.channels >= 1 && format.channels <= 32));
      const modelComponent = model.components.find((component) => component.id === binding.componentId);
      if (!isBindingName(name) || !ids.has(binding.componentId) || propertyOutput === stateOutput ||
          stateOutput && modelComponent?.typeId !== binding.typeId) {
        throw new Error(`Invalid dashboard output binding: ${name}`);
      }
    }
    if (policy.capabilities.some((capability) => !["pause", "resume", "reset", "step"].includes(capability))) {
      throw new Error("Invalid dashboard simulation capability.");
    }
  }

  private authorized(request: http.IncomingMessage, expected: Buffer): boolean {
    const auth = request.headers.authorization;
    if (typeof auth !== "string" || !auth.startsWith("Bearer ")) return false;
    let actual: Buffer;
    try { actual = Buffer.from(auth.slice(7), "base64url"); } catch { return false; }
    return actual.length === expected.length && timingSafeEqual(actual, expected);
  }

  private consumeRate(record: SessionRecord): boolean {
    const now = Date.now();
    record.requestTimes = record.requestTimes.filter((time) => now - time < 60_000);
    const limit = this.options.requestsPerMinute ?? 120;
    if (record.requestTimes.length >= limit) return false;
    record.requestTimes.push(now);
    return true;
  }

  private async readJson(request: http.IncomingMessage): Promise<unknown> {
    if (!request.headers["content-type"]?.toLowerCase().startsWith("application/json")) throw new Error("json_required");
    const max = this.options.maxRequestBytes ?? 16_384;
    let size = 0;
    const chunks: Buffer[] = [];
    for await (const chunk of request) {
      const buffer = Buffer.isBuffer(chunk) ? chunk : Buffer.from(chunk);
      size += buffer.length;
      if (size > max) throw new RangeError("request_too_large");
      chunks.push(buffer);
    }
    return JSON.parse(Buffer.concat(chunks).toString("utf8"));
  }

  private reply(response: http.ServerResponse, status: number, payload?: unknown): void {
    if (status === 204) { response.writeHead(status).end(); return; }
    response.writeHead(status, { "Content-Type": "application/json; charset=utf-8" });
    response.end(JSON.stringify(payload ?? {}));
  }
}

function isWebOrigin(value: string): boolean {
  if (value === "*" || value === "null") return false;
  try {
    const url = new URL(value);
    return (url.protocol === "https:" || url.protocol === "http:") && url.origin === value && !url.username && !url.password;
  } catch { return false; }
}

function isBindingName(value: string): boolean { return /^[A-Za-z][A-Za-z0-9_.-]{0,63}$/.test(value); }
function isCoreProperty(value: string): boolean { return /^[A-Za-z_][A-Za-z0-9_]{0,127}$/.test(value); }
function isRecord(value: unknown): value is Record<string, unknown> { return typeof value === "object" && value !== null && !Array.isArray(value); }

function isSchema(value: DashboardValueSchema): boolean {
  if (!value || !["number", "string", "boolean"].includes(value.type)) return false;
  if (value.type === "number") return (value.minimum === undefined || Number.isFinite(value.minimum)) && (value.maximum === undefined || Number.isFinite(value.maximum)) &&
    (value.minimum === undefined || value.maximum === undefined || value.minimum <= value.maximum);
  if (value.type === "string") return (value.maxLength === undefined || Number.isInteger(value.maxLength) && value.maxLength >= 0 && value.maxLength <= 4096) &&
    (value.values === undefined || Array.isArray(value.values) && value.values.length <= 256 && value.values.every((item) => typeof item === "string" && item.length <= 4096));
  return true;
}

function validValue(value: unknown, schema: DashboardValueSchema): boolean {
  if (schema.type === "number") return typeof value === "number" && Number.isFinite(value) &&
    (schema.minimum === undefined || value >= schema.minimum) && (schema.maximum === undefined || value <= schema.maximum);
  if (schema.type === "boolean") return typeof value === "boolean";
  return typeof value === "string" && value.length <= (schema.maxLength ?? 4096) && (!schema.values || schema.values.includes(value));
}

function decodeReadout(state: Buffer, format: NonNullable<DashboardOutputBinding["readoutFormat"]>): number | number[] {
  if (format.kind === "scalar") {
    if (state.length < 8) throw new Error("Core component state is shorter than the declared scalar readout.");
    const value = state.readDoubleLE(0);
    if (!Number.isFinite(value)) throw new Error("Core component returned a non-finite scalar readout.");
    return value;
  }
  if (format.kind === "channelHistory") {
    if (state.length < format.channels * 8) throw new Error("Core component state is shorter than the declared channel readout.");
    const values = Array.from({ length: format.channels }, (_, i) => state.readDoubleLE(i * 8));
    if (values.some((value) => !Number.isFinite(value))) throw new Error("Core component returned a non-finite channel readout.");
    return values;
  }
  if (format.kind === "bitmaskHistory" || format.kind === "vectorHistory") {
    if (state.length < 4) throw new Error("Core component state is shorter than the declared digital readout.");
    return state.readUInt32LE(0);
  }
  throw new Error("Unsupported Core readout format.");
}
