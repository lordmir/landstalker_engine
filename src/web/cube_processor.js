// The Cube audio driver as an AudioWorkletProcessor: the web build's sound, rendered on the
// browser's audio thread, so it keeps playing while the page's main thread is busy (src/Audio.cpp).
// Linked after the Emscripten glue of the cube_worklet build (--extern-post-js), which defines
// createCubeModule(). AudioWorkletGlobalScope has no fetch, importScripts or DOM: the wasm comes in
// over the port, and so does everything else.
//
// From the page (src/web/cube_audio.js), over the node's port:
//   {type: 'init', wasm: ArrayBuffer, bank: ArrayBuffer}   the bank packed by Audio.cpp (PackBank)
//   {type: 'command', id}                                  a driver command, run before the next block
// To the page: {type: 'progress'} as each track loads, {type: 'ready'} once the driver can play,
// {type: 'warning', text}, {type: 'error', text}.
//
// Every track is loaded before 'ready', while nothing plays: parsing a track's YAML can take tens of
// milliseconds (more on a phone, and the first ones before the browser has optimised the wasm),
// and the audio thread renders only a few milliseconds ahead, so a track loaded while music plays
// would cut it out. Meanwhile the page holds the commands (cube_audio.js).
const CUBE_OK = 0;
const CUBE_STOP = 0xFE; // cube_audio_driver/Driver.h
const FIRST_SFX = 0x41; // The first sound effect: below it the tracks

class CubeProcessor extends AudioWorkletProcessor
{
    constructor()
    {
        super();
        this.cube = null;
        this.driver = 0;
        this.pending = [];       // Commands not yet run
        this.closed = false;
        this.port.onmessage = (event) => this.receive(event.data);
    }

    receive(message)
    {
        if (message.type === 'init')
        {
            this.init(message.wasm, message.bank).catch((error) =>
                this.port.postMessage({type: 'error', text: String(error && error.message || error)}));
        }
        else if (message.type === 'command')
        {
            this.pending.push(message.id);
        }
        else if (message.type === 'close')
        {
            this.closed = true;
        }
    }

    // The bank as Audio.cpp packs it: five sections (instruments, parameters, samples, pcm0, pcm1),
    // each a 32-bit little-endian length and its bytes, then a 32-bit track count and, for each
    // track, its command byte, a 32-bit length and its YAML
    static Unpack(buffer)
    {
        const view = new DataView(buffer);
        let at = 0;
        const bytes = () =>
        {
            const length = view.getUint32(at, true);
            const out = new Uint8Array(buffer, at + 4, length);
            at += 4 + length;
            return out;
        };
        const [instruments, parameters, samples, pcm0, pcm1] = [bytes(), bytes(), bytes(), bytes(), bytes()];
        const tracks = [];
        for (let count = view.getUint32((at += 4) - 4, true); count > 0; --count)
        {
            const id = view.getUint8(at++);
            tracks.push([id, bytes()]);
        }
        return {instruments, parameters, samples, pcm0, pcm1, tracks};
    }

    // Copies byte arrays into the wasm heap for one call (the driver copies or parses what it's given)
    withBytes(arrays, call)
    {
        const cube = this.cube;
        const pointers = arrays.map((bytes) =>
        {
            const pointer = cube._malloc(Math.max(1, bytes.length));
            cube.HEAPU8.set(bytes, pointer);
            return pointer;
        });
        try
        {
            return call(...pointers);
        }
        finally
        {
            pointers.forEach((pointer) => cube._free(pointer));
        }
    }

    warn(text)
    {
        this.port.postMessage({type: 'warning', text});
    }

    async init(wasm, packed)
    {
        const bank = CubeProcessor.Unpack(packed);
        this.cube = await createCubeModule({wasmBinary: wasm, print: (text) => this.warn(text), printErr: (text) => this.warn(text)});
        const cube = this.cube;
        const driver = cube._Cube_Create(sampleRate);
        if (!driver)
        {
            throw new Error(`Cannot create Cube audio driver at ${sampleRate} Hz`);
        }
        const {instruments, parameters, samples, pcm0, pcm1} = bank;
        if (this.withBytes([instruments, parameters], (i, p) =>
            cube._Cube_LoadInstruments(driver, i, instruments.length, p, parameters.length)) !== CUBE_OK)
        {
            cube._Cube_Destroy(driver);
            throw new Error('Invalid sound instruments');
        }
        if (samples.length && (!pcm0.length || !pcm1.length || this.withBytes([samples, pcm0, pcm1], (s, a, b) =>
            cube._Cube_LoadSamples(driver, s, samples.length, a, pcm0.length, b, pcm1.length)) !== CUBE_OK))
        {
            this.warn('Invalid PCM bank, playing without samples');
        }
        this.info = cube._malloc(16); // CubeTrackInfo
        for (const [id, yaml] of bank.tracks)
        {
            if (this.withBytes([yaml], (y) => cube._Cube_LoadTrack(driver, id, y, yaml.length, this.info)) !== CUBE_OK)
            {
                this.warn(`Skipping invalid audio command 0x${id.toString(16).toUpperCase().padStart(2, '0')}`);
            }
            this.port.postMessage({type: 'progress'});
        }
        this.left = cube._malloc(128 * 4);
        this.right = cube._malloc(128 * 4);
        this.capacity = 128;
        this.driver = driver;
        this.port.postMessage({type: 'ready'});
    }

    run(id)
    {
        // As Audio::Send: 0 is no command to the driver; a partial archive may be missing a track
        if (id !== 0 && this.cube._Cube_Command(this.driver, id, 0) !== CUBE_OK && id < FIRST_SFX)
        {
            this.cube._Cube_Command(this.driver, CUBE_STOP, 0);
        }
    }


    process(inputs, outputs)
    {
        if (this.closed)
        {
            return false;
        }
        const output = outputs[0];
        const left = output && output[0];
        if (!this.driver || !left)
        {
            return true; // Silent while loading
        }
        for (const id of this.pending)
        {
            this.run(id);
        }
        this.pending.length = 0;
        const cube = this.cube;
        const frames = left.length;
        if (frames > this.capacity)
        {
            cube._free(this.left);
            cube._free(this.right);
            this.left = cube._malloc(frames * 4);
            this.right = cube._malloc(frames * 4);
            this.capacity = frames;
        }
        cube._cube_render_planar(this.driver, this.left, this.right, frames);
        const heap = cube.HEAPF32; // Read again each time: growing the memory replaces the view
        left.set(heap.subarray(this.left >> 2, (this.left >> 2) + frames));
        if (output[1])
        {
            output[1].set(heap.subarray(this.right >> 2, (this.right >> 2) + frames));
        }
        return true;
    }
}

registerProcessor('cube-driver', CubeProcessor);
