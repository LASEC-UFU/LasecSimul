"use strict";
// SPDX-License-Identifier: GPL-3.0-or-later
const crypto = require("crypto");
const fs = require("fs");
const path = require("path");

// This binds the notification implementation, not the whole toolchain/license closure.
const SOURCES = Object.freeze([
  "core/include/lasecsimul/fpga_arena_abi.h",
  "core/src/fpga/FpgaComponent.cpp", "core/src/fpga/FpgaController.hpp",
  "core/src/fpga/GhdlArenaBridge.cpp", "core/src/fpga/GhdlArenaBridge.hpp",
  "core/src/fpga/GhdlBackend.cpp", "core/src/fpga/GhdlBackend.hpp",
  "core/src/fpga/RtlBackend.hpp", "fpga/ghdl-vpi/lasecsimul_vpi.c",
]);
const hash = bytes => crypto.createHash("sha256").update(bytes).digest("hex");
const fileHash = file => hash(fs.readFileSync(file));
const receiptPath = binary => `${binary}.fpga-pair.json`;

function sourceState(root) {
  const files = Object.fromEntries(SOURCES.map(name => [name, fileHash(path.join(root, name))]));
  return { files, fingerprint: hash(JSON.stringify(files)) };
}

function writeReceipt(root, component, binary, expected = sourceState(root)) {
  if (!["core", "vpi"].includes(component)) throw new Error("componente de build FPGA inválido");
  const current = sourceState(root);
  if (current.fingerprint !== expected.fingerprint) throw new Error("fontes FPGA mudaram durante o build; recompile o par Core/VPI");
  const receipt = { version: 1, component, artifact: path.basename(binary), artifactSha256: fileHash(binary),
    sourceFingerprint: current.fingerprint, sourceFiles: current.files };
  const output = receiptPath(binary), temporary = `${output}.${process.pid}.tmp`;
  fs.writeFileSync(temporary, JSON.stringify(receipt, null, 2) + "\n", { flag: "wx" });
  fs.renameSync(temporary, output);
  return receipt;
}

function verifyReceipt(root, component, binary) {
  const file = receiptPath(binary);
  if (!fs.existsSync(file)) throw new Error(`recibo FPGA ausente: ${file}; recompile Core e VPI`);
  const receipt = JSON.parse(fs.readFileSync(file, "utf8"));
  if (receipt.version !== 1 || receipt.component !== component || receipt.artifact !== path.basename(binary))
    throw new Error(`recibo FPGA incompatível: ${file}`);
  if (receipt.artifactSha256 !== fileHash(binary)) throw new Error(`binário FPGA difere do recibo: ${binary}`);
  const current = sourceState(root);
  if (receipt.sourceFingerprint !== current.fingerprint || JSON.stringify(receipt.sourceFiles) !== JSON.stringify(current.files))
    throw new Error(`recibo FPGA usa fontes anteriores: ${file}; recompile Core e VPI`);
  return receipt;
}

function verifyPair(root, core, vpi) {
  const coreReceipt = verifyReceipt(root, "core", core), vpiReceipt = verifyReceipt(root, "vpi", vpi);
  if (coreReceipt.sourceFingerprint !== vpiReceipt.sourceFingerprint) throw new Error("Core e VPI pertencem a builds FPGA diferentes");
  return { core: coreReceipt, vpi: vpiReceipt };
}

module.exports = { SOURCES, sourceState, writeReceipt, verifyReceipt, verifyPair, receiptPath, fileHash };
