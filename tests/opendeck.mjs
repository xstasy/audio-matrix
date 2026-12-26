import { strict as assert } from "node:assert";
import { Duplex } from "node:stream";
import { makePlugin } from "../controllers/opendeck/io.github.xstasy.audiomatrix.sdPlugin/plugin.mjs";

const input = [], output = [], sockets = [];
const handle = makePlugin(msg => output.push(msg), () => {
    const socket = new Duplex({
        read() {},
        write(bytes, _, done) { input.push(JSON.parse(bytes)); done(); }
    });
    sockets.push(socket);
    return socket;
});

const settings = {id: "bus.game.gain"};
handle({event: "willAppear", context: "dial", payload: {controller: "Encoder", settings}});
sockets[0].emit("connect");
assert.deepEqual(input.pop(), {op: "watch", id: settings.id});
handle({event: "dialRotate", context: "dial", payload: {ticks: -2}});
assert.deepEqual(input.pop(), {op: "step", ticks: -2, id: settings.id});
sockets[0].push(JSON.stringify({id: settings.id, label: "Game", text: "-6 dB", available: true,
                                value: -60, min: -600, max: 0}) + "\n");
await new Promise(resolve => setImmediate(resolve));
assert.deepEqual(output.at(-1).payload, {title: "Game", value: "-6 dB", indicator: 90});
handle({event: "willDisappear", context: "dial"});
assert(sockets[0].destroyed);
handle({event: "dialRotate", context: "dial", payload: {ticks: 5}});
assert.equal(input.length, 0);
handle({event: "willAppear", context: "key", payload: {controller: "Keypad", settings: {id: "mic.mute"}}});
sockets[1].emit("connect");
handle({event: "keyDown", context: "key"});
handle({event: "keyUp", context: "key"});
assert.deepEqual(input, [{op: "watch", id: "mic.mute"}, {op: "trigger", id: "mic.mute"}]);
sockets[1].push('{"available":true,"id":"mic.mute","label":"Mic","active":true,"text":"On"}\n');
await new Promise(resolve => setImmediate(resolve));
assert.equal(output.at(-1).payload.state, 1);
handle({event: "willDisappear", context: "key"});
