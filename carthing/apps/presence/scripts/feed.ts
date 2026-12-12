// test presence feed: bun scripts/feed.ts [port]
// type a state (idle working thinking attention away error), optionally followed by a label, then enter.
// with no input for 10s it cycles through the states on its own.

const STATES = ['idle', 'working', 'thinking', 'attention', 'away', 'error'];
const port = Number(process.argv[2] ?? 8787);

let last = JSON.stringify({ state: 'idle', label: 'feed started', source: 'test-feed' });

const server = Bun.serve({
  port,
  hostname: '0.0.0.0',
  fetch(req, srv) {
    if (srv.upgrade(req)) return;
    return new Response('sseed presence test feed, connect over websocket\n');
  },
  websocket: {
    open(ws) {
      ws.subscribe('presence');
      ws.send(last);
      console.log('client connected');
    },
    message() {},
    close(ws) {
      ws.unsubscribe('presence');
      console.log('client disconnected');
    },
  },
});

function publish(state: string, label?: string, detail?: string) {
  last = JSON.stringify({ state, label, detail, source: 'test-feed' });
  server.publish('presence', last);
  console.log(`-> ${last}`);
}

console.log(`presence feed on ws://0.0.0.0:${port}`);
console.log(`states: ${STATES.join(' ')}`);

let idleTimer: ReturnType<typeof setInterval> | null = null;
let cycle = 0;
const armCycle = () => {
  if (idleTimer) clearInterval(idleTimer);
  idleTimer = setInterval(() => {
    cycle = (cycle + 1) % STATES.length;
    publish(STATES[cycle], 'auto cycle', 'no input for 10s');
  }, 10_000);
};
armCycle();

for await (const line of console) {
  const [state, ...rest] = line.trim().split(/\s+/);
  if (!state) continue;
  if (!STATES.includes(state)) {
    console.log(`unknown state "${state}"`);
    continue;
  }
  publish(state, rest.join(' ') || undefined);
  armCycle();
}
