// SPDX-License-Identifier: GPL-3.0-or-later
import {AudioCaptureBuffer} from '../ui/webview/electrical/AudioCaptureBuffer';
import type {ElectricalHistoryBatch} from '../ui/webview/electrical/historyProtocol';
import type {LivePcmBatch} from '../ui/webview/electrical/liveAudioProtocol';
/** Validate exact raw time once in the host; send compact preview values without
 * serializing a decimal uint64 string for every sample into the Webview. */
export class LiveAudioEncoder {
  private validator=new AudioCaptureBuffer(4096);
  constructor(captureId:string){this.validator.bind(captureId);}
  encode(batch:ElectricalHistoryBatch):LivePcmBatch{
    this.validator.ingest(batch);const page=batch.payload.audio!;
    const values=new ArrayBuffer(page.values.length*8),view=new DataView(values);
    for(let i=0;i<page.values.length;++i)view.setFloat64(i*8,page.values[i]!,true);
    this.validator.discard();
    return {type:'audioLiveBatch',captureId:batch.captureId,batchId:batch.batchId,generation:batch.generation,fromSeq:batch.fromSeq,toSeq:batch.toSeq,reset:batch.reset,
      sampleRateHz:page.sampleRateHz,firstNs:page.timestampsNs[0],lastNs:page.timestampsNs.at(-1),format:'float64-le',values};
  }
}
