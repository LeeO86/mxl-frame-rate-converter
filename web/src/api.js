// REST client for the converter API (README "API") and display helpers.

async function request(path, { method = "GET", body } = {}) {
  const headers = {};
  if (body !== undefined) headers["Content-Type"] = "application/json";
  const resp = await fetch(path, {
    method,
    headers,
    body: body === undefined ? undefined : typeof body === "string" ? body : JSON.stringify(body),
    cache: "no-store",
  });
  const raw = await resp.text();
  let data = raw;
  try {
    data = raw ? JSON.parse(raw) : null;
  } catch {
    data = raw;
  }
  if (!resp.ok) {
    const reason = data && typeof data === "object" ? data.error : String(data || "").slice(0, 200);
    throw new Error(reason || `HTTP ${resp.status}`);
  }
  return data;
}

export const api = {
  get: (path) => request(path),
  post: (path, body) => request(path, { method: "POST", body: body ?? {} }),
  put: (path, body) => request(path, { method: "PUT", body }),
};

/** HTTP status and JSON body of a probe (/livez, /readyz) without throwing; status 0 when it does not answer. */
export async function probe(path) {
  try {
    const resp = await fetch(path, { cache: "no-store" });
    let body = null;
    try {
      body = await resp.json();
    } catch {
      /* not JSON */
    }
    return { status: resp.status, body };
  } catch {
    return { status: 0, body: null };
  }
}

/** The first 8 characters of an id; the whole id goes into a title. */
export const shortId = (id) => (id ? String(id).slice(0, 8) : "–");

export function download(name, text, type = "application/json") {
  const url = URL.createObjectURL(new Blob([text], { type }));
  const a = document.createElement("a");
  a.href = url;
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

export const num = (v, digits = 0) => (Number.isFinite(v) ? Number(v).toFixed(digits) : "–");

/** Input states as pills (SPECIFICATION §2.2). */
export const INPUT_STATE = {
  running: { text: "running", kind: "ok" },
  holding: { text: "holding", kind: "warn" },
  waiting: { text: "waiting", kind: "warn" },
  not_routed: { text: "not routed", kind: "neutral" },
  no_signal: { text: "no signal", kind: "bad" },
  format_mismatch: { text: "format mismatch", kind: "bad" },
};

/** The output rates FRC_OUTPUT_RATE takes. */
export const RATES = ["23.98", "24", "25", "29.97", "30", "50", "59.94", "60"];
