import { defineConfig } from "vitest/config";

export default defineConfig({
  test: {
    environment: "edge-runtime",
    include: [
      "flags.convex.test.ts",
      "flagNotify.convex.test.ts",
      "assistantName.convex.test.ts",
      "devices.convex.test.ts",
      "memories.convex.test.ts",
      "threadTitle.convex.test.ts",
      "settings.convex.test.ts",
      "history.convex.test.ts",
      "favorites.convex.test.ts",
      "deskPin.convex.test.ts",
      "latency.convex.test.ts",
      "wifi.convex.test.ts",
      "appUtter.convex.test.ts",
    ],
    server: {
      deps: {
        inline: ["convex-test"],
      },
    },
  },
});
