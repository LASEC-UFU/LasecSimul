#!/usr/bin/env node
"use strict";

// O nome `<host>.local` do ESP32 simulado no Linux, de ponta a ponta: o responder da extensao recebe o
// nome como o QEMU o entrega e o resolvedor do sistema (nss-mdns + Avahi) tem de devolver 127.0.0.1.
// Precisa de avahi-daemon e libnss-mdns, que as distribuicoes de desktop ja trazem.
//
// Uso: npm --prefix extension run compile && node scripts/test-mdns-linux.js

const dgram = require("dgram");
const path = require("path");
const Module = require("module");
const { execFile } = require("child_process");

if (process.platform !== "linux") {
  console.log("[test-mdns-linux] so' se aplica ao Linux.");
  process.exit(0);
}

// Fora do VS Code: um substituto que aceita qualquer uso da API de interface.
const anything = new Proxy(function () {}, { get: (_t, key) => (key === Symbol.toPrimitive ? () => "" : anything), apply: () => anything, construct: () => anything });
const resolveFilename = Module._resolveFilename;
Module._resolveFilename = function (request, ...rest) { return request === "vscode" ? "vscode" : resolveFilename.call(this, request, ...rest); };
require.cache.vscode = { id: "vscode", filename: "vscode", loaded: true, exports: anything };

const { startMdnsResponder } = require(path.join(__dirname, "..", "extension", "out", "network", "mdnsResponder.js"));
const name = `esp32-teste-${process.pid}.local`;
const lookup = (host) => new Promise((resolve) => execFile("getent", ["ahostsv4", host], { timeout: 15000 }, (_error, stdout) => resolve(String(stdout).trim())));
const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

(async () => {
  const responder = startMdnsResponder({ loopbackOnly: true });
  if (!responder) throw new Error("o responder nao iniciou");
  await wait(500);
  const unknown = await lookup(`ninguem-${process.pid}.local`);
  if (unknown) throw new Error(`um nome desconhecido foi respondido: ${unknown}`);
  const feed = dgram.createSocket("udp4");
  await new Promise((resolve) => feed.send(name, responder.feedPort, "127.0.0.1", resolve));
  feed.close();
  await wait(300);
  const answer = await lookup(name);
  responder.dispose();
  if (!answer.startsWith("127.0.0.1")) throw new Error(`${name} nao resolveu para 127.0.0.1: "${answer}"`);
  console.log(`[test-mdns-linux] OK: ${name} -> 127.0.0.1 pelo resolvedor do sistema`);
  process.exit(0);
})().catch((error) => {
  console.error(`[test-mdns-linux] FALHA: ${error.message}`);
  process.exit(1);
});
