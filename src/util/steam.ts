import { sleep } from "@decky/ui";
import backend from "./backend";
import { LOG_TAG } from "./constants";

// @decky/ui names the return type of its RegisterFor* calls Unregisterable in
// its own declarations, but does not export it from the package root; this is
// the only bit of it we use.
interface Unregisterable {
  unregister(): void;
}

// Shortcut ids are persisted so a redeploy or reopening the panel reuses the
// same Steam shortcuts instead of piling up duplicates.
const STREAM_SHORTCUT_SETTING = "streamShortcutId";
const MOONLIGHT_SHORTCUT_SETTING = "moonlightShortcutId";

// MoonDeck's steam-utils (GPLv3) show the Steam APIs that work here. These
// functions are a trimmed version of that approach: a non-Steam shortcut runs
// /bin/bash on bin/stream.sh, and Steam launches it, so Moonlight gets the
// Game Mode session (and Gamescope) a plain subprocess from a Decky plugin
// would not.

interface AppStoreOverview {
  display_name: string;
  gameid: string;
  appid: number;
}

interface AppStore {
  m_mapApps: {
    get(appId: number): AppStoreOverview | undefined;
  };
}

export interface ShortcutIds {
  stream: number | null;
  moonlight: number | null;
}

function getAppStore(): AppStore | null {
  return (window as unknown as { appStore?: AppStore }).appStore ?? null;
}

function getAppOverview(appId: number): AppStoreOverview | null {
  return getAppStore()?.m_mapApps.get(appId) ?? null;
}

async function waitUntil(predicate: () => boolean, attempts = 12, delayMs = 250): Promise<boolean> {
  for (let attempt = 0; attempt < attempts; attempt++) {
    try {
      if (predicate()) return true;
    } catch (error) {
      console.error(LOG_TAG, "Shortcut wait predicate failed", error);
    }
    await sleep(delayMs);
  }
  return false;
}

interface ShortcutDetails {
  strDisplayName?: string;
  strLaunchOptions?: string;
}

async function waitForAppDetails(
  appId: number,
  predicate: (details: ShortcutDetails | null) => boolean,
): Promise<{ details: ShortcutDetails | null; ok: boolean }> {
  return await new Promise((resolve) => {
    let settled = false;
    let timeout: ReturnType<typeof setTimeout> | undefined;
    let registration: Unregisterable | undefined;
    let lastDetails: ShortcutDetails | null = null;

    const finish = (ok: boolean) => {
      if (settled) return;
      settled = true;
      if (timeout !== undefined) clearTimeout(timeout);
      registration?.unregister();
      resolve({ details: lastDetails, ok });
    };

    try {
      registration = SteamClient.Apps.RegisterForAppDetails(appId, (details) => {
        lastDetails = details && Object.keys(details).length > 0 ? details : null;
        if (predicate(lastDetails)) finish(true);
      });
      timeout = setTimeout(() => finish(false), 1500);
    } catch (error) {
      console.error(LOG_TAG, "Could not register for shortcut details", error);
      finish(false);
    }
  });
}

async function setLaunchOptions(appId: number, launchOptions: string): Promise<boolean> {
  const { details } = await waitForAppDetails(appId, (details) => details !== null);
  if (!details) {
    console.error(LOG_TAG, `Shortcut ${appId} does not exist`);
    return false;
  }
  if (details.strLaunchOptions === launchOptions) return true;

  try {
    SteamClient.Apps.SetAppLaunchOptions(appId, launchOptions);
    const { ok } = await waitForAppDetails(appId, (details) => details?.strLaunchOptions === launchOptions);
    if (!ok) console.error(LOG_TAG, `Could not set launch options for shortcut ${appId}`);
    return ok;
  } catch (error) {
    console.error(LOG_TAG, `Could not set launch options for shortcut ${appId}`, error);
    return false;
  }
}

async function ensureShortcut(
  appName: string,
  launchOptions: string,
  settingKey: string,
): Promise<number | null> {
  const stored = await backend.getSetting<number | null>(settingKey, null);
  if (typeof stored === "number") {
    const stillExists = getAppOverview(stored) !== null || getAppStore() === null;
    if (stillExists && (await setLaunchOptions(stored, launchOptions))) {
      return stored;
    }
  }

  if (!getAppStore()) {
    console.error(LOG_TAG, "Steam's app store is not available to add a shortcut");
    return null;
  }

  try {
    const appId = await SteamClient.Apps.AddShortcut(appName, "/bin/bash", "", "");
    if (typeof appId !== "number") {
      console.error(LOG_TAG, `Steam did not add the shortcut for ${appName}`);
      return null;
    }
    const appeared = await waitUntil(() => getAppOverview(appId) !== null);
    if (!appeared) {
      console.warn(LOG_TAG, `Shortcut ${appId} for ${appName} is slow to appear in the app store`);
    }
    if (!(await setLaunchOptions(appId, launchOptions))) {
      console.warn(LOG_TAG, `Launch options for ${appName} could not be confirmed`);
    }
    await backend.setSetting(settingKey, appId);
    return appId;
  } catch (error) {
    console.error(LOG_TAG, `Could not add the shortcut for ${appName}`, error);
    return null;
  }
}

/**
 * Make sure both Game Mode shortcuts exist and point at the current script.
 * Run this before every launch: it picks up a redeployed plugin path and
 * recreates a shortcut the user deleted from Steam.
 */
export async function ensureShortcuts(streamScriptPath: string): Promise<ShortcutIds> {
  const quotedScript = `"${streamScriptPath}"`;
  const stream = await ensureShortcut("Solstice Stream", quotedScript, STREAM_SHORTCUT_SETTING);
  const moonlight = await ensureShortcut(
    "Solstice Moonlight",
    `${quotedScript} gui`,
    MOONLIGHT_SHORTCUT_SETTING,
  );
  return { stream, moonlight };
}

/** Ask Steam to launch one of the shortcuts the way its own library would. */
export async function launchShortcut(appId: number): Promise<boolean> {
  const overview = getAppOverview(appId);
  if (!overview) {
    console.error(LOG_TAG, `Shortcut ${appId} is not in Steam's app store`);
    return false;
  }
  try {
    SteamClient.Apps.RunGame(overview.gameid, "", -1, 100);
    return true;
  } catch (error) {
    console.error(LOG_TAG, `Could not run shortcut ${appId}`, error);
    return false;
  }
}

/** Callback once the shortcut stops running (for example when Moonlight ends). */
export function onShortcutEnded(appId: number, callback: () => void): () => void {
  let registration: Unregisterable | null = null;
  const unregister = () => {
    if (registration !== null) {
      registration.unregister();
      registration = null;
    }
  };

  try {
    registration = SteamClient.GameSessions.RegisterForAppLifetimeNotifications((data) => {
      if (data.unAppID === appId && !data.bRunning) {
        unregister();
        callback();
      }
    });
    return unregister;
  } catch (error) {
    console.error(LOG_TAG, "Could not watch for the shortcut to end", error);
    return () => {};
  }
}
