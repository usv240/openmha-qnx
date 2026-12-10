# hearing-panel

The wearer's and the lab's web page, served by the QNX target itself.

- [`hearing-panel.c`](hearing-panel.c): a small HTTP server (port 8080, one connection at a time, 2 s
  socket timeouts). `GET /` serves the page, `GET /api/state` returns the chain's state as JSON, and the
  `POST /api/...` routes each write one line to `/dev/mha`. The reply, or the refusal, goes back to the
  page word for word.
- [`index.html`](index.html): the page, a single file with no scripts or fonts from the network. It
  polls `/api/state` four times a second.

In the image it is an SLM component ([`hearing-panel-run.sh`](../target/hearing-panel-run.sh)): uid
1504, priority 10, and type `panel_t` on the `SECPOL=secure` image. With the QEMU launchers in
[`host/`](../host), open http://127.0.0.1:8080 on the host.

Build by hand: `qcc -Vgcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -o hearing-panel hearing-panel.c -lsocket`
(`scripts/40-sound.sh` does this).

The design is in [docs/architecture.md](../docs/architecture.md#the-panel-a-web-page-that-is-one-more-client).
