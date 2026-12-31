(() => {
  const RADIAL_SIZE = 128;
  const ANGULAR_SIZE = 64;
  const FIXED_DT = 1 / 120;

  function clamp(value, min, max) {
    return Math.max(min, Math.min(max, value));
  }

  function softCompress(value) {
    if (value <= 0) return 0;
    if (value <= 0.65) return value;
    const excess = value - 0.65;
    return 0.65 + 0.35 * (excess / (0.35 + excess));
  }

  function createAudioField() {
    const radialWave = new Float32Array(RADIAL_SIZE);
    const radialSwell = new Float32Array(RADIAL_SIZE);
    const radialColor = new Float32Array(RADIAL_SIZE);
    const radialGlint = new Float32Array(RADIAL_SIZE);
    const radialScratch = new Float32Array(RADIAL_SIZE);
    const radialTex = new Uint8Array(RADIAL_SIZE * 4);

    const specBandRaw = new Float32Array(RADIAL_SIZE);
    const specBandCoupled = new Float32Array(RADIAL_SIZE);
    const specInstant = new Float32Array(RADIAL_SIZE);
    const specLevel = new Float32Array(RADIAL_SIZE);
    const specPrev = new Float32Array(RADIAL_SIZE);
    const specOnset = new Float32Array(RADIAL_SIZE);

    const wavePulse = new Float32Array(RADIAL_SIZE);
    const wavePulseScratch = new Float32Array(RADIAL_SIZE);

    const radialSpecTex = new Uint8Array(RADIAL_SIZE * 4);

    const angularSmooth = new Float32Array(ANGULAR_SIZE);
    const angularColor = new Float32Array(ANGULAR_SIZE);
    const angularFlux = new Float32Array(ANGULAR_SIZE);
    const angularTemp = new Float32Array(ANGULAR_SIZE);
    const angularTex = new Uint8Array(ANGULAR_SIZE * 4);

    const previewBands = new Float32Array(128);

    let streamId = null;
    let rawBands = [];
    let rawBeatPulse = 0;
    let rawOnsetPulse = 0;
    let audioReceivedAt = -Infinity;
    let audioPendingStamp = false;

    let accumulator = 0;
    let wavePhase = 0;
    let tumblePhase = 0;
    let bassSmooth = 0;
    let midSmooth = 0;
    let highSmooth = 0;
    let beatSmooth = 0;
    let onsetSmooth = 0;
    let energySmooth = 0;
    let prevBass = 0;
    let prevHigh = 0;

    function resetState() {
      radialWave.fill(0);
      radialSwell.fill(0);
      radialColor.fill(0);
      radialGlint.fill(0);
      specInstant.fill(0);
      specLevel.fill(0);
      specPrev.fill(0);
      specOnset.fill(0);
      wavePulse.fill(0);
      angularSmooth.fill(0);
      angularColor.fill(0);
      angularFlux.fill(0);
      bassSmooth = 0;
      midSmooth = 0;
      highSmooth = 0;
      beatSmooth = 0;
      onsetSmooth = 0;
      energySmooth = 0;
      prevBass = 0;
      prevHigh = 0;
      accumulator = 0;
    }

    function receiveAudio(data) {
      if (streamId !== data.streamId) {
        streamId = data.streamId;
      }
      rawBands = Array.isArray(data.bands) ? data.bands : [];
      rawBeatPulse = Number.isFinite(data.beatPulse) ? clamp(data.beatPulse, 0, 1) : 0;
      rawOnsetPulse = Number.isFinite(data.onsetPulse) ? clamp(data.onsetPulse, 0, 1) : 0;
      audioPendingStamp = true;
    }

    function synthesizePreview(timestamp) {
      const bpm = 108;
      const beatTime = timestamp * (bpm / 60);
      const beatFrac = beatTime - Math.floor(beatTime);
      const barIndex = Math.floor(beatTime / 4);
      const beatInBar = Math.floor(beatTime) % 4;

      const kick = Math.exp(-beatFrac * 8.0) * (beatInBar === 0 || beatInBar === 2 ? 1.0 : 0.72);
      const subPulse = 0.28 + 0.72 * Math.pow(Math.max(0, Math.sin(timestamp * 1.15 + 0.4)), 2);
      const snareFrac = (beatTime + 0.5) - Math.floor(beatTime + 0.5);
      const snare = (beatInBar === 1 || beatInBar === 3) ? Math.exp(-snareFrac * 12.0) * 0.85 : 0;
      const hatFrac = (beatTime * 2) - Math.floor(beatTime * 2);
      const hat = Math.exp(-hatFrac * 18.0) * 0.65;
      const arpFrac = (beatTime * 4) - Math.floor(beatTime * 4);
      const arpHit = Math.exp(-arpFrac * 11.5);
      const arpCenter = 0.32 + 0.36 * (0.5 + 0.5 * Math.sin(Math.floor(beatTime * 4) * 1.13 + barIndex * 0.6));

      const chordCenter = 0.22 + 0.18 * Math.sin(timestamp * 0.45 + barIndex * 0.7);
      const vocalCenter = 0.46 + 0.14 * Math.cos(timestamp * 0.82);

      for (let i = 0; i < previewBands.length; i++) {
        const u = i / (previewBands.length - 1);
        const lowBell = Math.exp(-Math.pow((u - 0.05) / 0.09, 2)) * (0.20 + 0.80 * kick) * subPulse;
        const bassHarm = Math.exp(-Math.pow((u - 0.16) / 0.07, 2)) * (0.14 + 0.56 * kick);
        const midChord = Math.exp(-Math.pow((u - chordCenter) / 0.09, 2)) * (0.22 + 0.46 * Math.max(0, Math.sin(timestamp * 1.9 + u * 11)));
        const vocalFormant = Math.exp(-Math.pow((u - vocalCenter) / 0.08, 2)) * (0.14 + 0.50 * Math.max(0, Math.sin(timestamp * 2.4 - u * 10)));
        const arpSpike = Math.exp(-Math.pow((u - arpCenter) / 0.045, 2)) * arpHit * 0.72;
        const snareBody = Math.exp(-Math.pow((u - 0.58) / 0.10, 2)) * snare * 0.76;
        const hatPeak = Math.exp(-Math.pow((u - 0.82) / 0.08, 2)) * (0.10 + 0.76 * hat);
        const airShimmer = Math.exp(-Math.pow((u - 0.94) / 0.06, 2)) * (0.06 + 0.50 * hat * (0.5 + 0.5 * Math.sin(timestamp * 5.3 + u * 24)));
        previewBands[i] = clamp(lowBell + bassHarm + midChord + vocalFormant + arpSpike + snareBody + hatPeak + airShimmer, 0, 1);
      }

      return {
        bands: previewBands,
        beatPulse: clamp(kick * 0.92, 0, 1),
        onsetPulse: clamp(Math.max(kick * 0.85, snare * 0.92, hat * 0.74, arpHit * 0.58), 0, 1)
      };
    }

    function updateRadialSpectrum(activeBands, hasAudio, dt, settings, decay) {
      const bandCount = clamp(Math.round(Number(settings.radialBands) || 96), 32, RADIAL_SIZE);
      const n = activeBands.length;
      const onsetDecay = Math.exp(-dt / 0.065);

      for (let b = 0; b < bandCount; b++) {
        let target = 0;
        if (hasAudio && n > 0) {
          const u0 = b / bandCount;
          const u1 = (b + 1) / bandCount;
          const f0 = Math.pow(u0, 1.18) * n;
          const f1 = Math.pow(u1, 1.18) * n;
          const tilt = 0.86 + 0.38 * ((b + 0.5) / bandCount);

          if (f1 - f0 >= 1.0) {
            const lo = Math.min(n - 1, Math.floor(f0));
            const hi = Math.max(lo + 1, Math.min(n, Math.ceil(f1)));
            let peak = 0;
            let sum = 0;
            for (let j = lo; j < hi; j++) {
              const v = softCompress((Number(activeBands[j]) || 0) * settings.gain * tilt);
              if (v > peak) peak = v;
              sum += v;
            }
            const avg = sum / Math.max(1, hi - lo);
            target = peak * 0.68 + avg * 0.32;
          } else {
            const center = clamp((f0 + f1) * 0.5, 0, n - 1);
            const i0 = Math.floor(center);
            const i1 = Math.min(n - 1, i0 + 1);
            const frac = center - i0;
            const rawVal = (Number(activeBands[i0]) || 0) * (1 - frac) + (Number(activeBands[i1]) || 0) * frac;
            target = softCompress(rawVal * settings.gain * tilt);
          }
        }
        specBandRaw[b] = target;
      }

      const coupleWeight = bandCount <= 64 ? 0.10 : (bandCount <= 96 ? 0.13 : 0.15);
      const centerWeight = 1.0 - coupleWeight * 2.0;
      for (let b = 0; b < bandCount; b++) {
        const prev = specBandRaw[Math.max(0, b - 1)];
        const curr = specBandRaw[b];
        const next = specBandRaw[Math.min(bandCount - 1, b + 1)];
        specBandCoupled[b] = curr * centerWeight + (prev + next) * coupleWeight;
      }

      const snapBias = bandCount <= 64 ? 0.38 : (bandCount <= 96 ? 0.16 : 0.0);

      for (let i = 0; i < RADIAL_SIZE; i++) {
        const pos = ((i + 0.5) / RADIAL_SIZE) * bandCount - 0.5;
        const b0 = clamp(Math.floor(pos), 0, bandCount - 1);
        const b1 = clamp(b0 + 1, 0, bandCount - 1);
        let frac = clamp(pos - b0, 0, 1);
        if (snapBias > 0) {
          const sharp = frac * frac * (3 - 2 * frac);
          frac = frac * (1 - snapBias) + sharp * snapBias;
        }
        const target = specBandCoupled[b0] * (1 - frac) + specBandCoupled[b1] * frac;

        specInstant[i] = target;
        specLevel[i] = Math.max(target, specLevel[i] * decay);

        const rise = clamp(Math.max(0, target - specPrev[i]) * 3.1, 0, 1);
        specPrev[i] = specPrev[i] * 0.72 + target * 0.28;
        specOnset[i] = Math.max(rise, specOnset[i] * onsetDecay);
      }
    }

    function stepRadial(dt, settings, bassTarget, midTarget, highTarget, accentTarget, onsetTarget, hasAudio) {
      const breath = settings.idleBreath;
      const travelSpeed = (0.56 + 0.34 * bassSmooth + 0.24 * beatSmooth) * (hasAudio ? 1.0 : 0.44);
      wavePhase += dt * (2.2 + 2.4 * bassSmooth + 1.8 * beatSmooth) * (hasAudio ? 1.0 : 0.50 + 0.40 * breath);
      tumblePhase += dt * (0.75 + 1.25 * energySmooth + 1.15 * highSmooth) * (hasAudio ? 1.0 : 0.40 + 0.35 * breath);

      const shift = travelSpeed * dt * (RADIAL_SIZE * 0.94);
      const waveDecay = Math.exp(-dt * 0.24);
      const swellDecay = Math.exp(-dt * 0.22);
      const glintDecay = Math.exp(-dt * 0.65);

      for (let i = RADIAL_SIZE - 1; i >= 1; i--) {
        const src = Math.max(0, i - shift);
        const i0 = Math.floor(src);
        const i1 = Math.min(RADIAL_SIZE - 1, i0 + 1);
        const f = src - i0;

        radialScratch[i] = (radialWave[i0] * (1 - f) + radialWave[i1] * f) * waveDecay;
        wavePulseScratch[i] = (wavePulse[i0] * (1 - f) + wavePulse[i1] * f) * waveDecay;
      }

      const idleCarrier = Math.sin(wavePhase * 1.25) * 0.38 * breath;
      const bassWave = Math.sin(wavePhase * 1.8) * (0.45 + 0.55 * bassTarget) + accentTarget * 0.75;
      radialScratch[0] = clamp(hasAudio ? (bassWave * 0.90 + idleCarrier * 0.20) : idleCarrier, -1, 1);

      const idlePulse = Math.max(0, Math.sin(wavePhase * 0.95)) * 0.24 * breath;
      const beatWaveIn = clamp(bassTarget * 0.55 + accentTarget * 1.05 + onsetTarget * 0.45, 0, 1.25);
      wavePulseScratch[0] = hasAudio ? beatWaveIn : idlePulse;

      for (let i = 1; i < RADIAL_SIZE - 1; i++) {
        radialWave[i] = radialScratch[i] * 0.76 + (radialScratch[i - 1] + radialScratch[i + 1]) * 0.12;
        wavePulse[i] = wavePulseScratch[i] * 0.76 + (wavePulseScratch[i - 1] + wavePulseScratch[i + 1]) * 0.12;
      }
      radialWave[0] = radialScratch[0];
      radialWave[RADIAL_SIZE - 1] = radialScratch[RADIAL_SIZE - 1] * 0.94;
      wavePulse[0] = wavePulseScratch[0];
      wavePulse[RADIAL_SIZE - 1] = wavePulseScratch[RADIAL_SIZE - 1] * 0.92;

      for (let i = RADIAL_SIZE - 1; i >= 1; i--) {
        const src = Math.max(0, i - shift * 0.94);
        const i0 = Math.floor(src);
        const i1 = Math.min(RADIAL_SIZE - 1, i0 + 1);
        const f = src - i0;
        radialSwell[i] = (radialSwell[i0] * (1 - f) + radialSwell[i1] * f) * swellDecay;
        radialColor[i] = (radialColor[i0] * (1 - f) + radialColor[i1] * f) * swellDecay;
        radialGlint[i] = (radialGlint[i0] * (1 - f) + radialGlint[i1] * f) * glintDecay;
      }

      radialSwell[0] = clamp(bassTarget * 0.85 + accentTarget * 0.60 + (hasAudio ? 0.15 : 0.18 * breath), 0, 1);
      radialColor[0] = clamp(midTarget * 0.82 + bassTarget * 0.32 + (hasAudio ? 0.14 : 0.16 * breath), 0, 1);
      radialGlint[0] = clamp(highTarget * 0.78 + onsetTarget * 0.70 + (hasAudio ? 0.10 : 0.08 * breath), 0, 1);
    }

    function packTextures(hasAudio, breath) {
      for (let i = 0; i < RADIAL_SIZE; i++) {
        const o = i * 4;
        radialTex[o] = clamp(Math.round((radialWave[i] * 0.5 + 0.5) * 255), 0, 255);
        radialTex[o + 1] = clamp(Math.round(radialSwell[i] * 255), 0, 255);
        radialTex[o + 2] = clamp(Math.round(radialColor[i] * 255), 0, 255);
        radialTex[o + 3] = clamp(Math.round(radialGlint[i] * 255), 0, 255);

        const idleWave = hasAudio ? 0 : Math.max(0, Math.sin(wavePhase * 0.85 - i * 0.14)) * 0.20 * breath;
        radialSpecTex[o] = clamp(Math.round(clamp(specInstant[i] + idleWave, 0, 1) * 255), 0, 255);
        radialSpecTex[o + 1] = clamp(Math.round(clamp(specOnset[i] + idleWave * 0.5, 0, 1) * 255), 0, 255);
        radialSpecTex[o + 2] = clamp(Math.round(clamp(specLevel[i] + idleWave, 0, 1) * 255), 0, 255);
        radialSpecTex[o + 3] = clamp(Math.round(clamp(wavePulse[i], 0, 1) * 255), 0, 255);
      }

      for (let i = 0; i < ANGULAR_SIZE; i++) {
        const o = i * 4;
        angularTex[o] = clamp(Math.round(angularSmooth[i] * 255), 0, 255);
        angularTex[o + 1] = clamp(Math.round(angularColor[i] * 255), 0, 255);
        angularTex[o + 2] = clamp(Math.round(angularFlux[i] * 255), 0, 255);
        angularTex[o + 3] = 255;
      }
    }

    function step(timestamp, delta, settings, preview, silent, offline) {
      if (audioPendingStamp) {
        audioReceivedAt = timestamp;
        audioPendingStamp = false;
      }

      let activeBands = rawBands;
      let beatIn = rawBeatPulse;
      let onsetIn = rawOnsetPulse;

      if (preview && !silent) {
        const synth = synthesizePreview(timestamp);
        activeBands = synth.bands;
        beatIn = synth.beatPulse;
        onsetIn = synth.onsetPulse;
      } else if (!preview && !offline && activeBands.length && timestamp - audioReceivedAt >= 0.55) {
        rawBands = [];
        activeBands = [];
        beatIn = 0;
        onsetIn = 0;
      }

      const fresh = (preview && !silent) || offline || (timestamp - audioReceivedAt < 0.55);
      const hasAudio = fresh && activeBands.length > 0;
      const dt = clamp(Number(delta) || 0, 0, 0.1);
      const releaseSec = Math.max(0.04, settings.releaseMs / 1000);
      const decay = Math.exp(-dt / releaseSec);
      const slowDecay = Math.exp(-dt / Math.max(0.28, releaseSec * 2.2));
      const fastDecay = Math.exp(-dt / 0.11);

      let bassSum = 0;
      let bassCount = 0;
      let midSum = 0;
      let midCount = 0;
      let highSum = 0;
      let highCount = 0;

      if (hasAudio) {
        const n = activeBands.length;
        const bassEnd = Math.max(2, Math.floor(n * 0.18));
        const midEnd = Math.max(bassEnd + 2, Math.floor(n * 0.62));
        for (let i = 0; i < n; i++) {
          const val = softCompress((Number(activeBands[i]) || 0) * settings.gain);
          if (i < bassEnd) {
            bassSum += val;
            bassCount++;
          } else if (i < midEnd) {
            midSum += val;
            midCount++;
          } else {
            highSum += val;
            highCount++;
          }
        }
      }

      const bassRaw = bassCount ? bassSum / bassCount : 0;
      const midRaw = midCount ? midSum / midCount : 0;
      const highRaw = highCount ? highSum / highCount : 0;

      const bassFlux = Math.max(0, bassRaw - prevBass) * 2.2;
      const highFlux = Math.max(0, highRaw - prevHigh) * 2.4;
      prevBass = prevBass * 0.74 + bassRaw * 0.26;
      prevHigh = prevHigh * 0.70 + highRaw * 0.30;

      const accentRaw = clamp(Math.max(beatIn, bassFlux), 0, 1);
      const onsetRaw = clamp(Math.max(onsetIn, highFlux, bassFlux * 0.55), 0, 1);

      bassSmooth = Math.max(bassRaw, bassSmooth * decay);
      midSmooth = Math.max(midRaw, midSmooth * decay);
      highSmooth = Math.max(highRaw, highSmooth * decay);
      beatSmooth = Math.max(accentRaw, beatSmooth * Math.exp(-dt / 0.16));
      onsetSmooth = Math.max(onsetRaw, onsetSmooth * fastDecay);
      energySmooth = energySmooth * Math.exp(-dt / 0.26) + (bassRaw * 0.45 + midRaw * 0.35 + highRaw * 0.2) * (1 - Math.exp(-dt / 0.26));

      updateRadialSpectrum(activeBands, hasAudio, dt, settings, decay);

      const half = ANGULAR_SIZE / 2;
      for (let i = 0; i < half; i++) {
        let target = 0;
        if (hasAudio) {
          const u0 = i / half;
          const u1 = (i + 1) / half;
          const n = activeBands.length;
          const lo = Math.floor(Math.pow(u0, 1.15) * n);
          const hi = Math.max(lo + 1, Math.min(n, Math.ceil(Math.pow(u1, 1.15) * n)));
          let peak = 0;
          for (let j = lo; j < hi; j++) {
            const v = softCompress((Number(activeBands[j]) || 0) * settings.gain);
            if (v > peak) peak = v;
          }
          target = peak;
        }
        angularTemp[i] = target;
        angularTemp[ANGULAR_SIZE - 1 - i] = target;
      }

      for (let pass = 0; pass < 2; pass++) {
        for (let i = 0; i < ANGULAR_SIZE; i++) {
          const prev = angularTemp[(i - 1 + ANGULAR_SIZE) % ANGULAR_SIZE];
          const curr = angularTemp[i];
          const next = angularTemp[(i + 1) % ANGULAR_SIZE];
          angularSmooth[i] = Math.max(curr * 0.5 + (prev + next) * 0.25, angularSmooth[i] * decay);
        }
      }

      for (let i = 0; i < ANGULAR_SIZE; i++) {
        const val = angularSmooth[i];
        angularColor[i] = Math.max(val, angularColor[i] * slowDecay);
        const flux = Math.max(0, angularTemp[i] - angularColor[i] * 0.72);
        angularFlux[i] = Math.max(flux * 1.2, angularFlux[i] * fastDecay);
      }

      accumulator = Math.min(accumulator + dt, FIXED_DT * 8);
      if (dt === 0 && accumulator === 0) {
        stepRadial(FIXED_DT, settings, bassSmooth, midSmooth, highSmooth, beatSmooth, onsetSmooth, hasAudio);
      } else {
        while (accumulator >= FIXED_DT) {
          stepRadial(FIXED_DT, settings, bassSmooth, midSmooth, highSmooth, beatSmooth, onsetSmooth, hasAudio);
          accumulator -= FIXED_DT;
        }
      }

      packTextures(hasAudio, settings.idleBreath);

      return {
        hasAudio,
        bass: bassSmooth,
        mid: midSmooth,
        high: highSmooth,
        beat: beatSmooth,
        onset: onsetSmooth,
        energy: energySmooth,
        wavePhase,
        tumblePhase
      };
    }

    return {
      RADIAL_SIZE,
      ANGULAR_SIZE,
      radialTex,
      radialSpecTex,
      angularTex,
      receiveAudio,
      resetState,
      step
    };
  }

  window.museObsidianAudio = Object.freeze({createAudioField});
})();
