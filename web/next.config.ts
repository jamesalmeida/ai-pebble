import type { NextConfig } from "next";

// Public Convex deployment URLs (not secrets). Vercel builds can override
// with project env; these defaults keep a git-linked deploy working.
const convexUrl =
  process.env.NEXT_PUBLIC_CONVEX_URL ??
  "https://industrious-peacock-158.convex.cloud";
const convexSiteUrl =
  process.env.NEXT_PUBLIC_CONVEX_SITE_URL ??
  "https://industrious-peacock-158.convex.site";

const nextConfig: NextConfig = {
  env: {
    NEXT_PUBLIC_CONVEX_URL: convexUrl,
    NEXT_PUBLIC_CONVEX_SITE_URL: convexSiteUrl,
  },
};

export default nextConfig;
