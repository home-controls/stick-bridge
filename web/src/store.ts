// State as signals, fed by polling the bridge's JSON API. Pages read the signals; Preact
// re-renders whatever used a signal when it changes.

import {computed, signal} from "@preact/signals";
import {useEffect} from "preact/hooks";
import {route} from "./kit/route";
import type {AuthState, BridgeEvent, Config, History, Radio, Status, UsbState, ZbDevice} from "./types";

export const auth = signal<AuthState | null>(null);
export const status = signal<Status | null>(null);
export const history = signal<History | null>(null);
/** The homepage charts' time range; 15 min uses the per-second history, longer ones the 10-second one. */
export type ChartRange = "15m" | "1h" | "6h" | "24h";
export const RANGES: Record<ChartRange, {secs: number; bucket: number; label: string}> = {
    "15m": {secs: 900, bucket: 10, label: "15 min"},
    "1h": {secs: 3600, bucket: 30, label: "1 h"},
    "6h": {secs: 21600, bucket: 120, label: "6 h"},
    "24h": {secs: 86400, bucket: 600, label: "24 h"},
};
function savedRange(): ChartRange {
    try {
        const v = localStorage.getItem("chartRange");
        if (v && v in RANGES) return v as ChartRange;
    } catch {
        /* private mode */
    }
    return "15m";
}
export const chartRange = signal<ChartRange>(savedRange());
export function setChartRange(r: ChartRange) {
    chartRange.value = r;
    try {
        localStorage.setItem("chartRange", r);
    } catch {
        /* private mode */
    }
    if (r !== "15m") pollHistoryLong().catch(() => undefined); // at once; the timer then keeps to the range's bucket
}
/** 10-second points (firmware 1.0.21+), null until fetched or when the bridge doesn't have them. */
export const historyLong = signal<History | null>(null);
export const events = signal<BridgeEvent[]>([]);
export const devices = signal<ZbDevice[]>([]);
export const config = signal<Config | null>(null);
export const reachable = signal(true);
export const rebootNeeded = signal(false);
export const logText = signal("");
/** GET /api/usb (1.0.23+), polled on the System page and while the Overview shows radios. */
export const usb = signal<UsbState | null>(null);

/** The shown radios other than radio 0 (status lists only shown ones). Empty on a one-stick bridge. */
export const extraRadios = computed<Radio[]>(() => (status.value?.radios ?? []).filter((r) => r.index > 0));

/** Who uses a radio's stick, by its role: "Zigbee2MQTT loses its stick". */
export const ROLE_CLIENT: Record<string, string> = {zigbee: "Zigbee2MQTT", zha: "ZHA", thread: "the border router", zwave: "Z-Wave JS"};

/** A shown radio by index (status.radios is not indexed by radio number any more). */
export const radioAt = (i: number) => (status.value?.radios ?? []).find((r) => r.index === i);

/** The radio the Overview, Devices and Events pages look at: null = all radios. Remembered in the browser. */
function savedPick(): number | null {
    try {
        const v = localStorage.getItem("radioPick");
        if (v !== null && /^[0-3]$/.test(v)) return Number(v);
    } catch {
        /* private mode */
    }
    return null;
}
const radioPickRaw = signal<number | null>(savedPick());
export function setRadioPick(i: number | null) {
    radioPickRaw.value = i;
    try {
        if (i === null) localStorage.removeItem("radioPick");
        else localStorage.setItem("radioPick", String(i));
    } catch {
        /* private mode */
    }
}
/** The picked radio, or null (all) when it isn't shown any more or only radio 1 is shown. */
export const radioPick = computed<number | null>(() => {
    const i = radioPickRaw.value;
    if (i === null || extraRadios.value.length === 0) return null;
    return (status.value?.radios ?? []).some((r) => r.index === i) ? i : null;
});

/** Browser clock time (s) of the bridge's boot, so uptime stamps become wall-clock times. */
export const bootEpoch = signal(0);
export const nowS = () => Date.now() / 1000;
export const atUptime = (up: number) => bootEpoch.value + up;

import {toast} from "./kit/toast";

export type {Toast} from "./kit/toast";
export {toast};

export class ApiError extends Error {
    constructor(
        message: string,
        public status: number,
    ) {
        super(message);
    }
}

export async function api<T = any>(path: string, opts: {method?: string; body?: unknown; raw?: BodyInit} = {}): Promise<T> {
    const method = opts.method || (opts.body !== undefined || opts.raw !== undefined ? "POST" : "GET");
    const headers: Record<string, string> = {};
    if (method !== "GET") headers["X-Bridge"] = "1";
    if (opts.body !== undefined) headers["Content-Type"] = "application/json";
    let r: Response;
    try {
        r = await fetch(path, {
            method,
            headers,
            credentials: "same-origin",
            cache: "no-store",
            body: opts.raw ?? (opts.body !== undefined ? JSON.stringify(opts.body) : undefined),
        });
    } catch {
        reachable.value = false;
        throw new ApiError("The bridge isn't answering", 0);
    }
    reachable.value = true;
    let j: any = null;
    try {
        j = await r.json();
    } catch {
        /* not JSON */
    }
    if (r.status === 401 || (r.status === 403 && j?.error === "setup required")) {
        void loadAuth();
        throw new ApiError(j?.error || "login required", r.status);
    }
    if (!r.ok) throw new ApiError(j?.error || `HTTP ${r.status}`, r.status);
    return j as T;
}

export const post = <T = any>(path: string, body: unknown = {}) => api<T>(path, {method: "POST", body});

let authRetry: ReturnType<typeof setTimeout> | undefined;
export async function loadAuth() {
    try {
        const r = await fetch("/api/state", {credentials: "same-origin", cache: "no-store"});
        if (!r.ok) throw new Error(`HTTP ${r.status}`);
        auth.value = await r.json();
        reachable.value = true;
    } catch {
        reachable.value = false;
        // Nothing polls before the first answer: keep asking, or the page would say "retrying…" for good.
        if (!auth.value) {
            clearTimeout(authRetry);
            authRetry = setTimeout(loadAuth, 3000);
        }
    }
}

// ------------------------------------------------------------------ polling

let evSince = 0;
let logNext = 0;
let logGen = 0; // bumped by every restart of the live log: an answer to a request from before it is dropped
let statusAt = 0; // when the last status came (browser clock, ms)
let lastLong = 0; // when the long history last came
const quiet = () => document.visibilityState === "hidden";

async function pollStatus() {
    const s = await api<Status>("/api/status");
    const prev = status.value;
    const elapsed = (Date.now() - statusAt) / 1000;
    statusAt = Date.now();
    bootEpoch.value = (s.epoch || nowS()) - s.uptime;
    status.value = s;
    // The bridge restarted (watchdog, power, an update) while this tab stayed open. Less uptime than the time that has
    // passed gives it away; less than last time isn't enough, since a tab hidden overnight comes back to a bridge that
    // may have been up again for longer than it had been then.
    if (prev && s.uptime < prev.uptime + elapsed - 30) bridgeRestarted(prev.fw.version !== s.fw.version);
}
/** Everything counted from the bridge's boot starts over: event ids (pollEvents would wait for one above the last it saw),
 *  uptimes in the histories, log positions. Changes that were waiting for a reboot are in. */
function bridgeRestarted(newFirmware: boolean) {
    if (newFirmware) {
        location.reload(); // this page belongs to the old firmware
        return;
    }
    rebootNeeded.value = false;
    resetEvents();
    pollEvents().catch(() => undefined);
    history.value = null;
    historyLong.value = null;
    lastLong = 0;
    resetLog();
}
async function pollHistory() {
    history.value = await api<History>("/api/history");
}
async function pollHistoryLong() {
    const range = chartRange.value;
    const n = Math.ceil(RANGES[range].secs / 10) + 1;
    const h = await api<History>(`/api/history?res=10&n=${n}`);
    if (chartRange.value === range) historyLong.value = h; // an answer for a range left meanwhile would stick until the next bucket
}
async function pollEvents() {
    const r = await api<{events: BridgeEvent[]}>(`/api/events?since=${evSince}`);
    // Two polls can overlap (first load + timer): keep only ids not seen yet.
    const fresh = r.events.filter((e) => e.id > evSince);
    if (fresh.length) {
        evSince = fresh[fresh.length - 1].id;
        events.value = [...events.value, ...fresh].slice(-400);
    }
}
async function pollDevices() {
    const r = await api<{uptime: number; devices: ZbDevice[]}>("/api/devices");
    devices.value = r.devices;
}
function resetLog() {
    logGen++;
    logNext = 0;
    logText.value = "";
}
export async function pollLog(reset = false) {
    if (reset) resetLog();
    const gen = logGen,
        from = logNext;
    const r = await api<{next: number; text: string}>(`/api/log?since=${from}`);
    // Another poll's answer (the timer's, or one from before a reset) already covered this part: adding it would show it twice.
    if (gen !== logGen || from !== logNext) return;
    if (from && r.next < from) logText.value = ""; // bridge rebooted
    logNext = r.next;
    if (r.text) logText.value = (logText.value + r.text).slice(-120000);
}
export async function loadConfig() {
    config.value = await api<Config>("/api/config");
}
export async function pollUsb() {
    try {
        usb.value = await api<UsbState>("/api/usb");
    } catch (e: any) {
        if (e?.status === 404) usb.value = null;
        else throw e;
    }
}

export function resetEvents() {
    evSince = 0;
    events.value = [];
}

/**
 * Runs fn unless its last call is still waiting for the bridge: a slow bridge then gets one request per poller, not a
 * pile of them (the web server has few sockets), and an old answer can't land after a newer one.
 */
function oneAtATime(fn: () => Promise<void> | void): () => void {
    let busy = false;
    return () => {
        if (busy) return;
        busy = true;
        Promise.resolve()
            .then(fn)
            .catch(() => undefined)
            .finally(() => {
                busy = false;
            });
    };
}

/** setInterval for a page's own polls: skipped while the tab is hidden or the last one is still out, like the shared ones. */
export function usePoll(fn: () => Promise<void> | void, ms: number, deps: unknown[] = []) {
    useEffect(() => {
        const call = oneAtATime(fn);
        const run = () => {
            if (!quiet()) call();
        };
        run();
        const t = setInterval(run, ms);
        return () => clearInterval(t);
    }, [ms, ...deps]); // eslint-disable-line react-hooks/exhaustive-deps
}

let started = false;
export function startPolling() {
    if (started) return;
    started = true;
    const every = (ms: number, fn: () => Promise<void> | void, when: () => boolean = () => true) => {
        const call = oneAtATime(fn);
        const run = () => {
            if (auth.value?.authed && !quiet() && when()) call();
        };
        run();
        setInterval(run, ms);
    };
    // Status every 2 s where its numbers are on screen (Overview, System); elsewhere only the header pills use it.
    let lastStatus = 0;
    const live = () => route.value[0] === "overview" || route.value[0] === "system";
    every(
        2000,
        () => {
            lastStatus = Date.now();
            return pollStatus();
        },
        () => live() || Date.now() - lastStatus >= 5000,
    );
    every(4000, pollEvents);
    every(5000, pollHistory, () => route.value[0] === "overview");
    // The long ranges only change once per finished bucket (30 s for 1 h .. 10 min for 24 h): no need for more.
    every(
        15000,
        async () => {
            await pollHistoryLong();
            lastLong = Date.now(); // only once it came: a failed one is tried again in 15 s, not a bucket later
        },
        () =>
            route.value[0] === "overview" && chartRange.value !== "15m" && Date.now() - lastLong >= Math.max(15, RANGES[chartRange.value].bucket) * 1000 - 500,
    );
    every(4000, pollDevices, () => route.value[0] === "devices");
    every(
        2000,
        () => pollLog(),
        () => route.value[0] === "system",
    );
    every(5000, pollUsb, () => route.value[0] === "system");
    document.addEventListener("visibilitychange", () => {
        if (!quiet() && auth.value?.authed) {
            pollStatus().catch(() => undefined);
            pollEvents().catch(() => undefined);
        }
    });
}

export async function refreshAll() {
    await Promise.allSettled([pollStatus(), pollHistory(), pollEvents(), pollDevices(), loadConfig()]);
}

// ------------------------------------------------------------------ derived

/** A plain per-second column of the history (not the per-radio arrays). */
export type HistCol = Exclude<keyof History, "radios">;

/** Sum of the last n seconds of a history column. */
export function lastN(col: HistCol, n: number): number {
    const h = history.value;
    if (!h) return 0;
    const a = h[col];
    let s = 0;
    for (let i = Math.max(0, a.length - n); i < a.length; i++) s += a[i];
    return s;
}

export const delivery = computed(() => {
    const ok = lastN("ok", 300),
        fail = lastN("fail", 300);
    return {ok, fail, pct: ok + fail ? (ok / (ok + fail)) * 100 : null};
});

export const rttLastMinute = computed(() => {
    const h = history.value;
    if (!h) return {avg: null as number | null, max: 0};
    let s = 0,
        n = 0,
        max = 0;
    for (let i = Math.max(0, h.t.length - 60); i < h.t.length; i++) {
        if (h.rtt[i]) {
            s += h.rtt[i];
            n++;
        }
        max = Math.max(max, h.rttmax[i]);
    }
    return {avg: n ? s / n : null, max};
});

let rebootWait = false;
const REBOOT_GIVE_UP_MS = 3 * 60 * 1000;

/**
 * Wait for the bridge to come back after a reboot, then reload the page. moved is the address it comes back on when
 * that isn't this page's (a new static IP or hostname, "http://192.168.1.51/"): the page goes there once it answers.
 * Gives up after 3 minutes and says what to do.
 */
export function awaitReboot(note: string, moved?: string) {
    if (rebootWait) return;
    rebootWait = true;
    toast(note, "info", 60000);
    const t0 = Date.now();
    const answers = async (url: string, mode: RequestMode) => {
        try {
            const r = await fetch(url, {cache: "no-store", mode, signal: AbortSignal.timeout(3000)});
            return mode === "no-cors" || r.ok; // another address's answer can't be read, only that it came
        } catch {
            return false; // still down
        }
    };
    const poll = async () => {
        const up = Date.now() - t0 > 4000; // the reboot itself takes a moment: an answer before it is the old firmware
        if (up && (await answers("/api/state", "same-origin"))) {
            location.reload();
            return;
        }
        if (up && moved && (await answers(`${moved}api/state`, "no-cors"))) {
            location.href = moved;
            return;
        }
        if (Date.now() - t0 > REBOOT_GIVE_UP_MS) {
            rebootWait = false;
            toast(
                moved
                    ? `The bridge hasn't answered for 3 minutes. Try ${moved}, or check its power and network cable.`
                    : "The bridge hasn't answered for 3 minutes. Check its power and network cable, then reload this page.",
                "error",
                10 * 60 * 1000,
            );
            return;
        }
        setTimeout(poll, 1500);
    };
    setTimeout(poll, 3000);
}

/** Where a reboot will bring the bridge up, when its saved network settings move it off this page's address. */
export function movedTo(): string | undefined {
    const c = config.value;
    if (!c) return undefined;
    const here = location.hostname.toLowerCase();
    const isIp = /^\d+\.\d+\.\d+\.\d+$/.test(here);
    if (isIp && c.mode === "static" && c.ip && c.ip !== here) return `http://${c.ip}/`;
    // Opened by its own name (name.local, or a bare name from the router): a new hostname is where it comes back.
    const name = c.hostname?.toLowerCase();
    if (!isIp && name && here.endsWith(".local") && here !== `${name}.local`) return `http://${name}.local/`;
    if (!isIp && name && !here.includes(".") && here !== "localhost" && here !== name) return `http://${name}/`;
    return undefined;
}
