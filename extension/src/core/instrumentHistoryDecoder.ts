import type { InstrumentHistoryPayload } from "../ui/webview/messages";
import type { WebviewComponentCatalogEntry } from "../ui/webview/model";

export function decodeInstrumentHistory(typeId: string, state: Buffer, readoutFormat?: WebviewComponentCatalogEntry["readoutFormat"]): InstrumentHistoryPayload["oscope"] | InstrumentHistoryPayload["logic"] | undefined {
  if (readoutFormat?.kind === "channelHistory") {
    const headerBytes = readoutFormat.channels * 8;
    if (state.length < headerBytes + 4) return undefined;
    const sampleCount = state.readUInt32LE(headerBytes);
    if (readoutFormat.channels < 1 || readoutFormat.channels > 32 ||
        headerBytes + 4 + sampleCount * readoutFormat.channels * 16 > state.length) return undefined;
    const channels: Array<{ timestampsNs: number[]; values: number[] }> = [];
    let offset = headerBytes + 4;
    for (let channel = 0; channel < readoutFormat.channels; channel++) {
      const timestampsNs: number[] = [];
      const values: number[] = [];
      for (let i = 0; i < sampleCount; i++) {
        timestampsNs.push(Number(state.readBigUInt64LE(offset)));
        values.push(state.readDoubleLE(offset + 8));
        offset += 16;
      }
      channels.push({ timestampsNs, values });
    }
    return { channels };
  }
  if (readoutFormat?.kind === "bitmaskHistory") {
    if (state.length < 8) return undefined;
    const sampleCount = state.readUInt32LE(4);
    if (8 + sampleCount * 12 > state.length) return undefined;
    const timestampsNs: number[] = [];
    const masks: number[] = [];
    let offset = 8;
    for (let i = 0; i < sampleCount; i++) {
      timestampsNs.push(Number(state.readBigUInt64LE(offset)));
      masks.push(state.readUInt32LE(offset + 8));
      offset += 12;
    }
    return legacyMasksToVectorHistory(timestampsNs, masks, readoutFormat.channels);
  }
  if (readoutFormat?.kind === "vectorHistory" || (typeId === "meters.logic_analyzer" && state.length >= 12 && state.readUInt32LE(4) === 0x3256414c)) {
    // LA V2: latest legacy mask, magic/version/count, descritores variáveis e amostras uint64.
    // Todos os acessos são precedidos por bounds checks: estado vindo de plugin/Core incompatível
    // falha fechado em vez de deslocar offsets e fabricar canais.
    const magic = 0x3256414c;
    if (state.length < 12 || state.readUInt32LE(4) !== magic || state.readUInt16LE(8) !== 2) return undefined;
    const channelCount = state.readUInt16LE(10);
    if (channelCount > 32) return undefined;
    let offset = 12;
    const channels: NonNullable<InstrumentHistoryPayload["logic"]>["channels"] = [];
    const readU16 = (): number | undefined => {
      if (offset + 2 > state.length) return undefined;
      const value = state.readUInt16LE(offset); offset += 2; return value;
    };
    for (let channel = 0; channel < channelCount; channel++) {
      const idLength = readU16();
      const labelLength = readU16();
      const sourceLength = readU16();
      const width = readU16();
      const msb = readU16();
      const lsb = readU16();
      if ([idLength, labelLength, sourceLength, width, msb, lsb].some((v) => v === undefined) || offset + 2 > state.length) return undefined;
      const kindByte = state.readUInt8(offset); offset += 2; // kind + reserved
      const textBytes = idLength! + labelLength! + sourceLength!;
      if (offset + textBytes > state.length || width! < 1 || width! > 64) return undefined;
      const channelId = state.toString("utf8", offset, offset + idLength!); offset += idLength!;
      const label = state.toString("utf8", offset, offset + labelLength!); offset += labelLength!;
      const source = state.toString("utf8", offset, offset + sourceLength!); offset += sourceLength!;
      channels.push({
        channelId, label, source, width: width!, msb: msb!, lsb: lsb!,
        kind: kindByte === 0 ? "analog" : kindByte === 1 ? "digital" : "unsigned",
      });
    }
    if (offset + 4 > state.length) return undefined;
    const sampleCount = state.readUInt32LE(offset); offset += 4;
    const packedWidths = channels.map((channel) => Math.max(1, Math.ceil(channel.width / 8)));
    const bytesPerSample = 8 + packedWidths.reduce((sum, width) => sum + width, 0);
    if (sampleCount > 1_000_000 || offset + sampleCount * bytesPerSample > state.length) return undefined;
    const timestampsNs: number[] = [];
    const values: string[][] = [];
    for (let sample = 0; sample < sampleCount; sample++) {
      timestampsNs.push(Number(state.readBigUInt64LE(offset))); offset += 8;
      const row: string[] = [];
      for (let channel = 0; channel < channelCount; channel++) {
        let value = 0n;
        for (let byte = 0; byte < packedWidths[channel]!; byte++) value |= BigInt(state.readUInt8(offset++)) << BigInt(byte * 8);
        row.push(value.toString(10));
      }
      values.push(row);
    }
    return { formatVersion: 2, channels, timestampsNs, values };
  }
  // Fallback legado -- typeId sem readoutFormat no catálogo ainda.
  if (typeId === "meters.oscope") {
    if (state.length < 36) return undefined;
    const sampleCount = state.readUInt32LE(32);
    if (36 + sampleCount * 4 * 16 > state.length) return undefined;
    const channels: Array<{ timestampsNs: number[]; values: number[] }> = [];
    let offset = 36;
    for (let channel = 0; channel < 4; channel++) {
      const timestampsNs: number[] = [];
      const values: number[] = [];
      for (let i = 0; i < sampleCount; i++) {
        timestampsNs.push(Number(state.readBigUInt64LE(offset)));
        values.push(state.readDoubleLE(offset + 8));
        offset += 16;
      }
      channels.push({ timestampsNs, values });
    }
    return { channels };
  }
  if (typeId === "meters.logic_analyzer") {
    if (state.length < 8) return undefined;
    const sampleCount = state.readUInt32LE(4);
    if (8 + sampleCount * 12 > state.length) return undefined;
    const timestampsNs: number[] = [];
    const masks: number[] = [];
    let offset = 8;
    for (let i = 0; i < sampleCount; i++) {
      timestampsNs.push(Number(state.readBigUInt64LE(offset)));
      masks.push(state.readUInt32LE(offset + 8));
      offset += 12;
    }
    return legacyMasksToVectorHistory(timestampsNs, masks, 8);
  }
  return undefined;
}

export function legacyMasksToVectorHistory(timestampsNs: number[], masks: number[], width = 8): NonNullable<InstrumentHistoryPayload["logic"]> {
  const safeWidth = Math.max(1, Math.min(32, Math.trunc(width)));
  return {
    formatVersion: 2,
    channels: Array.from({ length: safeWidth }, (_, index) => ({
      channelId: `D${index}`,
      label: `D${index}`,
      source: `@self.${index + 1}`,
      kind: "digital" as const,
      width: 1,
      msb: 0,
      lsb: 0,
    })),
    timestampsNs: [...timestampsNs],
    values: masks.map((mask) => Array.from({ length: safeWidth }, (_, bit) => String((mask >>> bit) & 1))),
  };
}
