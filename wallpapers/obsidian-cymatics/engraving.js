(() => {
  const TEX_SIZE = 1024;
  const SWATCH_SIZE = 16;

  const WHITE_SURFACE = [0.86, 0.83, 0.78];
  const OBSIDIAN_SURFACE = [0.00293, 0.00293, 0.00293];

  function clamp(value, min, max) {
    return Math.max(min, Math.min(max, value));
  }

  function srgbToLinear(c) {
    return Math.pow(clamp(c, 0, 1), 2.2);
  }

  function linearToSrgb(c) {
    return Math.pow(clamp(c, 0, 1), 1 / 2.2);
  }

  function hexToLinearRgb(hex) {
    const clean = (hex || '#D8DFE8').replace('#', '');
    const value = parseInt(clean, 16);
    if (!Number.isFinite(value)) return [...WHITE_SURFACE];
    return [
      srgbToLinear(((value >> 16) & 255) / 255),
      srgbToLinear(((value >> 8) & 255) / 255),
      srgbToLinear((value & 255) / 255)
    ];
  }

  function rgbToHsl(r, g, b) {
    const max = Math.max(r, g, b);
    const min = Math.min(r, g, b);
    const delta = max - min;
    const l = (max + min) * 0.5;
    if (delta < 1e-5) return [0, 0, l];
    const s = delta / (1 - Math.abs(2 * l - 1));
    let h = 0;
    if (max === r) h = ((g - b) / delta) % 6;
    else if (max === g) h = (b - r) / delta + 2;
    else h = (r - g) / delta + 4;
    return [((h * 60) + 360) % 360, s, l];
  }

  function hslToRgb(h, s, l) {
    const c = (1 - Math.abs(2 * l - 1)) * s;
    const x = c * (1 - Math.abs(((h / 60) % 2) - 1));
    const m = l - c * 0.5;
    let r = 0;
    let g = 0;
    let b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    return [clamp(r + m, 0, 1), clamp(g + m, 0, 1), clamp(b + m, 0, 1)];
  }

  function buildSwatchData(generator) {
    const data = new Uint8Array(SWATCH_SIZE * SWATCH_SIZE * 4);
    for (let y = 0; y < SWATCH_SIZE; y++) {
      for (let x = 0; x < SWATCH_SIZE; x++) {
        const idx = (y * SWATCH_SIZE + x) * 4;
        const [r, g, b, metalHint] = generator(x, y);
        data[idx] = clamp(Math.round(r * 255), 0, 255);
        data[idx + 1] = clamp(Math.round(g * 255), 0, 255);
        data[idx + 2] = clamp(Math.round(b * 255), 0, 255);
        data[idx + 3] = clamp(Math.round(metalHint * 255), 0, 255);
      }
    }
    return data;
  }

  function createWhiteClaySwatch() {
    return buildSwatchData((x, y) => {
      const h = ((x * 73 + y * 151) % 251) / 251;
      const h2 = ((x * 37 + y * 97) % 199) / 199;
      if (h > 0.91) return [0.95, 0.93, 0.90, 0.42];
      if (h < 0.22) {
        const dark = 0.44 + h2 * 0.14;
        return [dark * 0.99, dark * 0.98, dark * 0.96, 0.06];
      }
      const tone = 0.62 + h * 0.24;
      return [tone * 1.01, tone * 0.995, tone * 0.965, 0.05];
    });
  }

  function createObsidianSwatch() {
    return createCustomSwatch('#121212', '#A3A3A3');
  }

  function createCustomSwatch(primaryHex, secondaryHex) {
    const p = hexToLinearRgb(primaryHex).map(linearToSrgb);
    const s = hexToLinearRgb(secondaryHex).map(linearToSrgb);
    return buildSwatchData((x, y) => {
      const t = ((x * 53 + y * 131) % 251) / 251;
      const mixAmt = t > 0.35 ? clamp((t - 0.35) / 0.65, 0, 1) : 0.15 * t;
      const shade = 0.78 + 0.28 * (((x * 19 + y * 41) % 97) / 97);
      const r = clamp((p[0] * (1 - mixAmt) + s[0] * mixAmt) * shade, 0, 1);
      const g = clamp((p[1] * (1 - mixAmt) + s[1] * mixAmt) * shade, 0, 1);
      const b = clamp((p[2] * (1 - mixAmt) + s[2] * mixAmt) * shade, 0, 1);
      const metal = mixAmt > 0.72 ? 0.55 : 0.10;
      return [r, g, b, metal];
    });
  }

  function extractArtworkLook(image) {
    const sample = document.createElement('canvas');
    sample.width = SWATCH_SIZE;
    sample.height = SWATCH_SIZE;
    const ctx = sample.getContext('2d', {willReadFrequently: true});
    ctx.drawImage(image, 0, 0, SWATCH_SIZE, SWATCH_SIZE);
    const pixels = ctx.getImageData(0, 0, SWATCH_SIZE, SWATCH_SIZE).data;

    const buckets = new Map();
    const swatch = new Uint8Array(SWATCH_SIZE * SWATCH_SIZE * 4);
    let rSum = 0;
    let gSum = 0;
    let bSum = 0;
    let wSum = 0;

    for (let i = 0; i < pixels.length; i += 4) {
      const r = pixels[i] / 255;
      const g = pixels[i + 1] / 255;
      const b = pixels[i + 2] / 255;
      const a = pixels[i + 3] / 255;

      const [h, s, l] = rgbToHsl(r, g, b);
      const balancedL = clamp(l * 0.85 + 0.10, 0.14, 0.88);
      const balancedS = clamp(s * 1.05, 0.04, 0.92);
      const [sr, sg, sb] = hslToRgb(h, balancedS, balancedL);

      swatch[i] = clamp(Math.round(sr * 255), 0, 255);
      swatch[i + 1] = clamp(Math.round(sg * 255), 0, 255);
      swatch[i + 2] = clamp(Math.round(sb * 255), 0, 255);
      swatch[i + 3] = clamp(Math.round((0.08 + balancedS * 0.42) * 255), 0, 255);

      if (a < 0.5) continue;
      const weight = 0.12 + s * (1.0 - Math.abs(l - 0.5) * 0.9);
      const bucket = Math.floor(h / 20);
      const entry = buckets.get(bucket) || {weight: 0, sinH: 0, cosH: 0, sat: 0, lum: 0};
      const rad = h * Math.PI / 180;
      entry.weight += weight;
      entry.sinH += Math.sin(rad) * weight;
      entry.cosH += Math.cos(rad) * weight;
      entry.sat += s * weight;
      entry.lum += l * weight;
      buckets.set(bucket, entry);

      rSum += r * weight;
      gSum += g * weight;
      bSum += b * weight;
      wSum += weight;
    }

    const ranked = [...buckets.values()].sort((a, b) => b.weight - a.weight);
    let surfaceLinear = [...WHITE_SURFACE];
    if (ranked.length && ranked[0].weight > 0) {
      const top = ranked[0];
      const hue = ((Math.atan2(top.sinH, top.cosH) * 180 / Math.PI) + 360) % 360;
      const sat = clamp((top.sat / top.weight) * 0.55, 0.08, 0.48);
      const lum = clamp((top.lum / top.weight) * 0.55 + 0.34, 0.36, 0.78);
      const [sr, sg, sb] = hslToRgb(hue, sat, lum);
      surfaceLinear = [srgbToLinear(sr), srgbToLinear(sg), srgbToLinear(sb)];
    } else if (wSum > 0) {
      surfaceLinear = [srgbToLinear(rSum / wSum), srgbToLinear(gSum / wSum), srgbToLinear(bSum / wSum)];
    }

    return {surfaceLinear, swatch};
  }

  function parseLrc(body) {
    if (typeof body !== 'string' || !body.trim()) return [];
    const offset = Number(body.match(/\[offset\s*:\s*([+-]?\d+)\]/i)?.[1] || 0) / 1000;
    const result = [];
    for (const row of body.split(/\r?\n/)) {
      const stamps = [...row.matchAll(/\[(\d+):(\d{1,2})(?:[.:](\d{1,3}))?\]/g)];
      if (!stamps.length) continue;
      const words = row.slice(stamps.at(-1).index + stamps.at(-1)[0].length).trim();
      for (const [, minute, second, fraction] of stamps) {
        const frac = fraction ? Number('0.' + fraction) : 0;
        result.push({time: Number(minute) * 60 + Number(second) + frac + offset, words});
      }
    }
    return result.sort((a, b) => a.time - b.time);
  }

  function isMostlyLatin(text) {
    if (!text) return false;
    let latin = 0;
    let total = 0;
    for (const ch of text) {
      if (/\s/.test(ch)) continue;
      total++;
      if (/[A-Za-z0-9]/.test(ch)) latin++;
    }
    return total > 0 && latin / total >= 0.72;
  }

  function fontFamily(style) {
    if (style === 'serif') {
      return '"Georgia", "Songti SC", "SimSun", "STSong", serif';
    }
    return '"Segoe UI", "Bahnschrift", "PingFang SC", "Microsoft YaHei UI", sans-serif';
  }

  function drawTrackedText(ctx, text, x, y, tracking) {
    if (!tracking || tracking <= 0.01) {
      ctx.fillText(text, x, y);
      return;
    }
    const chars = [...text];
    if (chars.length <= 1) {
      ctx.fillText(text, x, y);
      return;
    }
    const widths = chars.map(ch => ctx.measureText(ch).width);
    const total = widths.reduce((sum, w) => sum + w, 0) + tracking * (chars.length - 1);
    let cursor = x - total * 0.5;
    const prevAlign = ctx.textAlign;
    ctx.textAlign = 'left';
    for (let i = 0; i < chars.length; i++) {
      ctx.fillText(chars[i], cursor, y);
      cursor += widths[i] + tracking;
    }
    ctx.textAlign = prevAlign;
  }

  function measureTrackedWidth(ctx, text, tracking) {
    if (!text) return 0;
    if (!tracking || tracking <= 0.01) return ctx.measureText(text).width;
    const chars = [...text];
    let width = 0;
    for (let i = 0; i < chars.length; i++) {
      width += ctx.measureText(chars[i]).width;
      if (i + 1 < chars.length) width += tracking;
    }
    return width;
  }

  function wrapLines(ctx, text, maxWidth, tracking, maxLines) {
    const trimmed = (text || '').trim();
    if (!trimmed) return [];
    if (measureTrackedWidth(ctx, trimmed, tracking) <= maxWidth) return [trimmed];

    const hasSpaces = /\s/.test(trimmed);
    const tokens = hasSpaces ? trimmed.split(/\s+/) : [...trimmed];
    const lines = [];
    let current = '';

    for (const token of tokens) {
      const candidate = current ? (hasSpaces ? current + ' ' + token : current + token) : token;
      if (measureTrackedWidth(ctx, candidate, tracking) <= maxWidth || !current) {
        current = candidate;
      } else {
        lines.push(current);
        current = token;
        if (lines.length >= maxLines - 1) break;
      }
    }
    if (current) lines.push(current);
    if (lines.length > maxLines) lines.length = maxLines;

    const joinedCount = lines.join(hasSpaces ? ' ' : '').length;
    if (joinedCount < trimmed.length && lines.length === maxLines) {
      let last = lines[maxLines - 1];
      while (last.length > 1 && measureTrackedWidth(ctx, last + '...', tracking) > maxWidth) {
        last = last.slice(0, -1).trimEnd();
      }
      lines[maxLines - 1] = last + '...';
    }
    return lines;
  }

  function fitSingleLine(ctx, text, maxWidth, startSize, minSize, family, weight, trackingRatio) {
    const trimmed = (text || '').trim();
    if (!trimmed) return {text: '', size: startSize, tracking: 0};
    for (let size = startSize; size >= minSize; size -= 2) {
      ctx.font = `${weight} ${size}px ${family}`;
      const tracking = size * trackingRatio;
      if (measureTrackedWidth(ctx, trimmed, tracking) <= maxWidth) {
        return {text: trimmed, size, tracking};
      }
    }
    ctx.font = `${weight} ${minSize}px ${family}`;
    const tracking = minSize * trackingRatio;
    let clipped = trimmed;
    while (clipped.length > 2 && measureTrackedWidth(ctx, clipped + '...', tracking) > maxWidth) {
      clipped = clipped.slice(0, -1).trimEnd();
    }
    return {text: clipped + '...', size: minSize, tracking};
  }

  function createEngravingSystem() {
    const outputCanvas = document.createElement('canvas');
    outputCanvas.width = TEX_SIZE;
    outputCanvas.height = TEX_SIZE;
    const outCtx = outputCanvas.getContext('2d', {willReadFrequently: true});

    const scratchSharp = document.createElement('canvas');
    scratchSharp.width = TEX_SIZE;
    scratchSharp.height = TEX_SIZE;
    const sharpCtx = scratchSharp.getContext('2d', {willReadFrequently: true});

    const scratchLayer = document.createElement('canvas');
    scratchLayer.width = TEX_SIZE;
    scratchLayer.height = TEX_SIZE;
    const layerCtx = scratchLayer.getContext('2d', {willReadFrequently: true});

    const channelR = new Uint8ClampedArray(TEX_SIZE * TEX_SIZE);
    const channelG = new Uint8ClampedArray(TEX_SIZE * TEX_SIZE);
    const channelB = new Uint8ClampedArray(TEX_SIZE * TEX_SIZE);
    const packedImage = outCtx.createImageData(TEX_SIZE, TEX_SIZE);

    const whiteClaySwatch = createWhiteClaySwatch();
    const obsidianSwatch = createObsidianSwatch();
    const blendedSwatch = new Uint8Array(whiteClaySwatch);

    let media = {};
    let lrcLines = [];
    let timeline = null;
    let lastTimestamp = 0;

    let artworkUrl = '';
    let artworkRevision = 0;
    let artworkLook = null;
    let pendingArtwork = Promise.resolve();

    let currentSurface = [...OBSIDIAN_SURFACE];
    let surfaceInitialized = false;
    let swatchSignature = '';
    let swatchDirty = true;

    let mainSignature = '';
    let activeLyricText = '';
    let lyricSlotIndex = 0;
    let lyricSlotTexts = ['', ''];
    let lyricMix = 0;
    let lyricTargetMix = 0;
    let textureDirty = true;

    function rasterizeChannel(drawFn, targetArray) {
      sharpCtx.clearRect(0, 0, TEX_SIZE, TEX_SIZE);
      layerCtx.clearRect(0, 0, TEX_SIZE, TEX_SIZE);
      drawFn(sharpCtx);

      layerCtx.save();
      layerCtx.filter = 'blur(2.0px)';
      layerCtx.globalAlpha = 0.54;
      layerCtx.drawImage(scratchSharp, 0, 0);
      layerCtx.filter = 'blur(0.75px)';
      layerCtx.globalAlpha = 0.68;
      layerCtx.drawImage(scratchSharp, 0, 0);
      layerCtx.filter = 'none';
      layerCtx.globalAlpha = 0.94;
      layerCtx.drawImage(scratchSharp, 0, 0);
      layerCtx.restore();

      const pixels = layerCtx.getImageData(0, 0, TEX_SIZE, TEX_SIZE).data;
      for (let i = 0, p = 0; i < targetArray.length; i++, p += 4) {
        targetArray[i] = pixels[p + 3];
      }
    }

    function repackTexture() {
      const dst = packedImage.data;
      for (let i = 0, p = 0; i < channelR.length; i++, p += 4) {
        const r = channelR[i];
        const g = channelG[i];
        const b = channelB[i];
        dst[p] = r;
        dst[p + 1] = g;
        dst[p + 2] = b;
        dst[p + 3] = Math.max(r, g, b);
      }
      outCtx.putImageData(packedImage, 0, 0);
      textureDirty = true;
    }

    function renderMainChannel(settings) {
      const titleRaw = settings.showNowPlaying ? (media.title || '').trim() : '';
      const artistRaw = settings.showNowPlaying ? (media.artist || '').trim() : '';
      const lyricsEnabled = Boolean(settings.showLyrics && lrcLines.length);
      const signature = `${titleRaw}|${artistRaw}|${settings.fontStyle}|${lyricsEnabled ? 1 : 0}`;
      if (signature === mainSignature) return;
      mainSignature = signature;

      if (!titleRaw) {
        channelR.fill(0);
        repackTexture();
        return;
      }

      const family = fontFamily(settings.fontStyle);
      const latinTitle = isMostlyLatin(titleRaw);
      const displayTitle = latinTitle ? titleRaw.toUpperCase() : titleRaw;
      const latinArtist = isMostlyLatin(artistRaw);
      const displayArtist = latinArtist ? artistRaw.toUpperCase() : artistRaw;

      rasterizeChannel(ctx => {
        ctx.fillStyle = '#ffffff';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';

        const maxTitleWidth = 650;
        const trackingRatio = latinTitle ? 0.14 : 0.08;
        let titleSize = latinTitle ? 56 : 58;
        let titleLines = [displayTitle];

        ctx.font = `600 ${titleSize}px ${family}`;
        if (measureTrackedWidth(ctx, displayTitle, titleSize * trackingRatio) > maxTitleWidth) {
          titleSize = latinTitle ? 46 : 48;
          ctx.font = `600 ${titleSize}px ${family}`;
          if (measureTrackedWidth(ctx, displayTitle, titleSize * trackingRatio) > maxTitleWidth) {
            titleSize = latinTitle ? 42 : 44;
            ctx.font = `600 ${titleSize}px ${family}`;
            titleLines = wrapLines(ctx, displayTitle, maxTitleWidth, titleSize * trackingRatio, 2);
          }
        }

        const centerY = lyricsEnabled ? 466 : 498;
        const lineHeight = titleSize * 1.24;
        const blockTop = centerY - ((titleLines.length - 1) * lineHeight) * 0.5;

        ctx.font = `600 ${titleSize}px ${family}`;
        for (let i = 0; i < titleLines.length; i++) {
          drawTrackedText(ctx, titleLines[i], TEX_SIZE * 0.5, blockTop + i * lineHeight, titleSize * trackingRatio);
        }

        if (displayArtist) {
          const artistY = blockTop + (titleLines.length - 1) * lineHeight + titleSize * 0.96;
          const fittedArtist = fitSingleLine(
            ctx,
            displayArtist,
            560,
            latinArtist ? 25 : 27,
            19,
            family,
            500,
            latinArtist ? 0.18 : 0.10
          );
          ctx.globalAlpha = 0.80;
          ctx.font = `500 ${fittedArtist.size}px ${family}`;
          drawTrackedText(ctx, fittedArtist.text, TEX_SIZE * 0.5, artistY, fittedArtist.tracking);
          ctx.globalAlpha = 1;
        }

        if (lyricsEnabled) {
          ctx.globalAlpha = 0.42;
          ctx.fillRect(TEX_SIZE * 0.5 - 26, 612, 52, 2.5);
          ctx.globalAlpha = 1;
        }
      }, channelR);

      repackTexture();
    }

    function renderLyricSlot(slot, text, settings) {
      const targetArray = slot === 0 ? channelG : channelB;
      lyricSlotTexts[slot] = text;

      if (!text) {
        targetArray.fill(0);
        repackTexture();
        return;
      }

      const family = fontFamily(settings.fontStyle);
      const latin = isMostlyLatin(text);
      const displayText = latin ? text.toUpperCase() : text;
      const yPos = settings.showNowPlaying && media.title ? 684 : 512;
      const maxWidth = settings.showNowPlaying && media.title ? 540 : 630;

      rasterizeChannel(ctx => {
        ctx.fillStyle = '#ffffff';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        const fitted = fitSingleLine(
          ctx,
          displayText,
          maxWidth,
          latin ? 28 : 34,
          22,
          family,
          500,
          latin ? 0.10 : 0.05
        );
        ctx.globalAlpha = 0.84;
        ctx.font = `500 ${fitted.size}px ${family}`;
        drawTrackedText(ctx, fitted.text, TEX_SIZE * 0.5, yPos, fitted.tracking);
        ctx.globalAlpha = 1;
      }, targetArray);

      repackTexture();
    }

    function setArtwork(coverUrl) {
      const valid = /^data:image\/(png|jpeg|webp);base64,/i.test(coverUrl || '') ? coverUrl : '';
      if (artworkUrl === valid) return;
      artworkUrl = valid;
      const revision = ++artworkRevision;
      if (!valid) {
        artworkLook = null;
        swatchSignature = '';
        pendingArtwork = Promise.resolve();
        return;
      }
      const image = new Image();
      pendingArtwork = new Promise(resolve => {
        image.onload = () => {
          if (revision === artworkRevision) {
            try {
              artworkLook = extractArtworkLook(image);
              swatchSignature = '';
            } catch {
              artworkLook = null;
            }
          }
          resolve();
        };
        image.onerror = () => {
          if (revision === artworkRevision) artworkLook = null;
          resolve();
        };
        image.src = valid;
      });
    }

    function receiveMedia(data, settings) {
      media = data || {};
      lrcLines = parseLrc(media.lyrics || '');
      timeline = null;
      setArtwork(media.cover || '');
      renderMainChannel(settings);
      if (activeLyricText) {
        activeLyricText = '';
        lyricSlotIndex = 1 - lyricSlotIndex;
        renderLyricSlot(lyricSlotIndex, '', settings);
        lyricTargetMix = lyricSlotIndex;
      }
    }

    function receiveMediaPosition(data) {
      timeline = data ? {...data, received: null, pendingStamp: true} : null;
    }

    function resolveLook(settings) {
      if (settings.colorMode === 'obsidian') {
        return {surface: OBSIDIAN_SURFACE, swatch: obsidianSwatch, key: 'obsidian'};
      }
      if (settings.colorMode === 'custom') {
        const key = `custom|${settings.primaryColor}|${settings.secondaryColor}`;
        return {
          surface: hexToLinearRgb(settings.primaryColor),
          swatch: key === swatchSignature ? blendedSwatch : createCustomSwatch(settings.primaryColor, settings.secondaryColor),
          key
        };
      }
      if (settings.colorMode === 'artwork' && artworkLook) {
        return {
          surface: artworkLook.surfaceLinear,
          swatch: artworkLook.swatch,
          key: `artwork|${artworkRevision}`
        };
      }
      return {surface: WHITE_SURFACE, swatch: whiteClaySwatch, key: 'white'};
    }

    function step(timestamp, delta, settings, warmup = false) {
      lastTimestamp = timestamp;
      const dt = clamp(Number(delta) || 0, 0, 0.1);

      const targetLook = resolveLook(settings);
      const blend = (!surfaceInitialized || dt <= 0) ? 1 : 1 - Math.exp(-dt / 0.45);
      surfaceInitialized = true;
      for (let i = 0; i < 3; i++) {
        currentSurface[i] += (targetLook.surface[i] - currentSurface[i]) * blend;
      }

      if (targetLook.key !== swatchSignature) {
        swatchSignature = targetLook.key;
        blendedSwatch.set(targetLook.swatch);
        swatchDirty = true;
      }

      if (!warmup) {
        renderMainChannel(settings);
      }

      let nextLyric = '';
      if (settings.showLyrics && lrcLines.length && timeline && Number.isFinite(timeline.position)) {
        if (timeline.pendingStamp) {
          timeline.received = timestamp;
          timeline.pendingStamp = false;
        }
        const rate = timeline.playing && Number.isFinite(timeline.rate) ? timeline.rate : 0;
        const elapsed = timeline.received !== null ? Math.max(0, timestamp - timeline.received) : 0;
        const pos = Math.max(0, Math.min(timeline.duration || Infinity, timeline.position + elapsed * rate))
          + (settings.lyricsOffsetMs || 0) / 1000;

        let lo = 0;
        let hi = lrcLines.length;
        while (lo < hi) {
          const mid = (lo + hi) >>> 1;
          if (lrcLines[mid].time <= pos) lo = mid + 1;
          else hi = mid;
        }
        nextLyric = lrcLines[lo - 1]?.words || '';
      }

      if (nextLyric !== activeLyricText) {
        activeLyricText = nextLyric;
        lyricSlotIndex = 1 - lyricSlotIndex;
        if (!warmup) {
          renderLyricSlot(lyricSlotIndex, activeLyricText, settings);
        } else {
          lyricSlotTexts[lyricSlotIndex] = activeLyricText;
        }
        lyricTargetMix = lyricSlotIndex;
      }

      if (!warmup && lyricSlotTexts[lyricSlotIndex] !== activeLyricText) {
        renderLyricSlot(lyricSlotIndex, activeLyricText, settings);
      }

      const lyricStep = dt <= 0 ? 1 : dt / 0.42;
      if (lyricMix < lyricTargetMix) lyricMix = Math.min(lyricTargetMix, lyricMix + lyricStep);
      else if (lyricMix > lyricTargetMix) lyricMix = Math.max(lyricTargetMix, lyricMix - lyricStep);

      return {
        surfaceColor: currentSurface,
        lyricMix,
        engraveDirty: textureDirty,
        swatchDirty
      };
    }

    function consumeDirty() {
      const wasDirty = textureDirty;
      textureDirty = false;
      return wasDirty;
    }

    function consumeSwatchDirty() {
      const wasDirty = swatchDirty;
      swatchDirty = false;
      return wasDirty;
    }

    function refreshLayout(settings) {
      mainSignature = '';
      renderMainChannel(settings);
      if (activeLyricText) {
        renderLyricSlot(lyricSlotIndex, activeLyricText, settings);
      }
    }

    function injectPreviewMedia(settings) {
      const art = document.createElement('canvas');
      art.width = 256;
      art.height = 256;
      const ctx = art.getContext('2d');
      const bg = ctx.createLinearGradient(0, 0, 256, 256);
      bg.addColorStop(0, '#2a4d7c');
      bg.addColorStop(0.45, '#597ea8');
      bg.addColorStop(0.75, '#c67d5e');
      bg.addColorStop(1, '#2d3a54');
      ctx.fillStyle = bg;
      ctx.fillRect(0, 0, 256, 256);
      const sun = ctx.createRadialGradient(184, 74, 6, 184, 74, 110);
      sun.addColorStop(0, 'rgba(242, 198, 128, 0.96)');
      sun.addColorStop(0.55, 'rgba(208, 102, 86, 0.65)');
      sun.addColorStop(1, 'rgba(36, 56, 92, 0)');
      ctx.fillStyle = sun;
      ctx.fillRect(0, 0, 256, 256);
      const teal = ctx.createRadialGradient(64, 190, 10, 64, 190, 125);
      teal.addColorStop(0, 'rgba(62, 168, 164, 0.85)');
      teal.addColorStop(1, 'rgba(30, 52, 82, 0)');
      ctx.fillStyle = teal;
      ctx.fillRect(0, 0, 256, 256);

      receiveMedia({
        type: 'media',
        version: 1,
        title: 'OBSIDIAN RESONANCE',
        artist: 'KOMPLETE ACOUSTICS',
        album: 'Studio Studies',
        cover: art.toDataURL('image/png'),
        lyrics: [
          '[00:00.00]光影在声波起伏间静静落定',
          '[00:05.50]碎石随低频轻晃投下柔和斜影',
          '[00:11.00]静止中心刻下此刻的回响',
          '[00:16.50]让声音雕琢此刻的空间'
        ].join('\n')
      }, settings);

      receiveMediaPosition({
        type: 'mediaPosition',
        version: 1,
        position: 0.4,
        duration: 24,
        playing: true,
        rate: 1
      });
    }

    return {
      SWATCH_SIZE,
      canvas: outputCanvas,
      swatchData: blendedSwatch,
      receiveMedia,
      receiveMediaPosition,
      refreshLayout,
      injectPreviewMedia,
      step,
      consumeDirty,
      consumeSwatchDirty,
      whenReady: () => pendingArtwork,
      getLastTimestamp: () => lastTimestamp
    };
  }

  window.museObsidianEngraving = Object.freeze({createEngravingSystem});
})();
