// The page's side of the web build's sound (src/Audio.cpp): runs the Cube driver in an AudioWorklet
// (src/web/cube_processor.js), on the browser's audio thread, so the sound doesn't stop while the
// page's main thread is busy (SDL's own web audio runs on the main thread). Linked as a --pre-js, so
// it shares the engine's scope (FS); the worklet's script and wasm are embedded at /cube.
//
// It needs a secure context (https, or http://localhost): a page served over plain http from
// another address, such as a phone testing against a computer on the same network, has no
// AudioWorklet, and Audio.cpp then plays through SDL as before. So it does if the worklet fails.
//
// Audio.cpp's calls (Module.cubeAudio): supported(), open(bank bytes) -> a handle, command(handle,
// id), start(handle), state(handle) (0 loading, 1 playing, -1 failed: fall back), close(handle).
// No SharedArrayBuffer (so no special headers on the server): everything goes over the node's port.
Module.cubeAudio = (() =>
{
    const PROCESSOR = 'cube-driver';
    const TIMEOUT_MS = 20000; // For the worklet to start, and then for each track to load
    const FIRST_SFX = 0x41, FADE_OUT = 0xFD; // Driver.h: tracks below one, fade/stop/mute from the other
    // Browsers start an AudioContext suspended until the user does something: these count (not
    // touchstart, in Chrome), and iOS wants resume() called in the gesture's own handler
    const GESTURES = ['pointerdown', 'pointerup', 'mousedown', 'touchend', 'keydown', 'click'];
    let context = null;
    let moduleLoaded = null; // addModule's promise: a processor can only be registered once
    let nextHandle = 1;
    const players = new Map();

    const log = (text) => (Module.printErr || console.warn)(text);

    function unsupportedReason()
    {
        if (typeof window === 'undefined' || !window.isSecureContext)
        {
            return 'the page is not a secure context (https or localhost)';
        }
        if (typeof AudioWorkletNode !== 'function' || typeof AudioContext !== 'function' ||
            !('audioWorklet' in AudioContext.prototype) || typeof WebAssembly !== 'object')
        {
            return 'the browser has no AudioWorklet';
        }
        return null;
    }

    function resumeOnGesture()
    {
        let armed = false;
        const resume = () =>
        {
            if (context.state !== 'running' && context.state !== 'closed')
            {
                context.resume().then(update, () => {});
            }
        };
        // Listen only while the context isn't running: iOS suspends ("interrupted") it for calls
        // and the like, and it starts again with the next touch
        const update = () =>
        {
            const want = context.state !== 'running' && context.state !== 'closed';
            if (want !== armed)
            {
                armed = want;
                for (const type of GESTURES)
                {
                    (want ? window.addEventListener : window.removeEventListener)(type, resume, {capture: true, passive: true});
                }
            }
        };
        context.addEventListener('statechange', update);
        document.addEventListener('visibilitychange', () =>
        {
            if (document.visibilityState === 'visible')
            {
                resume(); // Allowed without a gesture once the page has had one
            }
        });
        update();
    }

    // The one AudioContext, and the worklet's module added to it
    function loadModule()
    {
        if (!moduleLoaded)
        {
            context = new AudioContext({latencyHint: 'interactive'});
            resumeOnGesture();
            const source = FS.readFile('/cube/cube_worklet.js', {encoding: 'utf8'});
            const url = URL.createObjectURL(new Blob([source], {type: 'text/javascript'}));
            moduleLoaded = context.audioWorklet.addModule(url).finally(() => URL.revokeObjectURL(url));
        }
        return moduleLoaded;
    }

    function teardown(player)
    {
        clearTimeout(player.timer);
        if (player.node)
        {
            player.node.disconnect();
            player.node.port.postMessage({type: 'close'});
            player.node.port.close();
            player.node = null;
        }
    }

    function fail(player, why)
    {
        if (player.state < 0)
        {
            return; // Already failed, or closed
        }
        log(`Sound on the audio thread failed (${why}): playing on the page's main thread instead`);
        player.state = -1;
        teardown(player);
    }

    function open(bank)
    {
        const handle = nextHandle++;
        const player = {state: 0, node: null, queue: [], started: false, timer: 0};
        players.set(handle, player);
        player.timer = setTimeout(() => fail(player, 'it did not start in time'), TIMEOUT_MS);
        let wasm;
        try
        {
            wasm = FS.readFile('/cube/cube_worklet.wasm').slice().buffer;
        }
        catch (error)
        {
            fail(player, 'its files are missing');
            return handle;
        }
        // (Through a promise, so anything loadModule throws ends here as a failure)
        Promise.resolve().then(loadModule).then(() =>
        {
            if (player.state !== 0)
            {
                return; // Closed or failed meanwhile
            }
            // Throws if the module loaded but registered nothing (some Safari versions resolve
            // addModule when the module's script threw)
            const node = new AudioWorkletNode(context, PROCESSOR, {numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2]});
            player.node = node;
            node.onprocessorerror = () => fail(player, 'the driver stopped with an error');
            node.port.onmessage = ({data}) =>
            {
                if (data.type === 'progress' && player.state === 0)
                {
                    clearTimeout(player.timer);
                    player.timer = setTimeout(() => fail(player, 'it stopped loading'), TIMEOUT_MS);
                }
                else if (data.type === 'ready')
                {
                    clearTimeout(player.timer);
                    if (player.state === 0)
                    {
                        player.state = 1;
                        log(`Cube audio on the browser's audio thread at ${context.sampleRate} Hz`);
                        // The music (and stops and fades) asked for while it loaded, in order; not
                        // the sound effects, which would come late, nor the level ($FC)
                        for (const id of player.queue)
                        {
                            if (id < FIRST_SFX || id >= FADE_OUT)
                            {
                                node.port.postMessage({type: 'command', id});
                            }
                        }
                        player.queue = [];
                    }
                }
                else if (data.type === 'warning')
                {
                    log(data.text);
                }
                else if (data.type === 'error')
                {
                    fail(player, data.text);
                }
            };
            node.port.postMessage({type: 'init', wasm, bank}, [wasm, bank]);
            if (player.started)
            {
                node.connect(context.destination);
            }
        }).catch((error) => fail(player, String(error && error.message || error)));
        return handle;
    }

    function command(handle, id)
    {
        const player = players.get(handle);
        if (!player || player.state < 0)
        {
            return;
        }
        if (player.state === 1)
        {
            player.node.port.postMessage({type: 'command', id});
        }
        else
        {
            player.queue.push(id);
        }
    }

    function start(handle)
    {
        const player = players.get(handle);
        if (player && !player.started)
        {
            player.started = true;
            if (player.node)
            {
                player.node.connect(context.destination);
            }
        }
    }

    function state(handle)
    {
        const player = players.get(handle);
        return player ? player.state : -1;
    }

    function close(handle)
    {
        const player = players.get(handle);
        if (player)
        {
            player.state = -2; // Neither playing nor to fall back
            teardown(player);
            players.delete(handle);
        }
    }

    return {unsupportedReason, open, command, start, state, close};
})();
