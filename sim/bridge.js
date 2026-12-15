// bridge.js : relays lines between the browser page and the QNX referee.
//
//   browser  <-- WebSocket -->  bridge.js  <-- TCP port 5555 -->  referee (QNX)
//
// Browsers cannot open raw TCP sockets, so this small Node program does it.
// It also serves index.html, so open http://localhost:8080 after starting it.
//
// Usage: node bridge.js <referee ip> [referee port]
// Every DEC reply is logged to timing.log with the round trip time.
// The round trip includes Windows, Node and the network, which QNX does not
// control. The QNX measured decision time is the 4th field of each DEC line.

const http = require('http');
const fs = require('fs');
const path = require('path');
const net = require('net');
const { WebSocketServer } = require('ws');

const REFEREE_HOST = process.argv[2] || process.env.REFEREE_HOST;
const REFEREE_PORT = Number(process.argv[3] || 5555);
const WEB_PORT = 8080;

if (!REFEREE_HOST) {
  console.log('Usage: node bridge.js <referee ip> [referee port]');
  process.exit(1);
}

// ---------- web page and WebSocket ----------

// Serves only these files.
const FILES = {
  '/': ['index.html', 'text/html'],
  '/config.js': ['config.js', 'text/javascript'],
  '/demo.js': ['demo.js', 'text/javascript'],                          // scripted demo for the video
  '/results.json': ['../results/benchmark.json', 'application/json'],  // committed benchmark results
};
const server = http.createServer((req, res) => {
  const file = FILES[req.url.split('?')[0]];
  if (!file) { res.writeHead(404); res.end(); return; }
  res.writeHead(200, { 'Content-Type': file[1] });
  fs.createReadStream(path.join(__dirname, file[0])).pipe(res);
});
const wss = new WebSocketServer({ server });

function toBrowsers(line) {
  for (const client of wss.clients) {
    if (client.readyState === 1) client.send(line);
  }
}

// ---------- TCP connection to the referee ----------

let referee = null;
let pending = '';
const sentAt = new Map();   // DET seq -> time we forwarded it
const timingLog = fs.createWriteStream(path.join(__dirname, 'timing.log'), { flags: 'a' });

function connectReferee() {
  const sock = net.connect(REFEREE_PORT, REFEREE_HOST);
  sock.setNoDelay(true);
  sock.on('connect', () => {
    referee = sock;
    console.log(`connected to referee ${REFEREE_HOST}:${REFEREE_PORT}`);
    toBrowsers('BRIDGE referee_connected');
  });
  sock.on('data', (chunk) => {
    pending += chunk.toString();
    let nl;
    while ((nl = pending.indexOf('\n')) >= 0) {
      const line = pending.slice(0, nl).trim();
      pending = pending.slice(nl + 1);
      if (line) fromReferee(line);
    }
  });
  sock.on('error', (err) => console.log('referee error:', err.message));
  sock.on('close', () => {
    if (referee === sock) {
      referee = null;
      toBrowsers('BRIDGE referee_disconnected');
    }
    setTimeout(connectReferee, 2000);   // keep trying
  });
}

function fromReferee(line) {
  const parts = line.split(' ');
  if (parts[0] === 'DEC') {
    const seq = parts[1];
    const t0 = sentAt.get(seq);
    const roundTripMs = t0 ? (Number(process.hrtime.bigint() - t0) / 1e6).toFixed(2) : '';
    sentAt.delete(seq);
    timingLog.write(`${new Date().toISOString()} ${line} round_trip_ms=${roundTripMs}\n`);
    line += ` ${roundTripMs}`;   // the page shows the round trip too
  } else {
    timingLog.write(`${new Date().toISOString()} ${line}\n`);
  }
  console.log('<-', line);
  toBrowsers(line);
}

wss.on('connection', (ws) => {
  ws.send(referee ? 'BRIDGE referee_connected' : 'BRIDGE referee_disconnected');
  ws.on('message', (data) => {
    const line = data.toString().trim();
    if (!referee || !line) return;
    if (line.startsWith('DET ')) {
      sentAt.set(line.split(' ')[1], process.hrtime.bigint());
      console.log('->', line);
    }
    referee.write(line + '\n');
  });
});

server.listen(WEB_PORT, () => {
  console.log(`page: http://localhost:${WEB_PORT}`);
  connectReferee();
});
