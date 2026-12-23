'use strict';

const TIMEOUT_MS = 20000;

// AbortSignal.timeout() is missing on phones still in use (iOS 15). The timer
// also covers the body, so it returns the text and not the response.
async function request(path, options) {
  const abort = new AbortController();
  const timer = setTimeout(() => abort.abort(), TIMEOUT_MS);
  try {
    const res = await fetch(path, { ...options, signal: abort.signal });
    return { ok: res.ok, status: res.status, text: await res.text() };
  } finally {
    clearTimeout(timer);
  }
}
