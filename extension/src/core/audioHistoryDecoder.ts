// SPDX-License-Identifier: GPL-3.0-or-later
import type { InstrumentHistoryChunk } from "../ipc/CoreClient";
import type { AudioHistoryPage } from "../ui/webview/electrical/AudioCaptureBuffer";

/** Keep uint64 timestamps exact across the JSON/Webview boundary. */
export function decodeAudioHistory(chunk: InstrumentHistoryChunk): AudioHistoryPage {
  const rate = chunk.sampleRateHz, bytes = chunk.state;
  if (chunk.kind !== "channelHistory" || chunk.channels !== 1 || !Number.isInteger(rate) ||
      rate! < 1 || rate! > 192000 || bytes.length < 12)
    throw new Error("Histórico de áudio incompatível");
  const count = bytes.readUInt32LE(8);
  if (count !== chunk.toSeq - chunk.fromSeq || bytes.length !== 12 + 16 * count)
    throw new Error("Página de áudio truncada");
  const timestampsNs: string[] = [], values: number[] = [];
  for (let i = 0; i < count; ++i) {
    const at = bytes.readBigUInt64LE(12 + i * 16), value = bytes.readDoubleLE(20 + i * 16);
    if (at === 0xffffffffffffffffn || !Number.isFinite(value)) throw new Error("Amostra de áudio inválida");
    timestampsNs.push(at.toString());values.push(value);
  }
  return { sampleRateHz: rate!, timestampsNs, values };
}
