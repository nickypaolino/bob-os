/**
 * BOB OS — Polyphonic (6-voice) WebAudio Preview Synth for BUSH & URCHIN,
 * with real-time AnalyserNode metering and 44.1 kHz 16-bit stereo WAV export.
 */

import {
    FX_TIME_BEATS,
    bushSanitize,
    createInitBushPatch,
    sampleBushWave,
} from './bush-codec.js';

const MAX_VOICES = 6;
const HARMONICS = 32;

const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
const midiToHz = (note) => 440 * Math.pow(2, (note - 69) / 12);
const envTime = (val0_100, minSec = 0.002, maxSec = 4.0) =>
    minSec * Math.pow(maxSec / minSec, clamp(val0_100 ?? 0, 0, 100) / 100);
const cutoffToHz = (cut0_100) => 35 * Math.pow(18000 / 35, clamp(cut0_100 ?? 100, 0, 100) / 100);

function makeSoftClipCurve(drive01 = 0.2) {
    const n = 512;
    const curve = new Float32Array(n);
    const k = 1 + clamp(drive01, 0, 1) * 14;
    const norm = Math.tanh(k);
    for (let i = 0; i < n; i++) {
        const x = (i * 2) / (n - 1) - 1;
        curve[i] = Math.tanh(x * k) / norm;
    }
    return curve;
}

function buildPeriodicWave(ctx, cache, bank, pos, warpMode, warpAmt) {
    const pq = Math.round(clamp(pos, 0, 100) / 2) * 2;
    const wq = Math.round(clamp(warpAmt, 0, 100) / 2) * 2;
    const key = `${bank}:${pq}:${warpMode}:${wq}`;
    if (cache && cache.has(key)) return cache.get(key);

    const N = 128;
    const samples = new Float32Array(N);
    let mean = 0;
    for (let i = 0; i < N; i++) {
        samples[i] = sampleBushWave(bank, pq / 100, warpMode, wq / 100, i / N);
        mean += samples[i];
    }
    mean /= N;

    const real = new Float32Array(HARMONICS + 1);
    const imag = new Float32Array(HARMONICS + 1);
    for (let h = 1; h <= HARMONICS; h++) {
        let re = 0, im = 0;
        const w = (2 * Math.PI * h) / N;
        for (let n = 0; n < N; n++) {
            const s = samples[n] - mean;
            re += s * Math.cos(w * n);
            im -= s * Math.sin(w * n);
        }
        /* Gentle Lanczos sigma rolloff to avoid Gibbs ringing */
        const sinc = h === 0 ? 1 : Math.sin((Math.PI * h) / HARMONICS) / ((Math.PI * h) / HARMONICS);
        real[h] = (2 * re / N) * sinc;
        imag[h] = (2 * im / N) * sinc;
    }
    const wave = ctx.createPeriodicWave(real, imag, { disableNormalization: false });
    if (cache) {
        if (cache.size > 96) cache.clear();
        cache.set(key, wave);
    }
    return wave;
}

function createNoiseBuffer(ctx, color = 0) {
    const len = ctx.sampleRate * 2;
    const buf = ctx.createBuffer(1, len, ctx.sampleRate);
    const d = buf.getChannelData(0);
    let b0 = 0, b1 = 0, b2 = 0, brown = 0, prev = 0, hold = 0;
    for (let i = 0; i < len; i++) {
        const w = Math.random() * 2 - 1;
        if (color === 1) { /* PINK */
            b0 = 0.997 * b0 + w * 0.029;
            b1 = 0.985 * b1 + w * 0.032;
            b2 = 0.950 * b2 + w * 0.048;
            d[i] = clamp((b0 + b1 + b2 + w * 0.18) * 1.4, -1, 1);
        } else if (color === 2) { /* BROWN */
            brown = clamp((brown + 0.04 * w) * 0.992, -1, 1);
            d[i] = brown * 2.2;
        } else if (color === 3) { /* BLUE */
            d[i] = clamp((w - prev) * 0.7, -1, 1);
            prev = w;
        } else if (color >= 4) { /* CRUSH / RADIO / SID */
            if (i % (color === 6 ? 12 : 6) === 0) hold = Math.round(w * 4) / 4;
            d[i] = hold;
        } else { /* WHITE */
            d[i] = w;
        }
    }
    return buf;
}

function createReverbImpulse(ctx, seconds = 1.8, decay = 2.6) {
    const len = Math.floor(ctx.sampleRate * seconds);
    const buf = ctx.createBuffer(2, len, ctx.sampleRate);
    for (let ch = 0; ch < 2; ch++) {
        const d = buf.getChannelData(ch);
        let lp = 0;
        for (let i = 0; i < len; i++) {
            const env = Math.pow(1 - i / len, decay);
            const n = (Math.random() * 2 - 1) * env;
            lp = lp * 0.55 + n * 0.45;
            d[i] = lp;
        }
    }
    return buf;
}

function mapBiquadType(fltType) {
    switch (fltType) {
    case 2: case 12: case 13: return 'bandpass';
    case 3: return 'highpass';
    case 8: return 'notch';
    case 9: case 11: return 'peaking';
    default: return 'lowpass';
    }
}

function subOscType(shape) {
    switch (shape) {
    case 1: return 'triangle';
    case 2: case 4: case 5: return 'square';
    case 3: return 'sawtooth';
    default: return 'sine';
    }
}

/* ---- Pure-JS 16-bit Stereo PCM WAV Encoder ---- */

export function encodeStereoWavBlob(left, right, sampleRate = 44100) {
    const numFrames = left.length;
    const dataBytes = numFrames * 4; /* 2 ch * 2 bytes */
    const buf = new ArrayBuffer(44 + dataBytes);
    const dv = new DataView(buf);
    const writeStr = (off, s) => { for (let i = 0; i < s.length; i++) dv.setUint8(off + i, s.charCodeAt(i)); };

    writeStr(0, 'RIFF');
    dv.setUint32(4, 36 + dataBytes, true);
    writeStr(8, 'WAVE');
    writeStr(12, 'fmt ');
    dv.setUint32(16, 16, true);
    dv.setUint16(20, 1, true);          /* PCM */
    dv.setUint16(22, 2, true);          /* Stereo */
    dv.setUint32(24, sampleRate, true);
    dv.setUint32(28, sampleRate * 4, true);
    dv.setUint16(32, 4, true);
    dv.setUint16(34, 16, true);
    writeStr(36, 'data');
    dv.setUint32(40, dataBytes, true);

    let off = 44;
    for (let i = 0; i < numFrames; i++) {
        const l = clamp(left[i], -1, 1);
        const r = clamp(right[i], -1, 1);
        dv.setInt16(off, l < 0 ? l * 0x8000 : l * 0x7FFF, true);
        dv.setInt16(off + 2, r < 0 ? r * 0x8000 : r * 0x7FFF, true);
        off += 4;
    }
    return new Blob([buf], { type: 'audio/wav' });
}

/* ---- Main Synth Class ---- */

export class BobPreviewAudio {
    constructor(opts = {}) {
        this.bpm = opts.bpm || 120;
        this.ctx = null;
        this.masterGain = null;
        this.clipper = null;
        this.analyser = null;
        this.dryBus = null;
        this.delayIn = null;
        this.delayL = null;
        this.delayR = null;
        this.delayFb = null;
        this.delayTone = null;
        this.delayWet = null;
        this.reverbIn = null;
        this.reverbWet = null;

        this.waveCache = new Map();
        this.noiseBuffers = new Map();
        this.voices = new Map(); /* note -> voice handle */
        this.voiceOrder = [];
        this.patch = createInitBushPatch();
        this.fx = { echo: 16, time: 3, verb: 24, lofi: 0 };
        this.mode = 'bush';
        this.volume = 0.78;
        this._meterBuf = null;
    }

    ensureContext() {
        if (this.ctx) {
            if (this.ctx.state === 'suspended') this.ctx.resume().catch(() => {});
            return this.ctx;
        }
        const AudioCtx = globalThis.AudioContext || globalThis.webkitAudioContext;
        if (!AudioCtx) throw new Error('WebAudio API not available');
        const ctx = new AudioCtx();
        this.ctx = ctx;

        this._buildMasterGraph(ctx);
        this._applyFx(this.fx);
        return ctx;
    }

    _buildMasterGraph(ctx, targetDest = null) {
        const dest = targetDest || ctx.destination;

        const dryBus = ctx.createGain();
        dryBus.gain.value = 1.0;

        /* Stereo Ping-Pong-ish Delay with LOFI tone filter */
        const delayIn = ctx.createGain();
        const delayL = ctx.createDelay(2.5);
        const delayR = ctx.createDelay(2.5);
        const delayFb = ctx.createGain();
        const delayTone = ctx.createBiquadFilter();
        delayTone.type = 'lowpass';
        delayTone.frequency.value = 9000;
        const delayWet = ctx.createGain();
        const delayMerger = ctx.createChannelMerger(2);

        delayIn.connect(delayL);
        delayL.connect(delayTone);
        delayTone.connect(delayR);
        delayR.connect(delayFb);
        delayFb.connect(delayL);
        delayL.connect(delayMerger, 0, 0);
        delayR.connect(delayMerger, 0, 1);
        delayMerger.connect(delayWet);

        /* Algorithmic Convolver Reverb */
        const reverbIn = ctx.createGain();
        const convolver = ctx.createConvolver();
        convolver.buffer = createReverbImpulse(ctx, 1.8, 2.7);
        const reverbWet = ctx.createGain();
        reverbIn.connect(convolver);
        convolver.connect(reverbWet);

        /* Master Soft Clipper -> Master Gain -> Analyser -> Dest */
        const clipper = ctx.createWaveShaper();
        clipper.curve = makeSoftClipCurve(0.18);
        clipper.oversample = '2x';

        const masterGain = ctx.createGain();
        masterGain.gain.value = this.volume;

        dryBus.connect(clipper);
        delayWet.connect(clipper);
        reverbWet.connect(clipper);
        clipper.connect(masterGain);

        if (!targetDest) {
            const analyser = ctx.createAnalyser();
            analyser.fftSize = 256;
            analyser.smoothingTimeConstant = 0.78;
            masterGain.connect(analyser);
            analyser.connect(dest);
            this.analyser = analyser;
            this._meterBuf = new Float32Array(analyser.fftSize);
            this.dryBus = dryBus;
            this.delayIn = delayIn;
            this.delayL = delayL;
            this.delayR = delayR;
            this.delayFb = delayFb;
            this.delayTone = delayTone;
            this.delayWet = delayWet;
            this.reverbIn = reverbIn;
            this.reverbWet = reverbWet;
            this.clipper = clipper;
            this.masterGain = masterGain;
        } else {
            masterGain.connect(dest);
        }

        return { dryBus, delayIn, delayL, delayR, delayFb, delayTone, delayWet, reverbIn, reverbWet, masterGain };
    }

    _applyFx(fx, graph = null) {
        const g = graph || this;
        const ctx = graph ? graph.dryBus.context : this.ctx;
        if (!ctx || !g.delayL) return;
        const now = ctx.currentTime;
        const echo = clamp((fx?.echo ?? 16) / 100, 0, 1);
        const verb = clamp((fx?.verb ?? 24) / 100, 0, 1);
        const tIdx = clamp(Math.round(fx?.time ?? 3), 0, FX_TIME_BEATS.length - 1);
        const beatSec = 60 / this.bpm;
        const dSec = clamp(FX_TIME_BEATS[tIdx] * beatSec, 0.03, 1.8);
        const lofi = fx?.lofi ? 1 : 0;

        g.delayL.delayTime.setValueAtTime(dSec, now);
        g.delayR.delayTime.setValueAtTime(clamp(dSec * 1.04, 0.03, 2.0), now);
        g.delayFb.gain.setValueAtTime(0.18 + echo * 0.45, now);
        g.delayWet.gain.setValueAtTime(echo * 0.55, now);
        g.delayTone.frequency.setValueAtTime(lofi ? 2400 : 10500, now);
        g.reverbWet.gain.setValueAtTime(verb * 0.60, now);
    }

    setMasterVolume(vol01) {
        this.volume = clamp(vol01, 0, 1);
        if (this.masterGain && this.ctx) {
            this.masterGain.gain.setTargetAtTime(this.volume, this.ctx.currentTime, 0.015);
        }
    }

    updatePatch(patch, fx = null, mode = null) {
        if (mode) this.mode = mode;
        if (patch) this.patch = this.mode === 'bush' ? bushSanitize(patch) : patch;
        if (fx) {
            this.fx = { ...this.fx, ...fx };
            this._applyFx(this.fx);
        }
    }

    getLevel() {
        if (!this.analyser || !this._meterBuf) return 0;
        this.analyser.getFloatTimeDomainData(this._meterBuf);
        let sum = 0;
        for (let i = 0; i < this._meterBuf.length; i++) sum += this._meterBuf[i] * this._meterBuf[i];
        return clamp(Math.sqrt(sum / this._meterBuf.length) * 2.2, 0, 1);
    }

    getWaveform(out) {
        if (!this.analyser) return out;
        const buf = out || new Float32Array(this.analyser.fftSize);
        this.analyser.getFloatTimeDomainData(buf);
        return buf;
    }

    noteOn(note, vel = 100, patch = null, fx = null, mode = null) {
        const ctx = this.ensureContext();
        if (mode) this.mode = mode;
        if (patch) this.patch = this.mode === 'bush' ? bushSanitize(patch) : patch;
        if (fx) {
            this.fx = { ...this.fx, ...fx };
            this._applyFx(this.fx);
        }

        /* Retrigger same note or steal oldest voice if at polyphony cap */
        if (this.voices.has(note)) this.noteOff(note, true);
        while (this.voices.size >= MAX_VOICES && this.voiceOrder.length > 0) {
            const oldest = this.voiceOrder.shift();
            if (this.voices.has(oldest)) this.noteOff(oldest, true);
        }

        const graph = {
            dryBus: this.dryBus,
            delayIn: this.delayIn,
            reverbIn: this.reverbIn,
        };
        const voice = this.mode === 'urchin'
            ? this._spawnUrchinVoice(ctx, graph, note, vel, this.patch, ctx.currentTime)
            : this._spawnBushVoice(ctx, graph, note, vel, this.patch, ctx.currentTime, this.waveCache);

        this.voices.set(note, voice);
        this.voiceOrder.push(note);
    }

    noteOff(note, immediate = false) {
        const voice = this.voices.get(note);
        if (!voice || !this.ctx) return;
        this.voices.delete(note);
        const idx = this.voiceOrder.indexOf(note);
        if (idx >= 0) this.voiceOrder.splice(idx, 1);
        voice.release(this.ctx.currentTime, immediate);
    }

    allNotesOff() {
        for (const note of Array.from(this.voices.keys())) {
            this.noteOff(note, true);
        }
    }

    _spawnBushVoice(ctx, graph, note, vel, rawPatch, startTime, waveCache) {
        const p = bushSanitize(rawPatch);
        const velGain = clamp(vel / 127, 0.08, 1.0);
        const baseFreq = midiToHz(note);
        const nodesToStop = [];

        /* Filter & Drive stage */
        const fltIn = ctx.createGain();
        const bypassIn = ctx.createGain();
        const driveNode = ctx.createWaveShaper();
        driveNode.curve = makeSoftClipCurve(p.flt_drv / 100);
        const filter = ctx.createBiquadFilter();
        filter.type = mapBiquadType(p.flt_type);
        const keyShift = p.flt_keytrk ? Math.pow(2, (note - 60) / 12) : 1.0;
        const baseCut = clamp(cutoffToHz(p.flt_cut) * keyShift, 30, 18500);
        filter.frequency.setValueAtTime(baseCut, startTime);
        filter.Q.setValueAtTime(0.7 + (p.flt_res / 100) * 14.0, startTime);
        if (filter.type === 'peaking') filter.gain.setValueAtTime(4 + (p.flt_res / 100) * 12, startTime);

        const fltWet = ctx.createGain();
        const fltDry = ctx.createGain();
        const mix01 = p.flt_mix / 100;
        fltWet.gain.value = mix01;
        fltDry.gain.value = 1.0 - mix01;

        fltIn.connect(driveNode);
        driveNode.connect(filter);
        filter.connect(fltWet);
        fltIn.connect(fltDry);

        /* Amp Envelope (ENV 1 AHDSR) */
        const ampEnv = ctx.createGain();
        const atk = envTime(p.env[0].atk, 0.002, 2.5);
        const hold = p.env[0].hold > 0 ? envTime(p.env[0].hold, 0.001, 1.5) : 0;
        const dec = envTime(p.env[0].dec, 0.005, 3.5);
        const sus = clamp(p.env[0].sus / 100, 0.0001, 1.0);
        const rel = envTime(p.env[0].rel, 0.01, 4.0);
        const peakAmp = 0.34 * velGain;

        ampEnv.gain.setValueAtTime(0.0001, startTime);
        ampEnv.gain.linearRampToValueAtTime(peakAmp, startTime + atk);
        if (hold > 0) ampEnv.gain.setValueAtTime(peakAmp, startTime + atk + hold);
        ampEnv.gain.exponentialRampToValueAtTime(Math.max(0.0001, peakAmp * sus), startTime + atk + hold + dec);

        /* ENV 2 -> Filter Cutoff */
        if (p.flt_env2 !== 0) {
            const e2a = envTime(p.env[1].atk, 0.002, 2.0);
            const e2d = envTime(p.env[1].dec, 0.008, 3.0);
            const e2s = clamp(p.env[1].sus / 100, 0, 1);
            const envDepthHz = baseCut * (p.flt_env2 / 100) * 3.5;
            const peakCut = clamp(baseCut + envDepthHz, 35, 19000);
            const susCut = clamp(baseCut + envDepthHz * e2s, 35, 19000);
            filter.frequency.setValueAtTime(baseCut, startTime);
            filter.frequency.linearRampToValueAtTime(peakCut, startTime + e2a);
            filter.frequency.exponentialRampToValueAtTime(susCut, startTime + e2a + e2d);
        }

        /* LFO 1 -> Filter Cutoff / Pitch subtle modulation if routed in matrix */
        for (let li = 0; li < 2; li++) {
            const l = p.lfo[li];
            const slot = p.mat.find((m) => m.src === (li + 1) && m.dst !== 0 && m.amt !== 0);
            if (!slot) continue;
            const lfoOsc = ctx.createOscillator();
            lfoOsc.type = l.skew < 20 || l.skew > 80 ? 'sawtooth' : 'triangle';
            const hz = 0.08 * Math.pow(35 / 0.08, l.rate / 100);
            lfoOsc.frequency.setValueAtTime(hz, startTime);
            const lfoGain = ctx.createGain();
            if (slot.dst === 13) { /* CUTOFF */
                lfoGain.gain.value = baseCut * (slot.amt / 100) * (l.depth / 100) * 0.75;
                lfoOsc.connect(lfoGain);
                lfoGain.connect(filter.frequency);
            }
            lfoOsc.start(startTime);
            nodesToStop.push(lfoOsc);
        }

        fltWet.connect(ampEnv);
        fltDry.connect(ampEnv);
        bypassIn.connect(ampEnv);

        /* Spawn OSC A & OSC B */
        for (let oi = 0; oi < 2; oi++) {
            const o = p.osc[oi];
            if (o.level <= 0) continue;
            const wave = buildPeriodicWave(ctx, waveCache, o.bank, o.pos, o.warp_mode, o.warp_amt);
            const oscFreq = baseFreq * Math.pow(2, o.oct + o.semi / 12 + o.fine / 1200);
            const uCount = Math.min(4, Math.max(1, o.voices));
            const routeToFlt = (p.flt_route & (1 << oi)) !== 0;
            const oscDest = routeToFlt ? fltIn : bypassIn;

            for (let u = 0; u < uCount; u++) {
                const osc = ctx.createOscillator();
                osc.setPeriodicWave(wave);
                const frac = uCount === 1 ? 0 : (u / (uCount - 1)) * 2 - 1;
                const detCents = frac * (o.detune / 100) * 32;
                osc.frequency.setValueAtTime(oscFreq, startTime);
                osc.detune.setValueAtTime(detCents, startTime);

                const g = ctx.createGain();
                const voiceWeight = (u === 0 || uCount === 1) ? 1.0 : (0.35 + 0.65 * (o.blend / 100));
                g.gain.value = (o.level / 100) * (voiceWeight / Math.sqrt(uCount)) * 0.65;

                const pan = ctx.createStereoPanner();
                const panVal = clamp((o.pan / 50) + frac * (o.width / 100) * 0.65, -1, 1);
                pan.pan.setValueAtTime(panVal, startTime);

                osc.connect(g);
                g.connect(pan);
                pan.connect(oscDest);
                osc.start(startTime);
                nodesToStop.push(osc);
            }
        }

        /* SUB Oscillator */
        if (p.sub_lvl > 0) {
            const subOsc = ctx.createOscillator();
            subOsc.type = subOscType(p.sub_shape);
            subOsc.frequency.setValueAtTime(baseFreq * Math.pow(2, p.sub_oct), startTime);
            const subGain = ctx.createGain();
            subGain.gain.value = (p.sub_lvl / 100) * 0.55;
            subOsc.connect(subGain);
            subGain.connect(p.sub_bus === 0 ? fltIn : bypassIn);
            subOsc.start(startTime);
            nodesToStop.push(subOsc);
        }

        /* NOISE Generator */
        if (p.noise_lvl > 0) {
            let nBuf = this.noiseBuffers.get(p.noise_col);
            if (!nBuf || nBuf.sampleRate !== ctx.sampleRate) {
                nBuf = createNoiseBuffer(ctx, p.noise_col);
                if (ctx === this.ctx) this.noiseBuffers.set(p.noise_col, nBuf);
            }
            const nSrc = ctx.createBufferSource();
            nSrc.buffer = nBuf;
            nSrc.loop = true;
            nSrc.playbackRate.value = 0.25 + (p.noise_pitch / 100) * 1.75;
            const nGain = ctx.createGain();
            nGain.gain.value = (p.noise_lvl / 100) * 0.35;
            nSrc.connect(nGain);
            nGain.connect((p.flt_route & 4) ? fltIn : bypassIn);
            nSrc.start(startTime);
            nodesToStop.push(nSrc);
        }

        ampEnv.connect(graph.dryBus);
        ampEnv.connect(graph.delayIn);
        ampEnv.connect(graph.reverbIn);

        return {
            release(now, immediate = false) {
                const rSec = immediate ? 0.015 : rel;
                try {
                    ampEnv.gain.cancelScheduledValues(now);
                    ampEnv.gain.setValueAtTime(Math.max(0.0001, ampEnv.gain.value), now);
                    ampEnv.gain.exponentialRampToValueAtTime(0.0001, now + rSec);
                    const stopAt = now + rSec + 0.04;
                    for (const n of nodesToStop) {
                        try { n.stop(stopAt); } catch { /* already stopped */ }
                    }
                } catch { /* ignore */ }
            },
        };
    }

    _spawnUrchinVoice(ctx, graph, note, vel, u, startTime) {
        const freq = midiToHz(note);
        const velGain = clamp(vel / 127, 0.1, 1.0);
        const fm = u?.fm || [50, 40, 50, 50, 20];
        const knobs = u?.knobs || [50, 50, 50, 20];
        const ratioMul = [0.5, 1, 1.5, 2, 3, 4, 5, 7][Math.min(7, Math.floor((knobs[0] / 100) * 7.99))];
        const depth01 = clamp(knobs[1] / 100, 0, 1);
        const baseW = clamp(knobs[2] / 100, 0, 1);
        const drive01 = clamp(knobs[3] / 100, 0, 1);

        const carrier = ctx.createOscillator();
        const mod1 = ctx.createOscillator();
        const mod2 = ctx.createOscillator();
        carrier.type = fm[0] > 65 ? 'sawtooth' : (fm[0] < 35 ? 'triangle' : 'sine');
        mod1.type = 'sine';
        mod2.type = 'sine';

        carrier.frequency.setValueAtTime(freq, startTime);
        mod1.frequency.setValueAtTime(freq * ratioMul, startTime);
        mod2.frequency.setValueAtTime(freq * (ratioMul * 2 + (fm[3] - 50) * 0.003), startTime);

        const mod1Gain = ctx.createGain();
        const mod2Gain = ctx.createGain();
        const peakIdx = freq * (0.2 + depth01 * 5.2);
        const snapDec = 0.04 + (1 - fm[1] / 100) * 0.65;

        mod1Gain.gain.setValueAtTime(peakIdx, startTime);
        mod1Gain.gain.exponentialRampToValueAtTime(Math.max(1, peakIdx * 0.18), startTime + snapDec);
        mod2Gain.gain.setValueAtTime(peakIdx * 0.45 * (fm[2] / 100), startTime);
        mod2Gain.gain.exponentialRampToValueAtTime(1, startTime + snapDec * 0.8);

        mod2.connect(mod2Gain);
        mod2Gain.connect(mod1.frequency);
        mod1.connect(mod1Gain);
        mod1Gain.connect(carrier.frequency);

        const flt = ctx.createBiquadFilter();
        flt.type = baseW > 0.56 ? 'highpass' : 'lowpass';
        flt.frequency.setValueAtTime(baseW > 0.56 ? cutoffToHz((baseW - 0.5) * 140) : cutoffToHz(baseW * 180 + 18), startTime);
        flt.Q.setValueAtTime(0.8 + (fm[4] / 100) * 10, startTime);

        const shaper = ctx.createWaveShaper();
        shaper.curve = makeSoftClipCurve(drive01);

        const amp = ctx.createGain();
        amp.gain.setValueAtTime(0.0001, startTime);
        amp.gain.linearRampToValueAtTime(0.32 * velGain, startTime + 0.004);
        amp.gain.exponentialRampToValueAtTime(0.18 * velGain, startTime + 0.35);

        carrier.connect(flt);
        flt.connect(shaper);
        shaper.connect(amp);
        amp.connect(graph.dryBus);
        amp.connect(graph.delayIn);
        amp.connect(graph.reverbIn);

        carrier.start(startTime);
        mod1.start(startTime);
        mod2.start(startTime);

        return {
            release(now, immediate = false) {
                const r = immediate ? 0.015 : 0.28;
                amp.gain.cancelScheduledValues(now);
                amp.gain.setValueAtTime(Math.max(0.0001, amp.gain.value), now);
                amp.gain.exponentialRampToValueAtTime(0.0001, now + r);
                const stopAt = now + r + 0.03;
                try { carrier.stop(stopAt); mod1.stop(stopAt); mod2.stop(stopAt); } catch { /* ignore */ }
            },
        };
    }

    /**
     * Render a single note of a BUSH patch offline to a 44.1 kHz 16-bit stereo WAV Blob.
     */
    async renderNoteToWav(patch, note = 48, durSec = 2.0, fx = null) {
        const sr = 44100;
        const holdSec = clamp(durSec, 0.25, 10.0);
        const relSec = Math.min(2.0, envTime(patch?.env?.[0]?.rel ?? 28, 0.05, 2.0));
        const totalSec = holdSec + relSec + 0.15;
        const totalFrames = Math.ceil(totalSec * sr);

        const OfflineCtx = globalThis.OfflineAudioContext || globalThis.webkitOfflineAudioContext;
        if (!OfflineCtx) {
            throw new Error('OfflineAudioContext not available for WAV export');
        }
        const offCtx = new OfflineCtx(2, totalFrames, sr);
        const graph = this._buildMasterGraph(offCtx, offCtx.destination);
        this._applyFx(fx || this.fx, graph);

        const voice = this._spawnBushVoice(offCtx, graph, note, 112, patch, 0.01, new Map());
        voice.release(holdSec, false);

        const rendered = await offCtx.startRendering();
        return encodeStereoWavBlob(
            rendered.getChannelData(0),
            rendered.getChannelData(1),
            sr
        );
    }
}
