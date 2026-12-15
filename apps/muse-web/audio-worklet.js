class MusePcmTapProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    this.workerPort = null;
    this.pool = [];
    this.hopSize = 256;
    this.buf = new Float32Array(this.hopSize * 2);
    this.offset = 0;

    this.port.onmessage = ev => {
      const msg = ev.data;
      if (msg && msg.type === 'attachWorkerPort' && msg.port) {
        this.workerPort = msg.port;
        this.workerPort.onmessage = wEv => {
          const recycled = wEv.data;
          if (recycled instanceof Float32Array && recycled.length === this.hopSize * 2 && this.pool.length < 16) {
            this.pool.push(recycled);
          }
        };
      } else if (msg && msg.type === 'reset') {
        this.offset = 0;
      }
    };
  }

  acquireBuffer() {
    return this.pool.length > 0 ? this.pool.pop() : new Float32Array(this.hopSize * 2);
  }

  process(inputs, outputs) {
    if (!this.workerPort) return true;
    const input = inputs[0];
    const output = outputs[0];
    const ch0 = input && input.length > 0 ? input[0] : null;
    const ch1 = input && input.length > 1 ? input[1] : ch0;
    const frames = ch0 ? ch0.length : 128;

    // Pass input through to output (attenuated by -120 dB silentSink) so mobile browsers never cull the worklet
    if (output && ch0) {
      if (output[0]) output[0].set(ch0);
      if (output[1] && ch1) output[1].set(ch1);
    }

    let readPos = 0;
    while (readPos < frames) {
      const take = Math.min(this.hopSize - this.offset, frames - readPos);
      const out = this.buf;
      const dstL = this.offset;
      const dstR = this.hopSize + this.offset;
      if (ch0 && ch1) {
        for (let i = 0; i < take; i++) {
          out[dstL + i] = ch0[readPos + i];
          out[dstR + i] = ch1[readPos + i];
        }
      } else {
        for (let i = 0; i < take; i++) {
          out[dstL + i] = 0;
          out[dstR + i] = 0;
        }
      }
      this.offset += take;
      readPos += take;

      if (this.offset >= this.hopSize) {
        const packet = this.buf;
        this.buf = this.acquireBuffer();
        this.offset = 0;
        this.workerPort.postMessage(packet, [packet.buffer]);
      }
    }
    return true;
  }
}

registerProcessor('muse-pcm-tap', MusePcmTapProcessor);
