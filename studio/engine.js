// This entire function is registered as an AudioWorklet module. Keep its
// dependencies local so the studio also works from disk with no web server.
function installInstrument() {
    const chunk = 8192;
    class Strata extends AudioWorkletProcessor {
        constructor({ processorOptions: { module, values, bpm } }) {
            super();
            // libc requests a seed at reactor startup. It is unused by the
            // instrument, whose oscillators and noise use deterministic seeds.
            const unsupported = () => 52;
            const e = (this.dsp = new WebAssembly.Instance(module, {
                wasi_snapshot_preview1: {
                    fd_close: unsupported,
                    fd_seek: unsupported,
                    fd_write: unsupported,
                    random_get: unsupported,
                },
            }).exports);
            e._initialize();
            this.delay = e.prepare(sampleRate);
            this.left = new Float32Array(e.memory.buffer, e.left(), 2048);
            this.right = new Float32Array(e.memory.buffer, e.right(), 2048);
            this.values = new Float32Array(e.memory.buffer, e.values(), values.length);
            this.values.set(values);
            e.load();
            e.tempo(bpm);
            this.events = [];
            this.cursor = 0;
            this.index = 0;
            this.sequence = 0;
            this.recording = false;
            this.tailL = new Float32Array(384);
            this.tailR = new Float32Array(384);
            this.fade = this.tailL.length;
            this.port.onmessage = ({ data }) => this.command(data);
            this.port.postMessage({ type: 'ready', delay: this.delay });
        }

        command(m) {
            const e = this.dsp;
            switch (m.type) {
                case 'midi':
                    this.midi(m.status, m.a, m.b);
                    break;
                case 'tempo':
                    e.tempo(m.value);
                    break;
                case 'set':
                    e.set(m.id, m.value);
                    if (this.recording) this.port.postMessage({ ...m, type: 'edit', frame: this.written });
                    break;
                case 'patch':
                    this.values.set(m.values);
                    e.load();
                    if (this.recording) this.port.postMessage({ ...m, type: 'edit', frame: this.written });
                    break;
                case 'start':
                    this.stop();
                    e.sync(0);
                    this.events = m.events;
                    this.index = this.cursor = 0;
                    this.sequence = m.sequence;
                    break;
                case 'stop':
                    this.stop();
                    break;
                case 'retire': {
                    // Eight milliseconds at 48 kHz. Cache the end of the outgoing
                    // patch before clearing the history, pedal and effect buffers.
                    // Linear crossfade bounds the sum even for correlated signals.
                    const n = this.tailL.length;
                    e.render(n);
                    for (let i = 0; i < n; i++) {
                        const k = this.fade + i;
                        const w = Math.min(1, k / n);
                        this.tailL[i] = w * this.left[i] + (k < n ? (1 - w) * this.tailL[k] : 0);
                        this.tailR[i] = w * this.right[i] + (k < n ? (1 - w) * this.tailR[k] : 0);
                    }
                    this.fade = 0;
                    e.reset();
                    break;
                }
                case 'panic':
                    this.fade = this.tailL.length;
                    this.stop(120);
                    e.reset();
                    break;
                case 'record':
                    if (!this.events.length || this.index === this.events.length) e.sync(0);
                    this.written = this.offset = 0;
                    this.recording = true;
                    this.audio = new Float32Array(2 * chunk);
                    break;
                case 'finish':
                    this.finish();
                    break;
            }
        }

        midi(status, a, b) {
            this.dsp.midi(status, a, b);
            if (this.recording) {
                this.port.postMessage({ type: 'event', frame: this.written, status, a, b });
            }
        }

        stop(control = 123) {
            this.dsp.release();
            this.events = [];
            if (this.recording) this.port.postMessage({ type: 'release', frame: this.written, control });
        }

        finish() {
            if (!this.recording) return;
            if (this.offset) this.sendAudio();
            this.recording = false;
            this.port.postMessage({ type: 'finished', frames: this.written });
        }

        sendAudio() {
            const pcm = this.audio;
            this.port.postMessage({ type: 'audio', pcm, length: this.offset }, [pcm.buffer]);
            this.offset = 0;
            this.audio = new Float32Array(2 * chunk);
        }

        process(inputs, outputs) {
            const l = outputs[0][0],
                r = outputs[0][1];
            let start = 0;
            while (start < l.length) {
                while (this.index < this.events.length && this.events[this.index].frame <= this.cursor) {
                    const { status, a, b } = this.events[this.index++];
                    this.midi(status, a, b);
                    this.port.postMessage({ type: 'key', status, a, b, sequence: this.sequence });
                    if (this.index === this.events.length) {
                        this.port.postMessage({ type: 'end', sequence: this.sequence });
                    }
                }
                const until =
                    this.index < this.events.length ? this.events[this.index].frame - this.cursor : 2048;
                const n = Math.min(2048, l.length - start, until);
                this.dsp.render(n);
                for (let i = 0; i < n; ++i) {
                    if (this.fade < this.tailL.length) {
                        const k = this.fade++;
                        const w = k / this.tailL.length;
                        this.left[i] = this.left[i] * w + this.tailL[k] * (1 - w);
                        this.right[i] = this.right[i] * w + this.tailR[k] * (1 - w);
                    }
                    l[start + i] = this.left[i];
                    r[start + i] = this.right[i];
                    if (this.recording) {
                        this.audio[2 * this.offset] = this.left[i];
                        this.audio[2 * this.offset + 1] = this.right[i];
                        this.written++;
                        if (++this.offset === chunk) this.sendAudio();
                        if (this.written >= sampleRate * 600) this.finish();
                    }
                }
                start += n;
                this.cursor += n;
            }
            return true;
        }
    }
    registerProcessor('strata', Strata);
}

// 24-bit PCM. TPDF dither is confined to this last quantization stage.
function wavFile(take) {
    const bytes = 6 * take.frames;
    const header = new DataView(new ArrayBuffer(44));
    const text = (at, s) => [...s].forEach((c, i) => header.setUint8(at + i, c.charCodeAt(0)));
    const u16 = (at, v) => header.setUint16(at, v, true);
    const u32 = (at, v) => header.setUint32(at, v, true);
    text(0, 'RIFF');
    u32(4, 36 + bytes);
    text(8, 'WAVEfmt ');
    u32(16, 16);
    u16(20, 1);
    u16(22, 2);
    u32(24, take.rate);
    u32(28, take.rate * 6);
    u16(32, 6);
    u16(34, 24);
    text(36, 'data');
    u32(40, bytes);
    let seed = 2026;
    const rand = () => (seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296;
    const chunks = [header];
    for (const { pcm, length } of take.audio) {
        const out = new Uint8Array(6 * length);
        for (let j = 0; j < length * 2; ++j) {
            const sample = Math.max(
                -8388608,
                Math.min(8388607, Math.round(pcm[j] * 8388608 + rand() - rand())),
            );
            out[3 * j] = sample;
            out[3 * j + 1] = sample >> 8;
            out[3 * j + 2] = sample >> 16;
        }
        chunks.push(out);
    }
    return new Blob(chunks, { type: 'audio/wav' });
}

// MIDI format 0 at 960 ticks per quarter. Tempo is held during capture.
function midiFile(take) {
    const track = [],
        tempo = Math.round(60000000 / take.bpm);
    track.push(0, 255, 81, 3, tempo >> 16, tempo >> 8, tempo);
    let last = 0;
    function delta(frame) {
        const tick = Math.round((frame * take.bpm * 16) / take.rate);
        let d = tick - last;
        const bytes = [d & 127];
        while ((d >>= 7)) bytes.unshift(128 | (d & 127));
        track.push(...bytes);
        last = tick;
    }
    const channels = new Set(
        take.events.filter((e) => (e.status & 240) === 144 && e.b > 0).map((e) => e.status & 15),
    );
    if (!channels.size) channels.add(0);
    // Use the Strata NRPN page for edits made with the controls. A standard
    // MIDI file keeps these moves editable in a sequencer. Deselect after
    // each edit so later data-entry messages cannot move the wrong control.
    function edit(frame, id, value) {
        const data = Math.round(value * 16383);
        for (const ch of channels) {
            delta(frame);
            const c = 176 + ch;
            track.push(
                c,
                99,
                83,
                0,
                c,
                98,
                id,
                0,
                c,
                6,
                data >> 7,
                0,
                c,
                38,
                data & 127,
                0,
                c,
                99,
                127,
                0,
                c,
                98,
                127,
            );
        }
    }
    // Explicit note ends keep a clip editable in hosts that discard CC123
    // or do not close unmatched notes at the end of a MIDI track.
    const held = new Uint16Array(16 * 128);
    function closeNotes(frame) {
        for (const ch of channels) {
            for (let pitch = 0; pitch < 128; pitch++) {
                const i = ch * 128 + pitch;
                while (held[i]) {
                    delta(frame);
                    track.push(128 + ch, pitch, 0);
                    --held[i];
                }
            }
        }
    }
    for (const event of take.events) {
        if (event.type === 'release') {
            closeNotes(event.frame);
            for (const ch of channels) {
                delta(event.frame);
                track.push(176 + ch, 64, 0, 0, 176 + ch, event.control, 0);
            }
            continue;
        }
        if (event.type === 'edit') {
            if (event.values) event.values.forEach((v, i) => edit(event.frame, i, v));
            else edit(event.frame, event.id, event.value);
            continue;
        }
        const op = event.status & 240;
        const key = (event.status & 15) * 128 + event.a;
        if (op === 144 && event.b > 0) ++held[key];
        else if ((op === 128 || op === 144) && held[key]) --held[key];
        delta(event.frame);
        track.push(event.status, event.a);
        if (![192, 208].includes(event.status & 240)) track.push(event.b);
    }
    closeNotes(take.frames);
    delta(take.frames);
    for (const ch of channels) track.push(176 + ch, 64, 0, 0, 176 + ch, 69, 0, 0, 176 + ch, 123, 0, 0);
    track.push(255, 47, 0);
    const n = track.length;
    const head = [
        77,
        84,
        104,
        100,
        0,
        0,
        0,
        6,
        0,
        0,
        0,
        1,
        3,
        192,
        77,
        84,
        114,
        107,
        n >> 24,
        n >> 16,
        n >> 8,
        n,
    ];
    return new Blob([new Uint8Array(head), new Uint8Array(track)], { type: 'audio/midi' });
}
