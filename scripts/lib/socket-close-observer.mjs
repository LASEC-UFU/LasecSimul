// A paused Node readable may hide EOF behind an unread final peer packet.
// Drain probe traffic without destroying the socket or synthesizing closure.
// SPDX-License-Identifier: GPL-3.0-or-later
export function observeSocketClosure(socket) {
  const state = { closed: false, endSeen: false, receivedBytes: 0, error: undefined };
  socket.on("data", bytes => { state.receivedBytes += bytes.length; });
  socket.once("end", () => { state.endSeen = true; });
  socket.once("close", () => { state.closed = true; });
  socket.on("error", error => { state.error = error.code ?? String(error); });
  return state;
}
