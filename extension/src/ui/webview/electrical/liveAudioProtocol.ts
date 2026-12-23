// SPDX-License-Identifier: GPL-3.0-or-later
export interface LiveAudioControl {status:'running'|'paused'|'stopped';rate:number}
export interface LivePcmBatch {
  type:'audioLiveBatch';captureId:string;batchId:number;generation:number;fromSeq:number;toSeq:number;reset:boolean;
  sampleRateHz:number;firstNs?:string;lastNs?:string;format:'float64-le';values:ArrayBuffer;
}
