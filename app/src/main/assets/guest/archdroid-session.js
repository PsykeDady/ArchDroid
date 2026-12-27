// ArchDroid: KWin script loaded by archdroid-session. Reports the open windows every few seconds
// and puts reopened windows back where they were. Lines of tab-separated fields:
//   app pid x y width height maximizeMode minimized fullScreen desktop active outputWidth outputHeight caption
const SERVICE = "it.archdroid.Session";
let pending = [], placed = [], last = null;

function app(w) { return String(w.desktopFileName || w.resourceClass || ""); }
function wanted(w) { return w && w.normalWindow && !w.skipTaskbar && !w.transient && !w.deleted && app(w) !== ""; }

function line(w) {
    const g = w.frameGeometry, o = w.output ? w.output.geometry : {width: 0, height: 0};
    return [app(w), w.pid, Math.round(g.x), Math.round(g.y), Math.round(g.width), Math.round(g.height), w.maximizeMode,
        w.minimized ? 1 : 0, w.fullScreen ? 1 : 0, w.onAllDesktops || !w.desktops.length ? "*" : w.desktops[0].id,
        w === workspace.activeWindow ? 1 : 0, Math.round(o.width), Math.round(o.height), String(w.caption)]
        .map(v => String(v).replace(/[\t\n]/g, " ")).join("\t");
}

function report() {
    const text = workspace.stackingOrder.filter(wanted).map(line).join("\n");
    const state = pending.length + "\n" + text;
    if (state === last) return;
    last = state;
    callDBus(SERVICE, "/Session", SERVICE, "Update", pending.length, text);
}

function place(w, p) {
    const o = w.output ? w.output.geometry : null;
    const desktop = workspace.desktops.filter(d => d.id === p.desktop)[0];
    if (desktop) w.desktops = [desktop];
    if (p.maximize) w.setMaximize((p.maximize & 1) !== 0, (p.maximize & 2) !== 0);
    else if (o && !p.fullScreen) {
        const width = Math.min(p.width, o.width), height = Math.min(p.height, o.height);
        w.frameGeometry = {
            x: Math.max(o.x, Math.min(p.x, o.x + o.width - width)), y: Math.max(o.y, Math.min(p.y, o.y + o.height - height)),
            width: width, height: height};
    }
    if (p.minimized) w.minimized = true;
}

function finish() { // same order as before, then the window that was in use
    placed.sort((a, b) => a.p.order - b.p.order).forEach(e => { if (!e.w.deleted) workspace.raiseWindow(e.w); });
    const active = placed.filter(e => e.p.active && !e.w.deleted && !e.w.minimized)[0];
    if (active) workspace.activeWindow = active.w;
    placed = [];
}

function added(w) {
    if (!pending.length || !wanted(w)) return;
    const same = pending.filter(p => p.app === app(w));
    if (!same.length) return;
    const p = same.filter(q => q.caption === String(w.caption))[0] || same[0];
    pending.splice(pending.indexOf(p), 1);
    place(w, p);
    placed.push({w: w, p: p});
    if (!pending.length) finish();
}

const timer = new QTimer();
timer.interval = 4000;
timer.timeout.connect(report);
workspace.windowAdded.connect(added);
// The service launches the programs only after this answer, so no window is missed.
callDBus(SERVICE, "/Session", SERVICE, "Pending", text => {
    pending = String(text).split("\n").filter(l => l !== "").map((l, order) => {
        const f = l.split("\t");
        return {order: order, app: f[0], x: +f[2], y: +f[3], width: +f[4], height: +f[5], maximize: +f[6], minimized: f[7] === "1",
            fullScreen: f[8] === "1", desktop: f[9], active: f[10] === "1", caption: f.slice(13).join("\t")};
    });
    timer.start();
});
