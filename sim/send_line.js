// send_line.js : network test. Sends one text line to the QNX listener.
// Usage: node sim/send_line.js <target ip> [port] [line]
const net = require('net');

const host = process.argv[2];
const port = Number(process.argv[3] || 5555);
const line = process.argv[4] || 'DET 1 person 0.92 400';

if (!host) {
  console.log('Usage: node sim/send_line.js <target ip> [port] [line]');
  process.exit(1);
}

const socket = net.connect(port, host, () => {
  socket.end(line + '\n');
  console.log(`sent to ${host}:${port}: ${line}`);
});
socket.on('error', (err) => console.log('error:', err.message));
