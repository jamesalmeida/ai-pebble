/* eslint-disable */
/**
 * Generated `api` utility.
 *
 * THIS CODE IS AUTOMATICALLY GENERATED.
 *
 * To regenerate, run `npx convex dev`.
 * @module
 */

import type * as assistantName from "../assistantName.js";
import type * as auth from "../auth.js";
import type * as childName from "../childName.js";
import type * as deskPin from "../deskPin.js";
import type * as deskPinLib from "../deskPinLib.js";
import type * as deviceInternal from "../deviceInternal.js";
import type * as deviceLevels from "../deviceLevels.js";
import type * as devices from "../devices.js";
import type * as favoriteReplay from "../favoriteReplay.js";
import type * as favorites from "../favorites.js";
import type * as firmware from "../firmware.js";
import type * as flag from "../flag.js";
import type * as flagNotify from "../flagNotify.js";
import type * as flagNotifyLib from "../flagNotifyLib.js";
import type * as historyExport from "../historyExport.js";
import type * as historyFilter from "../historyFilter.js";
import type * as http from "../http.js";
import type * as imaAdpcm from "../imaAdpcm.js";
import type * as latency from "../latency.js";
import type * as latencyLib from "../latencyLib.js";
import type * as lib from "../lib.js";
import type * as memories from "../memories.js";
import type * as memory from "../memory.js";
import type * as messages from "../messages.js";
import type * as pcmResample from "../pcmResample.js";
import type * as quietHours from "../quietHours.js";
import type * as settings from "../settings.js";
import type * as threadTitle from "../threadTitle.js";
import type * as utterStream from "../utterStream.js";
import type * as utterStreamStore from "../utterStreamStore.js";
import type * as voiceCatalog from "../voiceCatalog.js";
import type * as wifi from "../wifi.js";
import type * as wifiPriority from "../wifiPriority.js";
import type * as wifiReport from "../wifiReport.js";
import type * as xai from "../xai.js";

import type {
  ApiFromModules,
  FilterApi,
  FunctionReference,
} from "convex/server";

declare const fullApi: ApiFromModules<{
  assistantName: typeof assistantName;
  auth: typeof auth;
  childName: typeof childName;
  deskPin: typeof deskPin;
  deskPinLib: typeof deskPinLib;
  deviceInternal: typeof deviceInternal;
  deviceLevels: typeof deviceLevels;
  devices: typeof devices;
  favoriteReplay: typeof favoriteReplay;
  favorites: typeof favorites;
  firmware: typeof firmware;
  flag: typeof flag;
  flagNotify: typeof flagNotify;
  flagNotifyLib: typeof flagNotifyLib;
  historyExport: typeof historyExport;
  historyFilter: typeof historyFilter;
  http: typeof http;
  imaAdpcm: typeof imaAdpcm;
  latency: typeof latency;
  latencyLib: typeof latencyLib;
  lib: typeof lib;
  memories: typeof memories;
  memory: typeof memory;
  messages: typeof messages;
  pcmResample: typeof pcmResample;
  quietHours: typeof quietHours;
  settings: typeof settings;
  threadTitle: typeof threadTitle;
  utterStream: typeof utterStream;
  utterStreamStore: typeof utterStreamStore;
  voiceCatalog: typeof voiceCatalog;
  wifi: typeof wifi;
  wifiPriority: typeof wifiPriority;
  wifiReport: typeof wifiReport;
  xai: typeof xai;
}>;

/**
 * A utility for referencing Convex functions in your app's public API.
 *
 * Usage:
 * ```js
 * const myFunctionReference = api.myModule.myFunction;
 * ```
 */
export declare const api: FilterApi<
  typeof fullApi,
  FunctionReference<any, "public">
>;

/**
 * A utility for referencing Convex functions in your app's internal API.
 *
 * Usage:
 * ```js
 * const myFunctionReference = internal.myModule.myFunction;
 * ```
 */
export declare const internal: FilterApi<
  typeof fullApi,
  FunctionReference<any, "internal">
>;

export declare const components: {};
