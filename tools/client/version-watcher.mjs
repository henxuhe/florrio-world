// Serialized into HTML pages so open tabs automatically pick up new deployments
// even when users do not manually refresh or when old CDN entries were cached.
export function installVersionWatcher(initialVersion) {
  if (!initialVersion || typeof initialVersion !== 'string') return;
  const endpoint = '/world/client-version';
  const storageKey = 'world_client_version_reload';
  const pollIntervalMs = 30_000;
  const visibilityThrottleMs = 5_000;
  const loopWindowMs = 5 * 60_000;
  const rapidWindowMs = 60_000;
  const maxAttemptsPerVersion = 2;

  window.__worldClientVersion = initialVersion;

  // Strip one-shot cache-busting query marker added by the second-attempt reload.
  try {
    const currentUrl = new URL(window.location.href);
    if (currentUrl.searchParams.has('__v')) {
      currentUrl.searchParams.delete('__v');
      window.history.replaceState(null, '', currentUrl.pathname + currentUrl.search + currentUrl.hash);
    }
  } catch {}

  let inFlight = false;
  let reloading = false;
  let lastCheckedAt = 0;

  function readReloadRecord() {
    try {
      const raw = window.sessionStorage.getItem(storageKey);
      if (!raw) return null;
      const parsed = JSON.parse(raw);
      if (parsed && typeof parsed.version === 'string' && Number.isFinite(parsed.count) &&
          Number.isFinite(parsed.at)) {
        return parsed;
      }
    } catch {}
    return null;
  }

  function writeReloadRecord(record) {
    try {
      window.sessionStorage.setItem(storageKey, JSON.stringify(record));
    } catch {}
  }

  function triggerReload(nextVersion) {
    if (reloading) return;
    const now = Date.now();
    const previous = readReloadRecord();
    const sameTarget = previous && previous.version === nextVersion && now - previous.at < loopWindowMs;
    const count = sameTarget ? previous.count : 0;
    if (count >= maxAttemptsPerVersion) return;
    reloading = true;
    writeReloadRecord({ version: nextVersion, count: count + 1, at: now });
    // First mismatch: plain reload (HTML is no-store, assets are ?v=<hash>).
    // Second mismatch within 60s (e.g. stubborn intermediate proxy): add one-shot ?__v=<next>.
    if (sameTarget && now - previous.at < rapidWindowMs) {
      const url = new URL(window.location.href);
      url.searchParams.set('__v', nextVersion);
      window.location.replace(url.href);
      return;
    }
    window.location.reload();
  }

  async function check(reason = 'poll') {
    if (reloading || inFlight) return false;
    const now = Date.now();
    if (reason === 'visibility' && now - lastCheckedAt < visibilityThrottleMs) return false;
    inFlight = true;
    lastCheckedAt = now;
    try {
      const response = await window.fetch(endpoint, {
        cache: 'no-store',
        credentials: 'omit',
        referrerPolicy: 'no-referrer',
      });
      if (!response.ok) return false;
      const payload = await response.json();
      const nextVersion = typeof payload?.version === 'string' ? payload.version.trim() : '';
      if (nextVersion && nextVersion !== initialVersion) {
        triggerReload(nextVersion);
        return true;
      }
    } catch {
      /* Ignore transient network errors while offline or restarting. */
    } finally {
      inFlight = false;
    }
    return false;
  }

  window.__worldCheckClientVersion = check;

  window.setInterval(() => {
    if (window.document.visibilityState === 'hidden') return;
    void check('poll');
  }, pollIntervalMs);

  window.document.addEventListener('visibilitychange', () => {
    if (window.document.visibilityState === 'visible') void check('visibility');
  });

  window.addEventListener('online', () => {
    void check('online');
  });
}
