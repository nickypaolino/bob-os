/**
 * BOB OS — Unified WebMIDI + SysEx (F0 7D 42 4F <cmd> ... F7) Transport.
 *
 * Implements standard 7-to-8 bit MIDI packing (148 B BushPatch -> 170 B,
 * 7 B URCHIN -> 8 B), auto-detection of M-VAVE FM-1 / BOB OS MIDI ports,
 * and immediate CC 20-23 macro mirroring for live hardware control.
 */

import {
    BUSH_PATCH_SIZE,
    URCHIN_SIZE,
    encodeBushPatch,
    decodeBushPatch,
    encodeUrchin,
    decodeUrchin,
} from './bush-codec.js';

export const SYSEX_HEADER = [0xF0, 0x7D, 0x42, 0x4F]; /* F0 7D 'B' 'O' */
export const SYSEX_CMD = {
    BUSH_PATCH: 0x01,
    BUSH_POKE:  0x02,
    BUSH_REQ:   0x03,
    URCHIN:     0x04,
};

/* Offsets in BushPatch that alias BOB OS hardware home knobs CC 20-23 */
const MACRO_OFFSET_TO_CC = new Map([
    [3,  20], /* osc[0].pos      -> CC 20 (K1 MORPH)  */
    [5,  21], /* osc[0].warp_amt -> CC 21 (K2 WARP)   */
    [42, 22], /* flt_cut         -> CC 22 (K3 CUTOFF) */
    [37, 23], /* sub_lvl         -> CC 23 (K4 SUB)    */
]);

const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);

/**
 * Pack 8-bit bytes into 7-bit MIDI-safe bytes.
 * Each group of up to 7 bytes becomes [msbByte, b0&7F, ..., bk&7F].
 * 148 B -> 170 B; 7 B -> 8 B.
 */
export function pack7bit(bytes) {
    const src = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    const fullGroups = Math.floor(src.length / 7);
    const rem = src.length % 7;
    const out = new Uint8Array(fullGroups * 8 + (rem > 0 ? rem + 1 : 0));
    let si = 0;
    let di = 0;
    while (si < src.length) {
        const n = Math.min(7, src.length - si);
        let msb = 0;
        const msbPos = di++;
        for (let k = 0; k < n; k++) {
            const v = src[si++];
            if (v & 0x80) msb |= (1 << k);
            out[di++] = v & 0x7F;
        }
        out[msbPos] = msb;
    }
    return out;
}

/**
 * Unpack 7-bit MIDI-safe bytes back to 8-bit bytes.
 */
export function unpack7bit(packed, expectedLen = null) {
    const src = packed instanceof Uint8Array ? packed : new Uint8Array(packed);
    const tmp = [];
    let si = 0;
    while (si < src.length) {
        const msb = src[si++] & 0x7F;
        const n = Math.min(7, src.length - si);
        for (let k = 0; k < n; k++) {
            const lo = src[si++] & 0x7F;
            const hi = (msb & (1 << k)) ? 0x80 : 0;
            tmp.push(lo | hi);
        }
    }
    const len = expectedLen !== null ? Math.min(expectedLen, tmp.length) : tmp.length;
    return Uint8Array.from(tmp.slice(0, len));
}

function isPreferredPort(name = '') {
    const s = name.toLowerCase();
    return s.includes('m-vave') || s.includes('mvave') || s.includes('fm-1') ||
           s.includes('fm1') || s.includes('bob') || s.includes('sinco');
}

export class BobTransport {
    constructor(opts = {}) {
        this.access = null;
        this.input = null;
        this.output = null;
        this.sysexEnabled = false;
        this.channel = clamp(opts.channel ?? 0, 0, 15);
        this.onStatus = opts.onStatus || (() => {});
        this.onPatchReceived = opts.onPatchReceived || (() => {});
        this.onUrchinReceived = opts.onUrchinReceived || (() => {});
        this.onMidiMessage = opts.onMidiMessage || (() => {});
        this._pendingReq = null;
        this._boundOnMessage = (ev) => this._handleMessage(ev);
    }

    get connected() {
        return Boolean(this.output);
    }

    get status() {
        return {
            connected: this.connected,
            sysex: this.sysexEnabled,
            inputName: this.input?.name || null,
            outputName: this.output?.name || null,
            ports: this.listPorts(),
        };
    }

    listPorts() {
        if (!this.access) return { inputs: [], outputs: [] };
        return {
            inputs: Array.from(this.access.inputs.values()).map((p) => ({
                id: p.id, name: p.name || 'MIDI In', manufacturer: p.manufacturer || '',
            })),
            outputs: Array.from(this.access.outputs.values()).map((p) => ({
                id: p.id, name: p.name || 'MIDI Out', manufacturer: p.manufacturer || '',
            })),
        };
    }

    async connect() {
        if (typeof navigator === 'undefined' || typeof navigator.requestMIDIAccess !== 'function') {
            this.onStatus({ ...this.status, error: 'WebMIDI not supported in this browser' });
            return false;
        }
        try {
            this.access = await navigator.requestMIDIAccess({ sysex: true });
            this.sysexEnabled = true;
        } catch {
            try {
                this.access = await navigator.requestMIDIAccess({ sysex: false });
                this.sysexEnabled = false;
            } catch (err) {
                this.onStatus({ ...this.status, error: err?.message || 'MIDI permission denied' });
                return false;
            }
        }

        this.access.onstatechange = () => {
            this._autoSelectPorts();
            this.onStatus(this.status);
        };

        this._autoSelectPorts();
        this.onStatus(this.status);
        return this.connected;
    }

    _autoSelectPorts() {
        if (!this.access) return;
        const outs = Array.from(this.access.outputs.values());
        const ins = Array.from(this.access.inputs.values());

        const bestOut = outs.find((p) => isPreferredPort(p.name)) || outs[0] || null;
        const bestIn = ins.find((p) => isPreferredPort(p.name)) || ins[0] || null;
        this.selectPorts(bestIn?.id || null, bestOut?.id || null);
    }

    selectPorts(inId, outId) {
        if (this.input) {
            this.input.onmidimessage = null;
        }
        this.input = (this.access && inId) ? (this.access.inputs.get(inId) || null) : null;
        this.output = (this.access && outId) ? (this.access.outputs.get(outId) || null) : null;
        if (this.input) {
            this.input.onmidimessage = this._boundOnMessage;
        }
        this.onStatus(this.status);
    }

    disconnect() {
        if (this.input) this.input.onmidimessage = null;
        this.input = null;
        this.output = null;
        if (this._pendingReq) {
            clearTimeout(this._pendingReq.timer);
            this._pendingReq.reject(new Error('Disconnected'));
            this._pendingReq = null;
        }
        this.onStatus(this.status);
    }

    _sendRaw(bytes) {
        if (!this.output) return false;
        try {
            this.output.send(bytes);
            return true;
        } catch {
            return false;
        }
    }

    _sendSysEx(cmd, payload = []) {
        if (!this.output || !this.sysexEnabled) return false;
        const msg = new Uint8Array(SYSEX_HEADER.length + 1 + payload.length + 1);
        msg.set(SYSEX_HEADER, 0);
        msg[4] = cmd & 0x7F;
        if (payload.length) msg.set(payload, 5);
        msg[msg.length - 1] = 0xF7;
        return this._sendRaw(msg);
    }

    sendNote(on, note, vel = 100, ch = this.channel) {
        const status = (on ? 0x90 : 0x80) | (ch & 0x0F);
        return this._sendRaw([status, clamp(Math.round(note), 0, 127), clamp(Math.round(vel), 0, 127)]);
    }

    sendCC(cc, val, ch = this.channel) {
        const status = 0xB0 | (ch & 0x0F);
        return this._sendRaw([status, clamp(Math.round(cc), 0, 127), clamp(Math.round(val), 0, 127)]);
    }

    sendPC(prog, ch = this.channel) {
        const status = 0xC0 | (ch & 0x0F);
        return this._sendRaw([status, clamp(Math.round(prog), 0, 127)]);
    }

    sendPanic(ch = this.channel) {
        this.sendCC(120, 0, ch); /* All Sound Off */
        this.sendCC(123, 0, ch); /* All Notes Off */
        return true;
    }

    /**
     * Mirror BUSH's 4 home macros (MORPH/WARP/CUTOFF/SUB) to MIDI CC 20-23
     * so BOB OS hardware updates live even without SysEx support.
     */
    syncMacroCCs(patch, ch = this.channel) {
        if (!patch || !this.output) return false;
        const to127 = (pct) => clamp(Math.round((clamp(pct ?? 0, 0, 100) * 127) / 100), 0, 127);
        this.sendCC(20, to127(patch.osc?.[0]?.pos ?? 0), ch);
        this.sendCC(21, to127(patch.osc?.[0]?.warp_amt ?? 0), ch);
        this.sendCC(22, to127(patch.flt_cut ?? 100), ch);
        this.sendCC(23, to127(patch.sub_lvl ?? 0), ch);
        return true;
    }

    sendBushPatch(patch, ch = this.channel) {
        const raw = patch instanceof Uint8Array ? patch : encodeBushPatch(patch);
        const packed = pack7bit(raw);
        const sysexSent = this._sendSysEx(SYSEX_CMD.BUSH_PATCH, packed);
        if (!(patch instanceof Uint8Array)) {
            this.syncMacroCCs(patch, ch);
        }
        return sysexSent;
    }

    pokeBushParam(offset, val, ch = this.channel) {
        const off = clamp(Math.round(offset), 0, BUSH_PATCH_SIZE - 1);
        const byteVal = Math.round(val) & 0xFF;
        const payload = [
            (off >> 7) & 0x7F,
            off & 0x7F,
            (byteVal >> 7) & 0x01,
            byteVal & 0x7F,
        ];
        const sysexSent = this._sendSysEx(SYSEX_CMD.BUSH_POKE, payload);

        const macroCC = MACRO_OFFSET_TO_CC.get(off);
        if (macroCC !== undefined) {
            const ccVal = clamp(Math.round((clamp(val, 0, 100) * 127) / 100), 0, 127);
            this.sendCC(macroCC, ccVal, ch);
        }
        return sysexSent;
    }

    requestBushPatch(timeoutMs = 2000) {
        return new Promise((resolve, reject) => {
            if (!this.output || !this.sysexEnabled) {
                reject(new Error('SysEx transport not connected'));
                return;
            }
            if (this._pendingReq) {
                clearTimeout(this._pendingReq.timer);
                this._pendingReq.reject(new Error('Superseded by new patch request'));
            }
            const timer = setTimeout(() => {
                this._pendingReq = null;
                reject(new Error('Timed out waiting for BOB OS SysEx patch reply'));
            }, timeoutMs);
            this._pendingReq = { resolve, reject, timer };
            this._sendSysEx(SYSEX_CMD.BUSH_REQ, []);
        });
    }

    sendUrchin(u) {
        const raw = u instanceof Uint8Array ? u : encodeUrchin(u);
        const packed = pack7bit(raw);
        return this._sendSysEx(SYSEX_CMD.URCHIN, packed);
    }

    _handleMessage(ev) {
        const data = ev?.data;
        if (!data || data.length === 0) return;
        this.onMidiMessage(data);

        /* Check BOB OS SysEx framing: F0 7D 42 4F <cmd> ... F7 */
        if (
            data.length >= 6 &&
            data[0] === 0xF0 &&
            data[1] === 0x7D &&
            data[2] === 0x42 &&
            data[3] === 0x4F &&
            data[data.length - 1] === 0xF7
        ) {
            const cmd = data[4];
            const payload = data.subarray(5, data.length - 1);

            if (cmd === SYSEX_CMD.BUSH_PATCH) {
                const raw = unpack7bit(payload, BUSH_PATCH_SIZE);
                const patch = decodeBushPatch(raw);
                if (this._pendingReq) {
                    clearTimeout(this._pendingReq.timer);
                    const { resolve } = this._pendingReq;
                    this._pendingReq = null;
                    resolve(patch);
                }
                this.onPatchReceived(patch, raw);
            } else if (cmd === SYSEX_CMD.URCHIN) {
                const raw = unpack7bit(payload, URCHIN_SIZE);
                const urchin = decodeUrchin(raw);
                this.onUrchinReceived(urchin, raw);
            }
        }
    }
}
