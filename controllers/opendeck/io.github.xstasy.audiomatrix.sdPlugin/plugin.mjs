// OpenAction host on loopback. Mixer traffic stays on the per-user local socket.
import net from "node:net";
import { pathToFileURL } from "node:url";
import { createInterface } from "node:readline";

export function makePlugin(send, connect) {
    const controls = new Map();

    function hide(context) {
        const entry = controls.get(context);
        controls.delete(context);
        clearTimeout(entry?.retry);
        entry?.socket?.destroy();
    }

    function render(entry, state) {
        const {context, encoder, id} = entry;
        const title = !id ? "Set ID" : !state ? "Offline" : state.available ? state.label : "Missing";
        const value = state?.text ?? "";
        if (encoder) {
            const level = state?.max > state?.min
                ? Math.round(100 * (state.value - state.min) / (state.max - state.min))
                : state?.active ? 100 : 0;
            send({event: "setFeedback", context, payload: {title, value, indicator: level}});
        } else {
            const active = state?.active ? 1 : 0;
            send({event: "setState", context, payload: {state: active}});
            send({event: "setTitle", context, payload: {
                title: title.slice(0, 11) + (value ? "\n" + value : ""), target: 0, state: active
            }});
        }
    }

    function watch(entry) {
        if (!entry.id) return render(entry);
        const socket = entry.socket = connect();
        const current = () => controls.get(entry.context) === entry && socket === entry.socket;
        socket.on("connect", () => socket.write(JSON.stringify({op: "watch", id: entry.id}) + "\n"));
        socket.on("error", () => socket.destroy());
        createInterface({input: socket}).on("line", line => {
            if (!current()) return;
            let state;
            try { state = JSON.parse(line); } catch { return; }
            if (state.id === entry.id) render(entry, state);
        });
        socket.on("close", () => {
            if (!current()) return;
            render(entry);
            entry.retry = setTimeout(() => watch(entry), 1500);
        });
    }

    return ({event, context, payload = {}}) => {
        if (event === "willDisappear") return hide(context);
        if (event === "willAppear" || event === "didReceiveSettings") {
            const previous = controls.get(context);
            if (event !== "willAppear" && !previous) return;
            hide(context);
            const encoder = payload.controller ? payload.controller === "Encoder" : previous?.encoder;
            const entry = {context, encoder, id: payload.settings?.id?.trim() || ""};
            controls.set(context, entry);
            if (encoder) send({event: "setFeedbackLayout", context, payload: {layout: "$B1"}});
            return watch(entry);
        }
        const entry = controls.get(context);
        if (!entry?.id || !entry.socket?.writable || entry.socket.connecting) return;
        const {id} = entry;
        if (event === "dialRotate")
            entry.socket.write(JSON.stringify({op: "step", id, ticks: payload.ticks}) + "\n");
        else if (["keyDown", "dialDown", "touchTap"].includes(event))
            entry.socket.write(JSON.stringify({op: "trigger", id}) + "\n");
    };
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href === import.meta.url) {
    const arg = key => process.argv[process.argv.indexOf("-" + key) + 1];
    const host = new WebSocket("ws://127.0.0.1:" + Number(arg("port")));
    const send = msg => host.readyState === WebSocket.OPEN && host.send(JSON.stringify(msg));
    const mixer = process.env.XDG_RUNTIME_DIR + "/audio-matrix-controls";
    const handle = makePlugin(send, () => net.createConnection(mixer));
    host.onopen = () => send({event: arg("registerEvent"), uuid: arg("pluginUUID")});
    host.onmessage = ({data}) => handle(JSON.parse(data));
    host.onclose = () => process.exit(0);
}
