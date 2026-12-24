# Gadget bridge (standalone) — SUPERSEDED

> **Do not run this in production.** Per the owner's order (2026-12-23),
> all gadget serving lives inside the Nod server itself
> (`../nod-server/src/server/gadget.ts`, deployed in the `nod-server`
> image on the mini). This standalone bridge is kept only as the
> protocol reference and for its test suite. Nothing gadget-related
> runs on the home PC.

Zero-dependency Node service implementing the full gadget device protocol
so it can be developed and tested without touching the live Nod. The
production home for this logic is inside Nod — see `../nod-server/`.

Run:

```
node src/server.js            # listens on :4321 (PORT to override)
npm test                      # end-to-end protocol tests
```

Environment:

| Var | Meaning |
|---|---|
| `PORT` | listen port (default 4321) |
| `NOD_GADGET_OWNER_KEY` | owner key for web/owner endpoints (default `dev-owner-key` — change it) |
| `NOD_GADGET_STORE` | JSON store path (default `./data.json`) |
| `NOD_GADGET_NOD_URL` | base URL of the deployed Nod gadget module; when set, voice turns are forwarded to real Nod |
| `NOD_GADGET_NOD_TOKEN` | optional bearer token for that module |

Without `NOD_GADGET_NOD_URL`, voice turns are answered by a clearly
labelled local fallback (keyword routing mirrors the bots' jobs) so
pairing, the agent selector, approvals, task tracking and Find Me can be
exercised end-to-end. Raw-audio turns return 501 in that mode — real STT
is Nod's SpeechService, wired up by the in-Nod module.
