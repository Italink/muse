(() => {
  'use strict';

  function u32(v) {
    return [(v >>> 24) & 0xff, (v >>> 16) & 0xff, (v >>> 8) & 0xff, v & 0xff];
  }

  function u16(v) {
    return [(v >>> 8) & 0xff, v & 0xff];
  }

  function strBytes(s) {
    const out = new Uint8Array(s.length);
    for (let i = 0; i < s.length; i++) out[i] = s.charCodeAt(i);
    return out;
  }

  function concat(...parts) {
    let total = 0;
    for (const p of parts) total += p.length;
    const out = new Uint8Array(total);
    let offset = 0;
    for (const p of parts) {
      out.set(p, offset);
      offset += p.length;
    }
    return out;
  }

  function box(type, ...payloads) {
    const body = concat(...payloads);
    const header = new Uint8Array(8);
    const size = body.length + 8;
    header.set(u32(size), 0);
    header.set(strBytes(type), 4);
    return concat(header, body);
  }

  function fullBox(type, version, flags, ...payloads) {
    const vf = new Uint8Array([version & 0xff, (flags >>> 16) & 0xff, (flags >>> 8) & 0xff, flags & 0xff]);
    return box(type, vf, ...payloads);
  }

  function descriptor(tag, payload) {
    const len = payload.length;
    const header = new Uint8Array([tag, 0x80, 0x80, 0x80, len & 0x7f]);
    if (len >= 128) {
      header[1] = 0x80 | ((len >>> 21) & 0x7f);
      header[2] = 0x80 | ((len >>> 14) & 0x7f);
      header[3] = 0x80 | ((len >>> 7) & 0x7f);
      header[4] = len & 0x7f;
    }
    return concat(header, payload);
  }

  function audioSpecificConfig(sampleRate, channels) {
    const rates = [96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350];
    let idx = rates.indexOf(sampleRate);
    if (idx < 0) idx = 3; // 48000 fallback
    const objType = 2; // AAC-LC
    const b0 = ((objType << 3) | (idx >>> 1)) & 0xff;
    const b1 = (((idx & 1) << 7) | ((channels & 0x0f) << 3)) & 0xff;
    return new Uint8Array([b0, b1]);
  }

  function annexBToAvcc(data) {
    // Convert Annex-B start codes to 4-byte length-prefixed NALUs and extract SPS/PPS if present
    const nals = [];
    let i = 0;
    const len = data.length;
    const isStart = idx =>
      (idx + 3 < len && data[idx] === 0 && data[idx + 1] === 0 && data[idx + 2] === 0 && data[idx + 3] === 1) ||
      (idx + 2 < len && data[idx] === 0 && data[idx + 1] === 0 && data[idx + 2] === 1);
    if (!isStart(0)) return {avccData: data, sps: null, pps: null};

    while (i < len) {
      let scLen = 0;
      if (i + 3 < len && data[i] === 0 && data[i + 1] === 0 && data[i + 2] === 0 && data[i + 3] === 1) scLen = 4;
      else if (i + 2 < len && data[i] === 0 && data[i + 1] === 0 && data[i + 2] === 1) scLen = 3;
      if (!scLen) { i++; continue; }
      const start = i + scLen;
      let next = start;
      while (next < len && !isStart(next)) next++;
      if (next > start) nals.push(data.subarray(start, next));
      i = next;
    }

    let sps = null;
    let pps = null;
    const parts = [];
    for (const nal of nals) {
      const nalType = nal[0] & 0x1f;
      if (nalType === 7) sps = nal;
      else if (nalType === 8) pps = nal;
      parts.push(new Uint8Array(u32(nal.length)), nal);
    }
    return {avccData: concat(...parts), sps, pps};
  }

  function buildAvcC(sps, pps) {
    const profile = sps.length > 1 ? sps[1] : 0x64;
    const compat = sps.length > 2 ? sps[2] : 0x00;
    const level = sps.length > 3 ? sps[3] : 0x28;
    return concat(
      new Uint8Array([1, profile, compat, level, 0xff, 0xe1]),
      new Uint8Array(u16(sps.length)),
      sps,
      new Uint8Array([1]),
      new Uint8Array(u16(pps.length)),
      pps
    );
  }

  class Mp4Muxer {
    constructor({width, height, fps, sampleRate = 48000, channels = 2}) {
      this.width = width;
      this.height = height;
      this.fps = fps;
      this.videoTimescale = 90000;
      this.audioTimescale = sampleRate;
      this.channels = channels;
      this.videoDescription = null;
      this.audioDescription = null;
      this.videoSamples = [];
      this.audioSamples = [];
      this.mdatChunks = [];
      this.mdatSize = 0;
    }

    addVideoChunk(chunk, meta) {
      const raw = new Uint8Array(chunk.byteLength);
      chunk.copyTo(raw);
      if (meta?.decoderConfig?.description && !this.videoDescription) {
        const desc = meta.decoderConfig.description;
        this.videoDescription = new Uint8Array(desc instanceof ArrayBuffer ? desc : desc.buffer.slice(desc.byteOffset, desc.byteOffset + desc.byteLength));
      }
      let payload = raw;
      if (!this.videoDescription) {
        const converted = annexBToAvcc(raw);
        payload = converted.avccData;
        if (converted.sps && converted.pps) {
          this.videoDescription = buildAvcC(converted.sps, converted.pps);
        }
      }
      const offset = this.mdatSize;
      this.mdatChunks.push(payload);
      this.mdatSize += payload.length;
      const durationTicks = Math.max(1, Math.round(((chunk.duration || (1e6 / this.fps)) / 1e6) * this.videoTimescale));
      this.videoSamples.push({
        offset,
        size: payload.length,
        duration: durationTicks,
        isKey: chunk.type === 'key'
      });
    }

    addAudioChunk(chunk, meta) {
      const raw = new Uint8Array(chunk.byteLength);
      chunk.copyTo(raw);
      if (meta?.decoderConfig?.description && !this.audioDescription) {
        const desc = meta.decoderConfig.description;
        this.audioDescription = new Uint8Array(desc instanceof ArrayBuffer ? desc : desc.buffer.slice(desc.byteOffset, desc.byteOffset + desc.byteLength));
      }
      const offset = this.mdatSize;
      this.mdatChunks.push(raw);
      this.mdatSize += raw.length;
      const durationTicks = Math.max(1, Math.round(((chunk.duration || (1024e6 / this.audioTimescale)) / 1e6) * this.audioTimescale));
      this.audioSamples.push({
        offset,
        size: raw.length,
        duration: durationTicks
      });
    }

    buildStts(samples) {
      const runs = [];
      for (const s of samples) {
        const last = runs[runs.length - 1];
        if (last && last.dur === s.duration) last.count++;
        else runs.push({count: 1, dur: s.duration});
      }
      const parts = [new Uint8Array(u32(runs.length))];
      for (const r of runs) parts.push(new Uint8Array(u32(r.count)), new Uint8Array(u32(r.dur)));
      return fullBox('stts', 0, 0, ...parts);
    }

    buildStsz(samples) {
      const parts = [new Uint8Array(u32(0)), new Uint8Array(u32(samples.length))];
      for (const s of samples) parts.push(new Uint8Array(u32(s.size)));
      return fullBox('stsz', 0, 0, ...parts);
    }

    buildStsc() {
      // One sample per chunk keeps offset calculation exact and trivial
      return fullBox('stsc', 0, 0, new Uint8Array(u32(1)), new Uint8Array(u32(1)), new Uint8Array(u32(1)), new Uint8Array(u32(1)));
    }

    buildStco(samples, mdatDataStart) {
      const parts = [new Uint8Array(u32(samples.length))];
      for (const s of samples) parts.push(new Uint8Array(u32(mdatDataStart + s.offset)));
      return fullBox('stco', 0, 0, ...parts);
    }

    buildStss(samples) {
      const keys = [];
      for (let i = 0; i < samples.length; i++) {
        if (samples[i].isKey) keys.push(i + 1);
      }
      const parts = [new Uint8Array(u32(keys.length))];
      for (const k of keys) parts.push(new Uint8Array(u32(k)));
      return fullBox('stss', 0, 0, ...parts);
    }

    buildVideoTrack(trackId, mvhdTimescale, mdatDataStart) {
      const durTicks = this.videoSamples.reduce((a, s) => a + s.duration, 0);
      const trackDur = Math.max(1, Math.round((durTicks / this.videoTimescale) * mvhdTimescale));
      const matrix = new Uint8Array([
        0x00, 0x01, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0x00, 0x01, 0x00, 0x00, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0x00, 0x00, 0x00
      ]);
      const tkhd = fullBox('tkhd', 0, 0x000003,
        new Uint8Array(u32(0)), new Uint8Array(u32(0)),
        new Uint8Array(u32(trackId)), new Uint8Array(u32(0)),
        new Uint8Array(u32(trackDur)),
        new Uint8Array(8),
        new Uint8Array(u16(0)), new Uint8Array(u16(0)),
        new Uint8Array(u16(0)), new Uint8Array(u16(0)),
        matrix,
        new Uint8Array(u32(this.width << 16)),
        new Uint8Array(u32(this.height << 16))
      );
      const mdhd = fullBox('mdhd', 0, 0,
        new Uint8Array(u32(0)), new Uint8Array(u32(0)),
        new Uint8Array(u32(this.videoTimescale)),
        new Uint8Array(u32(durTicks)),
        new Uint8Array([0x55, 0xc4, 0, 0])
      );
      const hdlr = fullBox('hdlr', 0, 0,
        new Uint8Array(u32(0)), strBytes('vide'), new Uint8Array(12), strBytes('muse Video\0')
      );
      const vmhd = fullBox('vmhd', 0, 1, new Uint8Array(8));
      const dref = fullBox('dref', 0, 0, new Uint8Array(u32(1)), fullBox('url ', 0, 1));
      const dinf = box('dinf', dref);

      const avcC = box('avcC', this.videoDescription || new Uint8Array([1, 0x64, 0, 0x28, 0xff, 0xe0, 0]));
      const avc1 = box('avc1',
        new Uint8Array(6), new Uint8Array(u16(1)),
        new Uint8Array(16),
        new Uint8Array(u16(this.width)), new Uint8Array(u16(this.height)),
        new Uint8Array(u32(0x00480000)), new Uint8Array(u32(0x00480000)),
        new Uint8Array(u32(0)), new Uint8Array(u16(1)),
        new Uint8Array(32),
        new Uint8Array(u16(0x0018)), new Uint8Array(u16(0xffff)),
        avcC
      );
      const stsd = fullBox('stsd', 0, 0, new Uint8Array(u32(1)), avc1);
      const stbl = box('stbl',
        stsd,
        this.buildStts(this.videoSamples),
        this.buildStss(this.videoSamples),
        this.buildStsc(),
        this.buildStsz(this.videoSamples),
        this.buildStco(this.videoSamples, mdatDataStart)
      );
      const minf = box('minf', vmhd, dinf, stbl);
      const mdia = box('mdia', mdhd, hdlr, minf);
      return box('trak', tkhd, mdia);
    }

    buildAudioTrack(trackId, mvhdTimescale, mdatDataStart) {
      const durTicks = this.audioSamples.reduce((a, s) => a + s.duration, 0);
      const trackDur = Math.max(1, Math.round((durTicks / this.audioTimescale) * mvhdTimescale));
      const matrix = new Uint8Array([
        0x00, 0x01, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0x00, 0x01, 0x00, 0x00, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0x00, 0x00, 0x00
      ]);
      const tkhd = fullBox('tkhd', 0, 0x000003,
        new Uint8Array(u32(0)), new Uint8Array(u32(0)),
        new Uint8Array(u32(trackId)), new Uint8Array(u32(0)),
        new Uint8Array(u32(trackDur)),
        new Uint8Array(8),
        new Uint8Array(u16(0)), new Uint8Array(u16(0)),
        new Uint8Array(u16(0x0100)), new Uint8Array(u16(0)),
        matrix,
        new Uint8Array(u32(0)), new Uint8Array(u32(0))
      );
      const mdhd = fullBox('mdhd', 0, 0,
        new Uint8Array(u32(0)), new Uint8Array(u32(0)),
        new Uint8Array(u32(this.audioTimescale)),
        new Uint8Array(u32(durTicks)),
        new Uint8Array([0x55, 0xc4, 0, 0])
      );
      const hdlr = fullBox('hdlr', 0, 0,
        new Uint8Array(u32(0)), strBytes('soun'), new Uint8Array(12), strBytes('muse Audio\0')
      );
      const smhd = fullBox('smhd', 0, 0, new Uint8Array(4));
      const dref = fullBox('dref', 0, 0, new Uint8Array(u32(1)), fullBox('url ', 0, 1));
      const dinf = box('dinf', dref);

      const asc = this.audioDescription || audioSpecificConfig(this.audioTimescale, this.channels);
      const decSpecific = descriptor(0x05, asc);
      const decConfig = descriptor(0x04, concat(
        new Uint8Array([0x40, 0x15, 0x00, 0x00, 0x00]),
        new Uint8Array(u32(192000)),
        new Uint8Array(u32(192000)),
        decSpecific
      ));
      const slConfig = descriptor(0x06, new Uint8Array([0x02]));
      const esDesc = descriptor(0x03, concat(new Uint8Array([0x00, 0x02, 0x00]), decConfig, slConfig));
      const esds = fullBox('esds', 0, 0, esDesc);
      const mp4a = box('mp4a',
        new Uint8Array(6), new Uint8Array(u16(1)),
        new Uint8Array(8),
        new Uint8Array(u16(this.channels)),
        new Uint8Array(u16(16)),
        new Uint8Array(4),
        new Uint8Array(u32(this.audioTimescale << 16)),
        esds
      );
      const stsd = fullBox('stsd', 0, 0, new Uint8Array(u32(1)), mp4a);
      const stbl = box('stbl',
        stsd,
        this.buildStts(this.audioSamples),
        this.buildStsc(),
        this.buildStsz(this.audioSamples),
        this.buildStco(this.audioSamples, mdatDataStart)
      );
      const minf = box('minf', smhd, dinf, stbl);
      const mdia = box('mdia', mdhd, hdlr, minf);
      return box('trak', tkhd, mdia);
    }

    buildMoov(mdatDataStart) {
      const mvhdTimescale = 1000;
      const vSec = this.videoSamples.reduce((a, s) => a + s.duration, 0) / this.videoTimescale;
      const aSec = this.audioSamples.reduce((a, s) => a + s.duration, 0) / this.audioTimescale;
      const durationMs = Math.max(1, Math.round(Math.max(vSec, aSec) * mvhdTimescale));
      const matrix = new Uint8Array([
        0x00, 0x01, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0x00, 0x01, 0x00, 0x00, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0x00, 0x00, 0x00
      ]);
      const nextTrackId = this.audioSamples.length ? 3 : 2;
      const mvhd = fullBox('mvhd', 0, 0,
        new Uint8Array(u32(0)), new Uint8Array(u32(0)),
        new Uint8Array(u32(mvhdTimescale)),
        new Uint8Array(u32(durationMs)),
        new Uint8Array(u32(0x00010000)),
        new Uint8Array(u16(0x0100)),
        new Uint8Array(10),
        matrix,
        new Uint8Array(24),
        new Uint8Array(u32(nextTrackId))
      );
      const tracks = [this.buildVideoTrack(1, mvhdTimescale, mdatDataStart)];
      if (this.audioSamples.length) {
        tracks.push(this.buildAudioTrack(2, mvhdTimescale, mdatDataStart));
      }
      return box('moov', mvhd, ...tracks);
    }

    finalize() {
      const ftyp = box('ftyp', strBytes('isom'), new Uint8Array(u32(0x200)), strBytes('isomiso2avc1mp41'));
      // Two-pass layout so moov sits before mdat (faststart) with exact stco offsets
      const draftMoov = this.buildMoov(0);
      const mdatHeaderSize = 8;
      const mdatDataStart = ftyp.length + draftMoov.length + mdatHeaderSize;
      const finalMoov = this.buildMoov(mdatDataStart);
      const mdatHeader = new Uint8Array(8);
      mdatHeader.set(u32(this.mdatSize + 8), 0);
      mdatHeader.set(strBytes('mdat'), 4);
      return new Blob([ftyp, finalMoov, mdatHeader, ...this.mdatChunks], {type: 'video/mp4'});
    }
  }

  window.museMp4Muxer = Object.freeze({Mp4Muxer});
})();
