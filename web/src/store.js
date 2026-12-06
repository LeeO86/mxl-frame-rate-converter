// Shared UI state: the converter status (WebSocket /api/v1/events, about three times a second,
// polled every 2 s while the socket is down), info, settings and readiness, and the actions
// every tab uses.
import { reactive } from "vue";
import { api, probe } from "./api.js";

export const live = reactive({
  info: null, // GET /api/v1/info
  status: null, // GET /api/v1/status, newest from the WebSocket
  config: null, // GET /api/v1/config
  ready: null, // GET /readyz
  connected: false,
  everConnected: false,
  error: "", // API unreachable
  actionError: "", // the last failed action (banner)
  notice: "", // the last action's result worth showing (banner)
});

/** Runs an action; a failure goes to the error banner. Returns the result (true for an empty answer), or undefined. */
export async function act(fn, notice = "") {
  try {
    const result = await fn();
    live.actionError = "";
    if (notice) live.notice = typeof notice === "function" ? notice(result) : notice;
    return result ?? true;
  } catch (e) {
    live.actionError = e.message;
    return undefined;
  }
}

export async function loadConfig() {
  live.config = await api.get("/api/v1/config");
}

/** One setting of GET /api/v1/config: { key, value, default, source, apply, editable }. */
export const setting = (key) => live.config?.settings?.find((s) => s.key === key);

let socket = null;
let pollTimer = null;
let slowTimer = null;
let stopped = false;

async function pollStatus() {
  try {
    live.status = await api.get("/api/v1/status");
    live.error = "";
  } catch (e) {
    live.error = `The converter does not answer: ${e.message}`;
  }
}

async function pollSlow() {
  live.ready = await probe("/readyz");
}

function connect() {
  if (stopped) return;
  const url = `${location.protocol === "https:" ? "wss" : "ws"}://${location.host}/api/v1/events`;
  socket = new WebSocket(url);
  socket.onopen = () => {
    live.connected = true;
    live.everConnected = true;
    live.error = "";
  };
  socket.onmessage = (e) => {
    try {
      live.status = JSON.parse(e.data);
    } catch {
      /* ignore a broken frame */
    }
  };
  socket.onclose = () => {
    live.connected = false;
    if (!stopped) setTimeout(connect, 1000);
  };
}

export async function startLive() {
  stopped = false;
  try {
    live.info = await api.get("/api/v1/info");
    await loadConfig();
  } catch (e) {
    live.error = `The converter does not answer: ${e.message}`;
  }
  await pollStatus();
  await pollSlow();
  connect();
  pollTimer = setInterval(() => {
    if (!live.connected) pollStatus();
  }, 2000);
  slowTimer = setInterval(pollSlow, 5000);
}

export function stopLive() {
  stopped = true;
  clearInterval(pollTimer);
  clearInterval(slowTimer);
  socket?.close();
}

/** PUT /api/v1/config with one key; tells when a restart is needed. */
export async function putSetting(key, value) {
  const r = await act(() => api.put("/api/v1/config", { [key]: value }), (res) =>
    res?.restart_required ? `${key} saved. It takes effect after a restart.` : `${key} saved.`,
  );
  if (r) await loadConfig();
  return r;
}
