import { BridgethingClient, type ConnectionState } from '@bridgething/client';
import { useEffect, useMemo, useRef, useState } from 'react';
import { daemonUrl } from './daemon';
import {
  detailText,
  initialPresence,
  LOOK,
  nextFocusedSource,
  parsePresence,
  sourceKey,
  STATES,
  type Presence,
  type PresenceStateName,
} from './presence';

type FeedState = 'unset' | 'connecting' | 'live' | 'retrying';
type View = 'ring' | 'detail';

// per-source last-known frame cache (multi-persona generalization of the
// v0.1.0 "last good frame" cache) and the persisted knob-focus, so a reload
// comes back showing the same persona the user was last looking at
const SOURCES_KEY = 'presence-sources';
const FOCUS_KEY = 'presence-focus-source';

function isKnownState(value: unknown): value is PresenceStateName {
  return typeof value === 'string' && (STATES as readonly string[]).includes(value);
}

export default function App() {
  const client = useMemo(() => new BridgethingClient({ url: daemonUrl() }), []);
  const [conn, setConn] = useState<ConnectionState>(client.connectionState);
  const [feedUrl, setFeedUrl] = useState<string | null>(null);
  const [feed, setFeed] = useState<FeedState>('unset');
  const [presence, setPresence] = useState<Presence>(() => initialPresence(Date.now()));
  const [sources, setSources] = useState<Map<string, Presence>>(() => new Map());
  const [now, setNow] = useState(Date.now());
  const [view, setView] = useState<View>('ring');
  // the source the knob is currently pointed at. a ref, not state: nothing
  // renders directly off it (the header reads presence.source instead), so
  // there is nothing to gain from a re-render purely because focus moved
  const focusedSourceRef = useRef<string | null>(null);

  const focusOn = (source: string, entry: Presence) => {
    focusedSourceRef.current = source;
    client.store.put({ key: FOCUS_KEY, value: source });
    setPresence(entry);
  };

  useEffect(() => {
    const offConn = client.on(event => {
      if (event.type === 'open' || event.type === 'close' || event.type === 'connecting') {
        setConn(client.connectionState);
      }
    });
    const offConfig = client.config.onChanged(c => {
      if (c.key === 'feed_url') setFeedUrl(c.value?.trim() || null);
    });
    client.config.get({ key: 'feed_url' }).then(r => r.ok && setFeedUrl(r.response.value?.trim() || null));

    // both keys together, and in one batch: the sources restore needs to
    // know the persisted focus to decide what to show, so they must not
    // resolve independently (a lone SOURCES_KEY-first resolution would find
    // focusedSourceRef still empty and skip restoring a visible presence)
    Promise.all([client.store.get({ key: SOURCES_KEY }), client.store.get({ key: FOCUS_KEY })]).then(
      ([sourcesRes, focusRes]) => {
        let restored = new Map<string, Presence>();
        if (sourcesRes.ok && sourcesRes.response.value) {
          try {
            const parsed = JSON.parse(sourcesRes.response.value) as Record<string, Presence>;
            restored = new Map(Object.entries(parsed).filter(([, p]) => isKnownState(p?.state)));
          } catch {
            // corrupt local cache -- the untrusted-input discipline the wire
            // parser applies extends to our own persisted cache too
          }
        }
        if (restored.size > 0) setSources(restored);
        if (focusRes.ok && focusRes.response.value) focusedSourceRef.current = focusRes.response.value;
        const focus = focusedSourceRef.current;
        const restoredEntry = focus ? restored.get(focus) : undefined;
        if (restoredEntry) setPresence(restoredEntry);
      },
    );

    const tick = setInterval(() => setNow(Date.now()), 1000);
    return () => {
      offConn();
      offConfig();
      clearInterval(tick);
    };
  }, [client]);

  useEffect(() => {
    if (!feedUrl || conn !== 'open') {
      setFeed('unset');
      return;
    }
    let stopped = false;
    let connectionId: string | null = null;
    let retry: ReturnType<typeof setTimeout> | null = null;
    let backoffMs = 1000;

    const scheduleRetry = () => {
      if (stopped) return;
      setFeed('retrying');
      retry = setTimeout(open, backoffMs);
      backoffMs = Math.min(backoffMs * 2, 30_000);
    };

    const offMessage = client.net.onWsMessage(msg => {
      if (msg.connectionId !== connectionId || msg.frame.type !== 'text') return;
      const next = parsePresence(msg.frame.data, Date.now());
      if (!next) return;
      const key = sourceKey(next);

      setSources(prev => {
        const updated = new Map(prev).set(key, next);
        client.store.put({ key: SOURCES_KEY, value: JSON.stringify(Object.fromEntries(updated)) });
        return updated;
      });

      // first source ever seen wins the default focus, so the display lands
      // on agent_a (the emitter lists the one real signal first) with no
      // persona names hardcoded on the client side
      if (focusedSourceRef.current === null) {
        focusOn(key, next);
      } else if (focusedSourceRef.current === key) {
        setPresence(next);
      }
    });
    const offClosed = client.net.onWsClosed(msg => {
      if (msg.connectionId === connectionId) scheduleRetry();
    });
    const offError = client.net.onWsErrorEvent(msg => {
      if (msg.connectionId === connectionId) scheduleRetry();
    });

    async function open() {
      if (stopped) return;
      setFeed('connecting');
      const id = crypto.randomUUID();
      connectionId = id;
      const r = await client.net.wsOpen({ connectionId: id, url: feedUrl!, protocols: null, headers: null });
      if (stopped || connectionId !== id) return;
      if (r.ok) {
        backoffMs = 1000;
        setFeed('live');
      } else {
        scheduleRetry();
      }
    }
    open();

    return () => {
      stopped = true;
      if (retry) clearTimeout(retry);
      offMessage();
      offClosed();
      offError();
      if (connectionId) client.net.wsClose({ connectionId, code: 1000, reason: 'feed changed' });
    };
  }, [client, feedUrl, conn]);

  // no not-live control path: when the feed is unset / connecting / retrying,
  // the knob and presets are inert. A pre-first-frame display shows the
  // initialPresence placeholder (state=away, detail names the reason); once a
  // live frame has arrived it becomes the last-known and stays visible through
  // subsequent feed drops. Removed 2026-09-14 per the operator -- the
  // demo-cycle path was routinely mistriggered by stray knob turns during
  // retry gaps and made the display disagree with SSEED.

  // the knob switches which persona is shown among the cached sources. Runs
  // whenever there is more than one persona in the cache, regardless of the
  // live feed state (the operator: "let stale data live in the ui" -- a
  // daemon-connection drop shouldn't cost access to the last-known frames
  // from every seat, only the "is this current" freshness read that the
  // footer + updated-at row already convey).
  useEffect(() => {
    const known = Array.from(sources.keys());
    if (known.length === 0) return;
    let accumulated = 0;
    const onWheel = (e: WheelEvent) => {
      accumulated += e.deltaX;
      if (Math.abs(accumulated) < 60) return;
      const step = accumulated > 0 ? 1 : -1;
      accumulated = 0;
      const next = nextFocusedSource(known, focusedSourceRef.current, step);
      const entry = next ? sources.get(next) : undefined;
      if (next && entry) focusOn(next, entry);
    };
    window.addEventListener('wheel', onWheel);
    return () => window.removeEventListener('wheel', onWheel);
  }, [sources]);

  // the device's hardware back gesture; a no-op when already on the ring view
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key === 'Escape') setView('ring');
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);

  if (view === 'detail') {
    return <DetailView presence={presence} onBack={() => setView('ring')} />;
  }

  const look = LOOK[presence.state];
  const clock = new Date(now).toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' });

  return (
    <div className="flex h-full w-full flex-col bg-bg px-10 py-8 text-off-white">
      <header className="flex items-center justify-between font-mono text-eyebrow tracking-[0.25em] text-dim uppercase">
        <span>sseed{presence.source ? ` / ${presence.source}` : ''}</span>
        <span>{clock}</span>
      </header>

      <main className="flex flex-1 items-center gap-12">
        <button
          type="button"
          onClick={() => setView('detail')}
          className={`grid h-56 w-56 shrink-0 cursor-pointer place-items-center rounded-full border-4 text-8xl ${look.pulse ? 'animate-pulse' : ''}`}
          style={{ borderColor: look.color, color: look.color }}>
          {look.glyph}
        </button>
        <div className="flex min-w-0 flex-col gap-3">
          <div className="font-display text-7xl font-medium leading-none tracking-display" style={{ color: look.color }}>
            {presence.state}
          </div>
          {presence.label && <div className="truncate text-screen-title text-near">{presence.label}</div>}
          {presence.detail && <div className="line-clamp-2 text-title text-soft">{presence.detail}</div>}
        </div>
      </main>

      <footer className="flex items-center justify-between font-mono text-hint text-dim">
        <span>{footerText(conn, feed, feedUrl)}</span>
        {/* The operator: show the age even while the feed isn't live, so
            stale-data-in-ui is legible as stale rather than silent about
            when the current frame was captured. */}
        <span>{presence.at > 0 ? `updated ${ago(now - presence.at)}` : ''}</span>
      </footer>
    </div>
  );
}

// the whole screen is the tap-to-back target so there is no icon to hunt for;
// the header line still names the focused persona, since knob-scroll keeps
// switching focus while this view is open and a silent swap would be confusing
function DetailView({ presence, onBack }: { presence: Presence; onBack: () => void }) {
  return (
    <div className="flex h-full w-full cursor-pointer flex-col bg-bg px-10 py-8 text-off-white" onClick={onBack}>
      <header className="flex items-center justify-between font-mono text-eyebrow tracking-[0.25em] text-dim uppercase">
        <span>‹ back</span>
        <span>sseed{presence.source ? ` / ${presence.source}` : ''}</span>
      </header>
      <div className="mt-6 flex-1 overflow-hidden whitespace-pre-wrap font-mono text-title leading-relaxed text-near">
        {detailText(presence.recent_text)}
      </div>
    </div>
  );
}

function footerText(conn: ConnectionState, feed: FeedState, feedUrl: string | null): string {
  if (conn !== 'open') return `daemon ${conn}`;
  if (!feedUrl) return 'no feed url set in the app settings';
  if (feed === 'live') return `live: ${feedUrl}`;
  if (feed === 'retrying') return `feed unreachable, retrying: ${feedUrl}`;
  return `connecting: ${feedUrl}`;
}

function ago(ms: number): string {
  const s = Math.max(0, Math.round(ms / 1000));
  if (s < 60) return `${s}s ago`;
  const m = Math.round(s / 60);
  return m < 60 ? `${m}m ago` : `${Math.round(m / 60)}h ago`;
}
