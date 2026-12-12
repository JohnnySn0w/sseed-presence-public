import { BridgethingClient, type ConnectionState } from '@bridgething/client';
import { useEffect, useMemo, useState } from 'react';
import { daemonUrl } from './daemon';
import { parseFrame, readText, readVad, topicKind } from './tap';

// Consumes the server-side echo-tap-bridge (T-3712 pivot follow-up):
// mosquitto subscribes to echo/+/tap/{vad,stt_partial,stt} and re-emits each
// event as a JSON frame over ws://198.51.100.49:8788. Displays a big VAD
// activity ring + live partial transcript + last finalized utterance. Mic
// capture from the kiosk was retired: CrKey chromium stubs getUserMedia to
// unconditionally throw NotSupportedError.
//
// Frame parsing + untrusted-input guards live in ./tap.ts under tests.

const DEFAULT_FEED_URL = 'ws://198.51.100.49:8788';

type FeedState = 'unset' | 'connecting' | 'live' | 'retrying';

interface VadState {
  active: boolean;
  probability: number;
  at: number;
}

export default function App() {
  const client = useMemo(() => new BridgethingClient({ url: daemonUrl() }), []);
  const [conn, setConn] = useState<ConnectionState>(client.connectionState);
  const [feedUrl, setFeedUrl] = useState<string>(DEFAULT_FEED_URL);
  const [feed, setFeed] = useState<FeedState>('unset');
  const [vad, setVad] = useState<VadState>({ active: false, probability: 0, at: 0 });
  const [partial, setPartial] = useState<string>('');
  const [finalized, setFinalized] = useState<string>('');
  const [now, setNow] = useState(Date.now());

  useEffect(() => {
    const offConn = client.on(event => {
      if (event.type === 'open' || event.type === 'close' || event.type === 'connecting') {
        setConn(client.connectionState);
      }
    });
    const offConfig = client.config.onChanged(c => {
      if (c.key === 'feed_url') {
        const v = c.value?.trim() ?? '';
        setFeedUrl(v || DEFAULT_FEED_URL);
      }
    });
    client.config.get({ key: 'feed_url' }).then(r => {
      if (r.ok) {
        const v = r.response.value?.trim() ?? '';
        setFeedUrl(v || DEFAULT_FEED_URL);
      }
    });
    const tick = setInterval(() => setNow(Date.now()), 500);
    return () => {
      offConn();
      offConfig();
      clearInterval(tick);
    };
  }, [client]);

  useEffect(() => {
    if (conn !== 'open') {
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
      const frame = parseFrame(msg.frame.data);
      if (!frame) return;
      const kind = topicKind(frame.topic);
      if (kind === 'vad') {
        const { active, probability } = readVad(frame.payload);
        setVad({ active, probability, at: Date.now() });
      } else if (kind === 'stt_partial') {
        const text = readText(frame.payload, 'partial_text', 'text');
        if (text) setPartial(text);
      } else if (kind === 'stt') {
        const text = readText(frame.payload, 'text', 'transcript');
        if (text) {
          setFinalized(text);
          setPartial(''); // clear partials once a final lands
        }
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
      const r = await client.net.wsOpen({ connectionId: id, url: feedUrl, protocols: null, headers: null });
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

  // VAD ring pulses proportionally to probability. If nothing arrived recently,
  // dim it -- 5 s of silence collapses the ring to its idle look.
  const vadIsStale = vad.at === 0 || now - vad.at > 5000;
  const displayActive = !vadIsStale && vad.active;
  const displayProbability = vadIsStale ? 0 : vad.probability;
  // scale ring border thickness + glow with probability
  const ringBorder = 4 + Math.round(displayProbability * 12); // 4-16 px
  const ringColor = displayActive ? 'var(--color-accent)' : vadIsStale ? 'var(--color-muted)' : 'var(--color-dim)';
  const glow = displayActive ? `0 0 ${Math.round(20 + displayProbability * 40)}px ${ringColor}` : 'none';

  const clock = new Date(now).toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' });

  return (
    <div className="flex h-full w-full flex-col bg-bg px-10 py-6 text-off-white">
      <header className="flex items-center justify-between font-mono text-eyebrow tracking-[0.25em] text-dim uppercase">
        <span>sseed / mic</span>
        <span>{clock}</span>
      </header>

      <main className="flex flex-1 items-center gap-12 py-4">
        <div
          className="grid h-56 w-56 shrink-0 place-items-center rounded-full transition-all duration-150"
          style={{
            border: `${ringBorder}px solid ${ringColor}`,
            boxShadow: glow,
          }}>
          {/* an inner disc rather than a glyph -- Unicode ◉/◯ sit
              off-center due to their own metrics on the kiosk font
              (the operator). A styled div is centered by the grid
              and scales cleanly with probability. */}
          <div
            className="rounded-full transition-all duration-150"
            style={{
              width: displayActive ? `${40 + displayProbability * 60}%` : '30%',
              height: displayActive ? `${40 + displayProbability * 60}%` : '30%',
              background: displayActive ? ringColor : 'transparent',
              border: displayActive ? 'none' : `4px solid ${ringColor}`,
              opacity: displayActive ? 1 : 0.4,
            }}
          />
        </div>
        <div className="flex min-w-0 flex-1 flex-col gap-4">
          <div className="text-eyebrow font-mono uppercase tracking-[0.25em] text-dim">
            {displayActive ? `voice ${(displayProbability * 100).toFixed(0)}%` : vadIsStale ? 'idle' : 'quiet'}
          </div>
          <div className="min-h-24 text-screen-title leading-tight text-near">
            {partial || <span className="text-dim">listening...</span>}
          </div>
          {finalized && (
            <div className="border-l-4 border-dim pl-3 font-mono text-hint leading-tight text-soft">
              {finalized}
            </div>
          )}
        </div>
      </main>

      <footer className="font-mono text-hint text-dim">
        {conn !== 'open'
          ? `daemon ${conn}`
          : feed === 'live'
            ? `live: ${feedUrl}`
            : feed === 'retrying'
              ? `feed unreachable, retrying: ${feedUrl}`
              : `connecting: ${feedUrl}`}
      </footer>
    </div>
  );
}
