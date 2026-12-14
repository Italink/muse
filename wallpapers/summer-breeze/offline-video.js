(() => {
  'use strict';

  const LOOKAHEAD = 4;
  const MAX_LOOKAHEAD = 16;
  const DECODE_TIMEOUT_MS = 10000;

  const ID_EBML = 0x1A45DFA3;
  const ID_SEGMENT = 0x18538067;
  const ID_SEEK_HEAD = 0x114D9B74;
  const ID_INFO = 0x1549A966;
  const ID_TIMECODE_SCALE = 0x2AD7B1;
  const ID_DURATION = 0x4489;
  const ID_TRACKS = 0x1654AE6B;
  const ID_TRACK_ENTRY = 0xAE;
  const ID_TRACK_NUMBER = 0xD7;
  const ID_TRACK_TYPE = 0x83;
  const ID_CODEC_ID = 0x86;
  const ID_CODEC_PRIVATE = 0x63A2;
  const ID_DEFAULT_DURATION = 0x23E383;
  const ID_VIDEO = 0xE0;
  const ID_PIXEL_WIDTH = 0xB0;
  const ID_PIXEL_HEIGHT = 0xBA;
  const ID_COLOUR = 0x55B0;
  const ID_MATRIX_COEFFICIENTS = 0x55B1;
  const ID_BITS_PER_CHANNEL = 0x55B2;
  const ID_CHROMA_SUB_H = 0x55B7;
  const ID_CHROMA_SUB_V = 0x55B8;
  const ID_COLOUR_RANGE = 0x55B9;
  const ID_TRANSFER_CHARACTERISTICS = 0x55BA;
  const ID_PRIMARIES = 0x55BB;
  const ID_CLUSTER = 0x1F43B675;
  const ID_CLUSTER_TIMECODE = 0xE7;
  const ID_SIMPLE_BLOCK = 0xA3;
  const ID_BLOCK_GROUP = 0xA0;
  const ID_BLOCK = 0xA1;
  const ID_REFERENCE_BLOCK = 0xFB;
  const ID_CUES = 0x1C53BB6B;
  const ID_TAGS = 0x1254C367;
  const ID_ATTACHMENTS = 0x1941A469;
  const ID_CHAPTERS = 0x1043A770;

  const TOP_LEVEL_SEGMENT_IDS = new Set([
    ID_SEEK_HEAD,
    ID_INFO,
    ID_TRACKS,
    ID_CLUSTER,
    ID_CUES,
    ID_TAGS,
    ID_ATTACHMENTS,
    ID_CHAPTERS
  ]);

  const pad2 = n => String(n).padStart(2, '0');
  const wrap = (value, period) => ((value % period) + period) % period;

  function readVint(bytes, pos, end, isId) {
    if (pos >= end) return null;
    const first = bytes[pos];
    if (first === 0) return null;
    let mask = 0x80;
    let length = 1;
    const maxLen = isId ? 4 : 8;
    while (length <= maxLen && (first & mask) === 0) {
      mask >>= 1;
      length++;
    }
    if (length > maxLen || pos + length > end) return null;
    let value = isId ? first : (first & (mask - 1));
    let allOnes = !isId && value === (mask - 1);
    for (let i = 1; i < length; i++) {
      const b = bytes[pos + i];
      value = value * 256 + b;
      if (allOnes && b !== 0xFF) allOnes = false;
    }
    return {value, next: pos + length, unknown: allOnes};
  }

  function readUint(bytes, start, end) {
    let value = 0;
    for (let i = start; i < end; i++) {
      value = value * 256 + bytes[i];
    }
    return value;
  }

  function readFloat(bytes, start, end) {
    const len = end - start;
    const view = new DataView(bytes.buffer, bytes.byteOffset + start, len);
    if (len === 4) return view.getFloat32(0, false);
    if (len === 8) return view.getFloat64(0, false);
    return 0;
  }

  function readAscii(bytes, start, end) {
    let out = '';
    for (let i = start; i < end; i++) {
      if (bytes[i] === 0) break;
      out += String.fromCharCode(bytes[i]);
    }
    return out;
  }

  class BitReader {
    constructor(bytes, start = 0, end = bytes.length) {
      this.bytes = bytes;
      this.pos = start;
      this.end = end;
      this.bitPos = 0;
    }

    readBits(count) {
      let value = 0;
      for (let i = 0; i < count; i++) {
        if (this.pos >= this.end) return -1;
        const bit = (this.bytes[this.pos] >> (7 - this.bitPos)) & 1;
        value = value * 2 + bit;
        this.bitPos++;
        if (this.bitPos === 8) {
          this.bitPos = 0;
          this.pos++;
        }
      }
      return value;
    }

    skipBits(count) {
      const total = this.bitPos + count;
      this.pos += Math.floor(total / 8);
      this.bitPos = total % 8;
      return this.pos <= this.end;
    }
  }

  function decodeBase64(text) {
    const clean = text.replace(/\s+/g, '');
    const binary = atob(clean);
    const out = new Uint8Array(binary.length);
    for (let i = 0; i < binary.length; i++) {
      out[i] = binary.charCodeAt(i);
    }
    return out;
  }

  async function loadSourceBytes(source) {
    if (source instanceof Uint8Array) return source;
    if (source instanceof ArrayBuffer) return new Uint8Array(source);
    if (ArrayBuffer.isView(source)) {
      return new Uint8Array(source.buffer, source.byteOffset, source.byteLength);
    }
    if (typeof source !== 'string' || !source) {
      throw new Error('Invalid offline video source');
    }
    if (source.startsWith('data:')) {
      const marker = ';base64,';
      const idx = source.indexOf(marker);
      if (idx >= 0) {
        return decodeBase64(source.slice(idx + marker.length));
      }
    }
    const response = await fetch(source);
    if (!response.ok) {
      throw new Error(`Failed to fetch offline video (${response.status})`);
    }
    return new Uint8Array(await response.arrayBuffer());
  }

  function parseBlockHeader(bytes, start, end) {
    const trackVint = readVint(bytes, start, end, false);
    if (!trackVint || trackVint.next + 3 > end) return null;
    const p = trackVint.next;
    let relTime = (bytes[p] << 8) | bytes[p + 1];
    if (relTime >= 0x8000) relTime -= 0x10000;
    const flags = bytes[p + 2];
    const lacing = (flags >> 1) & 0x03;
    if (lacing !== 0) return null;
    return {
      trackNumber: trackVint.value,
      relTime,
      flags,
      payload: bytes.subarray(p + 3, end)
    };
  }

  function parseWebM(bytes) {
    let timecodeScale = 1000000;
    let infoDuration = 0;
    let videoTrack = null;
    const rawBlocks = [];

    function parseColour(start, end, colour) {
      let pos = start;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        switch (id.value) {
          case ID_MATRIX_COEFFICIENTS:
            colour.matrix = readUint(bytes, size.next, elEnd);
            break;
          case ID_BITS_PER_CHANNEL:
            colour.bitsPerChannel = readUint(bytes, size.next, elEnd);
            break;
          case ID_CHROMA_SUB_H:
            colour.chromaSubH = readUint(bytes, size.next, elEnd);
            break;
          case ID_CHROMA_SUB_V:
            colour.chromaSubV = readUint(bytes, size.next, elEnd);
            break;
          case ID_COLOUR_RANGE:
            colour.range = readUint(bytes, size.next, elEnd);
            break;
          case ID_TRANSFER_CHARACTERISTICS:
            colour.transfer = readUint(bytes, size.next, elEnd);
            break;
          case ID_PRIMARIES:
            colour.primaries = readUint(bytes, size.next, elEnd);
            break;
        }
        pos = elEnd;
      }
    }

    function parseVideo(start, end, track) {
      let pos = start;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        if (id.value === ID_PIXEL_WIDTH) track.width = readUint(bytes, size.next, elEnd);
        else if (id.value === ID_PIXEL_HEIGHT) track.height = readUint(bytes, size.next, elEnd);
        else if (id.value === ID_COLOUR) parseColour(size.next, elEnd, track.colour);
        pos = elEnd;
      }
    }

    function parseTrackEntry(start, end) {
      const track = {
        trackNumber: 0,
        trackType: 0,
        codecId: '',
        codecPrivate: null,
        defaultDurationNs: 0,
        width: 0,
        height: 0,
        colour: {}
      };
      let pos = start;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        if (id.value === ID_TRACK_NUMBER) track.trackNumber = readUint(bytes, size.next, elEnd);
        else if (id.value === ID_TRACK_TYPE) track.trackType = readUint(bytes, size.next, elEnd);
        else if (id.value === ID_CODEC_ID) track.codecId = readAscii(bytes, size.next, elEnd);
        else if (id.value === ID_CODEC_PRIVATE) track.codecPrivate = bytes.subarray(size.next, elEnd);
        else if (id.value === ID_DEFAULT_DURATION) track.defaultDurationNs = readUint(bytes, size.next, elEnd);
        else if (id.value === ID_VIDEO) parseVideo(size.next, elEnd, track);
        pos = elEnd;
      }
      if (track.trackType === 1 && !videoTrack) {
        videoTrack = track;
      }
    }

    function parseInfo(start, end) {
      let pos = start;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        if (id.value === ID_TIMECODE_SCALE) {
          const scale = readUint(bytes, size.next, elEnd);
          if (scale > 0) timecodeScale = scale;
        } else if (id.value === ID_DURATION) {
          infoDuration = readFloat(bytes, size.next, elEnd);
        }
        pos = elEnd;
      }
    }

    function parseTracks(start, end) {
      let pos = start;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        if (id.value === ID_TRACK_ENTRY) parseTrackEntry(size.next, elEnd);
        pos = elEnd;
      }
    }

    function parseBlockGroup(start, end, clusterTimecode) {
      let pos = start;
      let block = null;
      let hasReference = false;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        if (id.value === ID_BLOCK) {
          block = parseBlockHeader(bytes, size.next, elEnd);
        } else if (id.value === ID_REFERENCE_BLOCK) {
          hasReference = true;
        }
        pos = elEnd;
      }
      if (block) {
        rawBlocks.push({
          trackNumber: block.trackNumber,
          timecodeTicks: clusterTimecode + block.relTime,
          keyframe: !hasReference,
          visible: (block.flags & 0x08) === 0,
          data: block.payload
        });
      }
    }

    function parseCluster(start, end, unknownSize) {
      let pos = start;
      let clusterTimecode = 0;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        if (unknownSize && TOP_LEVEL_SEGMENT_IDS.has(id.value)) {
          return pos;
        }
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        if (id.value === ID_CLUSTER_TIMECODE) {
          clusterTimecode = readUint(bytes, size.next, elEnd);
        } else if (id.value === ID_SIMPLE_BLOCK) {
          const block = parseBlockHeader(bytes, size.next, elEnd);
          if (block) {
            rawBlocks.push({
              trackNumber: block.trackNumber,
              timecodeTicks: clusterTimecode + block.relTime,
              keyframe: (block.flags & 0x80) !== 0,
              visible: (block.flags & 0x08) === 0,
              data: block.payload
            });
          }
        } else if (id.value === ID_BLOCK_GROUP) {
          parseBlockGroup(size.next, elEnd, clusterTimecode);
        }
        pos = elEnd;
      }
      return pos;
    }

    function parseSegment(start, end) {
      let pos = start;
      while (pos < end) {
        const id = readVint(bytes, pos, end, true);
        if (!id) break;
        const size = readVint(bytes, id.next, end, false);
        if (!size) break;
        const elEnd = size.unknown ? end : Math.min(end, size.next + size.value);
        if (id.value === ID_INFO) {
          parseInfo(size.next, elEnd);
          pos = elEnd;
        } else if (id.value === ID_TRACKS) {
          parseTracks(size.next, elEnd);
          pos = elEnd;
        } else if (id.value === ID_CLUSTER) {
          pos = parseCluster(size.next, elEnd, size.unknown);
        } else {
          pos = elEnd;
        }
      }
    }

    let pos = 0;
    const total = bytes.length;
    while (pos < total) {
      const id = readVint(bytes, pos, total, true);
      if (!id) break;
      const size = readVint(bytes, id.next, total, false);
      if (!size) break;
      const elEnd = size.unknown ? total : Math.min(total, size.next + size.value);
      if (id.value === ID_SEGMENT) {
        parseSegment(size.next, elEnd);
        break;
      }
      if (id.value === ID_EBML) {
        pos = elEnd;
        continue;
      }
      pos = elEnd;
    }

    if (!videoTrack) {
      throw new Error('No video track found in WebM container');
    }

    const chunks = [];
    const visibleFrames = [];
    const keyframeChunkIndices = [];
    const defaultDurationUs = videoTrack.defaultDurationNs > 0
      ? Math.max(1, Math.round(videoTrack.defaultDurationNs / 1000))
      : 41667;

    for (let i = 0; i < rawBlocks.length; i++) {
      const block = rawBlocks[i];
      if (block.trackNumber !== videoTrack.trackNumber) continue;
      const timestampUs = Math.max(0, Math.round((block.timecodeTicks * timecodeScale) / 1000));
      const chunkIndex = chunks.length;
      const keyframe = block.keyframe || chunkIndex === 0;
      const chunk = {
        chunkIndex,
        visibleIndex: block.visible ? visibleFrames.length : -1,
        timestampUs,
        durationUs: defaultDurationUs,
        keyframe,
        visible: block.visible,
        data: block.data
      };
      chunks.push(chunk);
      if (keyframe) keyframeChunkIndices.push(chunkIndex);
      if (block.visible) visibleFrames.push(chunk);
    }

    if (!visibleFrames.length) {
      throw new Error('No video frames found in WebM container');
    }

    for (let i = 0; i < visibleFrames.length - 1; i++) {
      const delta = visibleFrames[i + 1].timestampUs - visibleFrames[i].timestampUs;
      if (delta > 0) visibleFrames[i].durationUs = delta;
    }

    const lastVisible = visibleFrames[visibleFrames.length - 1];
    const computedDurationSec = (lastVisible.timestampUs + lastVisible.durationUs) / 1e6;
    const infoDurationSec = infoDuration > 0 ? (infoDuration * timecodeScale) / 1e9 : 0;
    const durationSec = infoDurationSec > 0 ? infoDurationSec : computedDurationSec;

    if (infoDurationSec > 0) {
      const tailUs = Math.round(infoDurationSec * 1e6) - lastVisible.timestampUs;
      if (tailUs > 0 && tailUs < defaultDurationUs * 4) {
        lastVisible.durationUs = tailUs;
      }
    }

    return {
      track: videoTrack,
      timecodeScale,
      durationSec,
      chunks,
      visibleFrames,
      keyframeChunkIndices
    };
  }

  function parseVp9CodecPrivate(bytes) {
    const info = {};
    if (!bytes || bytes.length < 3) return info;
    let pos = 0;
    while (pos + 2 <= bytes.length) {
      const id = bytes[pos];
      const len = bytes[pos + 1];
      pos += 2;
      if (pos + len > bytes.length) break;
      if (len === 1) {
        if (id === 1) info.profile = bytes[pos];
        else if (id === 2) info.level = bytes[pos];
        else if (id === 3) info.bitDepth = bytes[pos];
        else if (id === 4) info.chromaSubsampling = bytes[pos];
      }
      pos += len;
    }
    return info;
  }

  function parseVp9KeyframeHeader(data) {
    if (!data || data.length < 6) return null;
    const r = new BitReader(data);
    const marker = r.readBits(2);
    if (marker !== 2) return null;
    const profileLow = r.readBits(1);
    const profileHigh = r.readBits(1);
    const profile = (profileHigh << 1) | profileLow;
    if (profile === 3) r.readBits(1);
    const showExisting = r.readBits(1);
    if (showExisting !== 0) return null;
    const frameType = r.readBits(1);
    if (frameType !== 0) return null;
    r.readBits(1);
    r.readBits(1);
    const sync0 = r.readBits(8);
    const sync1 = r.readBits(8);
    const sync2 = r.readBits(8);
    if (sync0 !== 0x49 || sync1 !== 0x83 || sync2 !== 0x42) return null;
    const bitDepth = profile >= 2 ? (r.readBits(1) ? 12 : 10) : 8;
    const colorSpace = r.readBits(3);
    let fullRange = 0;
    let subX = 1;
    let subY = 1;
    if (colorSpace !== 7) {
      fullRange = r.readBits(1);
      if (profile === 1 || profile === 3) {
        subX = r.readBits(1);
        subY = r.readBits(1);
        r.readBits(1);
      }
    } else {
      fullRange = 1;
      subX = 0;
      subY = 0;
    }
    let chromaSubsampling = 1;
    if (subX === 0 && subY === 0) chromaSubsampling = 3;
    else if (subX === 1 && subY === 0) chromaSubsampling = 2;
    return {profile, bitDepth, colorSpace, fullRange, chromaSubsampling};
  }

  function estimateVp9Level(width, height) {
    const pixels = Math.max(1, width * height);
    if (pixels <= 36864) return 10;
    if (pixels <= 73728) return 11;
    if (pixels <= 122880) return 20;
    if (pixels <= 245760) return 21;
    if (pixels <= 552960) return 30;
    if (pixels <= 983040) return 31;
    if (pixels <= 2228224) return 40;
    if (pixels <= 8912896) return 50;
    return 60;
  }

  function vp9ColorSpaceToIso(cs) {
    if (cs === 2) return {primaries: 1, transfer: 1, matrix: 1};
    if (cs === 5) return {primaries: 9, transfer: 14, matrix: 9};
    if (cs === 1 || cs === 3) return {primaries: 6, transfer: 6, matrix: 6};
    if (cs === 4) return {primaries: 7, transfer: 7, matrix: 7};
    if (cs === 7) return {primaries: 1, transfer: 13, matrix: 0};
    return {primaries: 1, transfer: 1, matrix: 1};
  }

  function parseAv1CodecPrivate(bytes) {
    if (!bytes || bytes.length < 4) return null;
    if ((bytes[0] & 0x7F) !== 1) return null;
    const profile = (bytes[1] >> 5) & 0x07;
    const level = bytes[1] & 0x1F;
    const tier = (bytes[2] & 0x80) ? 'H' : 'M';
    const highBitDepth = (bytes[2] & 0x40) !== 0;
    const twelveBit = (bytes[2] & 0x20) !== 0;
    const bitDepth = highBitDepth ? (profile === 2 && twelveBit ? 12 : 10) : 8;
    return {profile, level, tier, bitDepth};
  }

  function readLeb128(bytes, pos, end) {
    let value = 0;
    let shift = 1;
    for (let i = 0; i < 8 && pos < end; i++) {
      const b = bytes[pos++];
      value += (b & 0x7F) * shift;
      if ((b & 0x80) === 0) return {value, next: pos};
      shift *= 128;
    }
    return null;
  }

  function parseAv1SequenceHeader(data, fallbackBits) {
    if (!data || data.length < 4) return null;
    let pos = 0;
    const end = data.length;
    while (pos < end) {
      const header = data[pos++];
      const obuType = (header >> 3) & 0x0F;
      const hasExt = (header & 0x04) !== 0;
      const hasSize = (header & 0x02) !== 0;
      if (hasExt) pos++;
      let obuEnd = end;
      if (hasSize) {
        const sz = readLeb128(data, pos, end);
        if (!sz) break;
        pos = sz.next;
        obuEnd = Math.min(end, pos + sz.value);
      }
      if (obuType === 1 && pos < obuEnd) {
        const r = new BitReader(data, pos, obuEnd);
        const profile = r.readBits(3);
        r.readBits(1);
        const reduced = r.readBits(1);
        let level = 8;
        let tier = 'M';
        if (reduced === 1) {
          level = r.readBits(5);
        } else {
          const timingPresent = r.readBits(1);
          if (timingPresent === 1) {
            r.skipBits(64);
            const eqInterval = r.readBits(1);
            if (eqInterval === 1) {
              let leadingZeros = 0;
              while (leadingZeros < 32 && r.readBits(1) === 0) leadingZeros++;
              if (leadingZeros < 32) r.skipBits(leadingZeros);
            }
            const decModel = r.readBits(1);
            if (decModel === 1) r.skipBits(47);
          }
          r.readBits(1);
          r.readBits(5);
          r.skipBits(12);
          level = r.readBits(5);
          if (level > 7) {
            tier = r.readBits(1) ? 'H' : 'M';
          }
        }
        const bitDepth = fallbackBits === 12 || fallbackBits === 10
          ? fallbackBits
          : (profile === 2 ? 10 : 8);
        if (profile >= 0 && level >= 0) {
          return {profile, level, tier, bitDepth};
        }
      }
      pos = obuEnd;
    }
    return null;
  }

  function estimateAv1Level(width, height) {
    const pixels = Math.max(1, width * height);
    if (pixels <= 921600) return 4;
    if (pixels <= 2228224) return 8;
    if (pixels <= 8912896) return 12;
    return 16;
  }

  function buildCodecCandidates(parsed) {
    const {track, chunks} = parsed;
    const codecId = track.codecId;
    const firstKey = chunks.find(c => c.keyframe) || chunks[0];
    const colour = track.colour || {};

    if (codecId === 'V_VP8') {
      return ['vp8'];
    }

    if (codecId === 'V_VP9') {
      const priv = parseVp9CodecPrivate(track.codecPrivate);
      const hdr = firstKey ? parseVp9KeyframeHeader(firstKey.data) : null;
      const profile = priv.profile ?? hdr?.profile ?? (colour.bitsPerChannel > 8 ? 2 : 0);
      const bitDepth = priv.bitDepth ?? hdr?.bitDepth ?? (colour.bitsPerChannel || (profile >= 2 ? 10 : 8));
      const level = priv.level ?? estimateVp9Level(track.width, track.height);
      const chroma = priv.chromaSubsampling ?? hdr?.chromaSubsampling ?? 1;
      const iso = vp9ColorSpaceToIso(hdr?.colorSpace ?? 2);
      const primaries = colour.primaries >= 1 && colour.primaries <= 22 ? colour.primaries : iso.primaries;
      const transfer = colour.transfer >= 1 && colour.transfer <= 18 ? colour.transfer : iso.transfer;
      const matrix = colour.matrix >= 0 && colour.matrix <= 14 ? colour.matrix : iso.matrix;
      const fullRange = colour.range === 2 ? 1 : (colour.range === 1 ? 0 : (hdr?.fullRange ?? 0));

      const base = `vp09.${pad2(profile)}.${pad2(level)}.${pad2(bitDepth)}`;
      const withColor8 = `${base}.${pad2(chroma)}.${pad2(primaries)}.${pad2(transfer)}.${pad2(matrix)}`;
      const withColor9 = `${withColor8}.${pad2(fullRange)}`;
      return [withColor9, withColor8, base];
    }

    if (codecId === 'V_AV1') {
      const priv = parseAv1CodecPrivate(track.codecPrivate);
      const seq = priv || (firstKey ? parseAv1SequenceHeader(firstKey.data, colour.bitsPerChannel) : null);
      const profile = seq?.profile ?? 0;
      const level = seq?.level ?? estimateAv1Level(track.width, track.height);
      const tier = seq?.tier ?? 'M';
      const bitDepth = seq?.bitDepth ?? (colour.bitsPerChannel === 10 || colour.bitsPerChannel === 12 ? colour.bitsPerChannel : 8);
      const primary = `av01.${profile}.${pad2(level)}${tier}.${pad2(bitDepth)}`;
      const fallbackLevel = estimateAv1Level(track.width, track.height);
      const fallback = `av01.${profile}.${pad2(fallbackLevel)}M.${pad2(bitDepth)}`;
      return primary === fallback ? [primary] : [primary, fallback];
    }

    throw new Error(`Unsupported WebM video codec: ${codecId || 'unknown'}`);
  }

  async function selectDecoderConfig(parsed) {
    if (typeof VideoDecoder !== 'function' || typeof EncodedVideoChunk !== 'function') {
      throw new Error('WebCodecs VideoDecoder is unavailable');
    }
    const candidates = buildCodecCandidates(parsed);
    const accelOrder = ['prefer-hardware', 'prefer-software', 'no-preference'];
    for (const hardwareAcceleration of accelOrder) {
      for (const codec of candidates) {
        const config = {
          codec,
          codedWidth: parsed.track.width,
          codedHeight: parsed.track.height,
          optimizeForLatency: true,
          hardwareAcceleration
        };
        try {
          const support = await VideoDecoder.isConfigSupported(config);
          if (support && support.supported) {
            return {
              ...config,
              ...(support.config || {}),
              optimizeForLatency: true,
              hardwareAcceleration
            };
          }
        } catch (_err) {
          // Try next candidate configuration.
        }
      }
    }
    throw new Error(`No supported WebCodecs config for ${parsed.track.codecId} (${candidates.join(', ')})`);
  }

  class OfflineVideoPlayer {
    constructor(source) {
      this._source = source;
      this._parsed = null;
      this._config = null;
      this._decoder = null;
      this._disposed = false;
      this._generation = 0;
      this._initPromise = null;
      this._serialQueue = Promise.resolve();

      this._currentFrame = null;
      this._currentIndex = -1;
      this._buffered = new Map();
      this._pendingTs = new Map();
      this._waitTargetIndex = 0;
      this._waiterResolve = null;

      this._decoderStartChunk = -1;
      this._nextFeedChunk = 0;
      this._lastFedTs = -1;
      this._lastOutputIndex = -1;
      this._flushedAtEnd = false;
      this._decoderError = null;
      this._softwareFallbackTried = false;

      this._stats = {
        decodedChunks: 0,
        outputFrames: 0,
        closedFrames: 0,
        cacheHits: 0,
        resets: 0,
        flushes: 0,
        error: ''
      };

      this._onPageHide = () => this.close();
      if (typeof window !== 'undefined' && window.addEventListener) {
        window.addEventListener('pagehide', this._onPageHide);
      }
    }

    get width() {
      return this._parsed ? this._parsed.track.width : 0;
    }

    get height() {
      return this._parsed ? this._parsed.track.height : 0;
    }

    get duration() {
      return this._parsed ? this._parsed.durationSec : 0;
    }

    ready() {
      if (this._disposed) {
        return Promise.reject(new Error('Offline video player has been closed'));
      }
      if (!this._initPromise) {
        this._initPromise = this._initialize().catch(err => {
          this._stats.error = String(err?.message ?? err);
          this._initPromise = null;
          throw err;
        });
      }
      return this._initPromise;
    }

    async _initialize() {
      const bytes = await loadSourceBytes(this._source);
      if (this._disposed) throw new Error('Offline video player closed during load');
      const parsed = parseWebM(bytes);
      const config = await selectDecoderConfig(parsed);
      if (this._disposed) throw new Error('Offline video player closed during probe');
      this._parsed = parsed;
      this._config = config;
      this._stats.error = '';
      return this;
    }

    _closeVideoFrame(frame) {
      if (!frame) return;
      try {
        frame.close();
      } catch (_err) {
        // Ignore already-closed frame errors.
      }
      this._stats.closedFrames++;
    }

    _clearBuffered() {
      for (const frame of this._buffered.values()) {
        this._closeVideoFrame(frame);
      }
      this._buffered.clear();
    }

    _pruneBufferedBelow(minIndex) {
      for (const [idx, frame] of this._buffered.entries()) {
        if (idx < minIndex) {
          this._buffered.delete(idx);
          this._closeVideoFrame(frame);
        }
      }
    }

    _notifyWaiter() {
      if (this._waiterResolve) {
        const fn = this._waiterResolve;
        this._waiterResolve = null;
        fn();
      }
    }

    _teardownDecoder() {
      this._generation++;
      this._clearBuffered();
      this._pendingTs.clear();
      this._notifyWaiter();
      if (this._decoder) {
        const dec = this._decoder;
        this._decoder = null;
        try {
          if (dec.state !== 'closed') dec.close();
        } catch (_err) {
          // Ignore close errors during teardown.
        }
      }
      this._decoderStartChunk = -1;
      this._nextFeedChunk = 0;
      this._lastFedTs = -1;
      this._lastOutputIndex = -1;
      this._flushedAtEnd = false;
      this._decoderError = null;
    }

    _resetDecoder(startChunkIndex) {
      this._teardownDecoder();
      this._stats.resets++;
      const gen = this._generation;
      const decoder = new VideoDecoder({
        output: frame => {
          if (this._disposed || gen !== this._generation) {
            try {
              frame.close();
            } catch (_err) {
              // Ignore close errors on stale frames.
            }
            return;
          }
          this._stats.outputFrames++;
          const visibleIdx = this._pendingTs.get(frame.timestamp);
          if (visibleIdx !== undefined) {
            this._pendingTs.delete(frame.timestamp);
          }
          if (visibleIdx === undefined) {
            this._closeVideoFrame(frame);
            this._notifyWaiter();
            return;
          }
          if (visibleIdx > this._lastOutputIndex) {
            this._lastOutputIndex = visibleIdx;
          }
          if (visibleIdx < this._waitTargetIndex) {
            this._closeVideoFrame(frame);
          } else {
            const existing = this._buffered.get(visibleIdx);
            if (existing) this._closeVideoFrame(existing);
            this._buffered.set(visibleIdx, frame);
          }
          this._notifyWaiter();
        },
        error: err => {
          if (this._disposed || gen !== this._generation) return;
          this._decoderError = err instanceof Error ? err : new Error(String(err));
          this._stats.error = String(this._decoderError.message || this._decoderError);
          this._notifyWaiter();
        }
      });
      decoder.addEventListener('dequeue', () => {
        if (this._disposed || gen !== this._generation) return;
        this._notifyWaiter();
      });
      decoder.configure(this._config);
      this._decoder = decoder;
      this._decoderStartChunk = startChunkIndex;
      this._nextFeedChunk = startChunkIndex;
      this._lastFedTs = -1;
      this._lastOutputIndex = -1;
      this._flushedAtEnd = false;
      this._decoderError = null;
    }

    _findVisibleFrameIndex(timeSec) {
      const {visibleFrames, durationSec, timecodeScale} = this._parsed;
      const count = visibleFrames.length;
      if (count <= 1 || !(durationSec > 0)) return 0;
      const wrappedSec = wrap(Number.isFinite(timeSec) ? timeSec : 0, durationSec);
      const halfTickUs = Math.min(500, Math.round(timecodeScale / 2000));
      const targetUs = wrappedSec * 1e6 + halfTickUs;
      let lo = 0;
      let hi = count - 1;
      while (lo < hi) {
        const mid = (lo + hi + 1) >> 1;
        if (visibleFrames[mid].timestampUs <= targetUs) lo = mid;
        else hi = mid - 1;
      }
      return lo;
    }

    _findKeyframeChunkAtOrBefore(chunkIndex) {
      const keys = this._parsed.keyframeChunkIndices;
      if (!keys.length) return 0;
      let lo = 0;
      let hi = keys.length - 1;
      while (lo < hi) {
        const mid = (lo + hi + 1) >> 1;
        if (keys[mid] <= chunkIndex) lo = mid;
        else hi = mid - 1;
      }
      return keys[lo] <= chunkIndex ? keys[lo] : keys[0];
    }

    _adoptFrame(index, frame) {
      this._pruneBufferedBelow(index + 1);
      if (this._currentFrame && this._currentFrame !== frame) {
        this._closeVideoFrame(this._currentFrame);
      }
      this._currentFrame = frame;
      this._currentIndex = index;
      this._waitTargetIndex = index + 1;
      const meta = this._parsed.visibleFrames[index];
      return {
        frame: this._currentFrame,
        index,
        timestampSec: meta ? meta.timestampUs / 1e6 : 0,
        reused: false
      };
    }

    _feedChunk() {
      const chunk = this._parsed.chunks[this._nextFeedChunk++];
      const ts = this._lastFedTs < 0 ? chunk.timestampUs : Math.max(chunk.timestampUs, this._lastFedTs + 1);
      this._lastFedTs = ts;
      if (chunk.visible) {
        this._pendingTs.set(ts, chunk.visibleIndex);
      }
      this._decoder.decode(new EncodedVideoChunk({
        type: chunk.keyframe ? 'key' : 'delta',
        timestamp: ts,
        duration: chunk.durationUs,
        data: chunk.data
      }));
      this._stats.decodedChunks++;
    }

    _waitForSignal() {
      return new Promise((resolve, reject) => {
        let settled = false;
        const timer = setTimeout(() => {
          if (settled) return;
          settled = true;
          if (this._waiterResolve === done) this._waiterResolve = null;
          reject(new Error('WebCodecs VideoDecoder timed out waiting for frame'));
        }, DECODE_TIMEOUT_MS);
        const done = () => {
          if (settled) return;
          settled = true;
          clearTimeout(timer);
          resolve();
        };
        this._waiterResolve = done;
      });
    }

    async _trySoftwareFallback() {
      if (this._softwareFallbackTried || this._config?.hardwareAcceleration === 'prefer-software') {
        return false;
      }
      this._softwareFallbackTried = true;
      const swConfig = {
        ...this._config,
        hardwareAcceleration: 'prefer-software',
        optimizeForLatency: true
      };
      try {
        const support = await VideoDecoder.isConfigSupported(swConfig);
        if (support && support.supported) {
          this._config = {...swConfig, ...(support.config || {}), hardwareAcceleration: 'prefer-software', optimizeForLatency: true};
          this._teardownDecoder();
          return true;
        }
      } catch (_err) {
        // Software fallback unsupported.
      }
      return false;
    }

    async _decodeToIndex(targetIndex) {
      if (this._disposed) throw new Error('Offline video player has been closed');
      await this.ready();
      if (this._disposed) throw new Error('Offline video player has been closed');

      if (this._currentFrame && this._currentIndex === targetIndex) {
        this._stats.cacheHits++;
        const meta = this._parsed.visibleFrames[targetIndex];
        return {
          frame: this._currentFrame,
          index: targetIndex,
          timestampSec: meta ? meta.timestampUs / 1e6 : 0,
          reused: true
        };
      }

      if (this._buffered.has(targetIndex)) {
        const frame = this._buffered.get(targetIndex);
        this._buffered.delete(targetIndex);
        return this._adoptFrame(targetIndex, frame);
      }

      const {chunks, visibleFrames} = this._parsed;
      const targetChunkIndex = visibleFrames[targetIndex].chunkIndex;
      const keyframeChunk = this._findKeyframeChunkAtOrBefore(targetChunkIndex);

      const canContinue =
        this._decoder !== null &&
        this._decoder.state === 'configured' &&
        !this._flushedAtEnd &&
        !this._decoderError &&
        this._decoderStartChunk >= 0 &&
        targetChunkIndex >= this._decoderStartChunk &&
        (this._lastOutputIndex < 0 || targetIndex > this._lastOutputIndex) &&
        !(keyframeChunk > this._nextFeedChunk + LOOKAHEAD);

      if (!canContinue) {
        this._resetDecoder(keyframeChunk);
      }

      this._waitTargetIndex = targetIndex;
      this._pruneBufferedBelow(targetIndex);

      let feedUntil = Math.min(chunks.length, Math.max(this._nextFeedChunk, targetChunkIndex + 1 + LOOKAHEAD));
      const maxFeedUntil = Math.min(chunks.length, targetChunkIndex + 1 + MAX_LOOKAHEAD);

      while (!this._buffered.has(targetIndex)) {
        if (this._disposed) throw new Error('Offline video player closed during decode');

        if (this._decoderError) {
          const err = this._decoderError;
          if (this._stats.outputFrames === 0 && await this._trySoftwareFallback()) {
            return this._decodeToIndex(targetIndex);
          }
          throw err;
        }

        while (this._nextFeedChunk < feedUntil && this._decoder && this._decoder.state === 'configured') {
          this._feedChunk();
        }

        if (this._buffered.has(targetIndex)) break;

        if (!this._decoder || this._decoder.state !== 'configured') {
          if (this._decoderError) continue;
          throw new Error('VideoDecoder entered unexpected state');
        }

        if (this._decoder.decodeQueueSize === 0) {
          if (this._nextFeedChunk < maxFeedUntil) {
            feedUntil = Math.min(maxFeedUntil, this._nextFeedChunk + 1);
            continue;
          }
          if (this._nextFeedChunk >= chunks.length && !this._flushedAtEnd) {
            this._flushedAtEnd = true;
            this._stats.flushes++;
            try {
              await this._decoder.flush();
            } catch (err) {
              this._decoderError = err instanceof Error ? err : new Error(String(err));
              this._stats.error = String(this._decoderError.message || this._decoderError);
              continue;
            }
            break;
          }
        }

        await this._waitForSignal();
      }

      if (this._buffered.has(targetIndex)) {
        const frame = this._buffered.get(targetIndex);
        this._buffered.delete(targetIndex);
        return this._adoptFrame(targetIndex, frame);
      }

      let fallbackIdx = -1;
      for (const idx of this._buffered.keys()) {
        if (idx <= targetIndex && idx > fallbackIdx) fallbackIdx = idx;
      }
      if (fallbackIdx >= 0) {
        const frame = this._buffered.get(fallbackIdx);
        this._buffered.delete(fallbackIdx);
        return this._adoptFrame(fallbackIdx, frame);
      }

      if (this._currentFrame) {
        const meta = visibleFrames[this._currentIndex];
        return {
          frame: this._currentFrame,
          index: this._currentIndex,
          timestampSec: meta ? meta.timestampUs / 1e6 : 0,
          reused: true
        };
      }

      throw new Error(`Failed to decode target frame ${targetIndex}`);
    }

    getFrameAt(timeSec) {
      const task = this._serialQueue.then(async () => {
        await this.ready();
        const targetIndex = this._findVisibleFrameIndex(timeSec);
        return this._decodeToIndex(targetIndex);
      });
      this._serialQueue = task.catch(() => {});
      return task;
    }

    getState() {
      const parsed = this._parsed;
      const meta = parsed && this._currentIndex >= 0 ? parsed.visibleFrames[this._currentIndex] : null;
      return {
        ready: Boolean(parsed && this._config && !this._disposed),
        codec: this._config ? this._config.codec : '',
        hardwareAcceleration: this._config ? this._config.hardwareAcceleration : '',
        width: this.width,
        height: this.height,
        duration: this.duration,
        frameCount: parsed ? parsed.visibleFrames.length : 0,
        keyframeCount: parsed ? parsed.keyframeChunkIndices.length : 0,
        currentIndex: this._currentIndex,
        currentTime: meta ? meta.timestampUs / 1e6 : 0,
        decodedChunks: this._stats.decodedChunks,
        outputFrames: this._stats.outputFrames,
        closedFrames: this._stats.closedFrames,
        liveFrames: this._stats.outputFrames - this._stats.closedFrames,
        cacheHits: this._stats.cacheHits,
        resets: this._stats.resets,
        flushes: this._stats.flushes,
        error: this._stats.error
      };
    }

    close() {
      if (this._disposed) return;
      this._disposed = true;
      if (typeof window !== 'undefined' && window.removeEventListener) {
        window.removeEventListener('pagehide', this._onPageHide);
      }
      this._teardownDecoder();
      if (this._currentFrame) {
        this._closeVideoFrame(this._currentFrame);
        this._currentFrame = null;
      }
      this._currentIndex = -1;
    }
  }

  window.museOfflineVideo = Object.freeze({
    isSupported() {
      return typeof VideoDecoder === 'function' && typeof EncodedVideoChunk === 'function';
    },
    parseWebM,
    create(source) {
      return new OfflineVideoPlayer(source);
    }
  });
})();
