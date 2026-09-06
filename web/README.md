# Parent web app

Next.js + Convex. Hosted on Vercel (GSV team, project `grok-pebble`, this directory is the app root). Convex is the database and the pebble’s HTTPS API.

## Run

```bash
cd web
npm install
npx convex dev          # first run: log in, create a project
# in another terminal:
npx convex env set XAI_API_KEY xai-...
npm run dev
```

Copy `web/.env.example` → `.env.local` (gitignored) and add `CONVEX_DEPLOYMENT` plus `FIRMWARE_PUBLISH_SECRET` (same as Convex env). A clone does not include this file — see the repo README **After cloning / new machine**. The pebble talks to `CONVEX_SITE_URL` (same deployment, `.convex.site`). Dev deployment: `industrious-peacock-158`. `XAI_API_KEY` is on that **dev** deployment only; Vercel is not required for the voice loop.

1. Open http://localhost:3000 and create a parent account.
2. Add a pebble. Prefer `python3 scripts/provision-pebble.py` over pasting the token onto the round screen. A real device also needs `pebble/secrets.h` (not `secrets.example.h`).
3. Kid holds BOOT to talk. Transcripts show up here in real time. Grok Voice speech-to-speech runs in Convex (`web/convex/xai.ts`), not on the toy.
