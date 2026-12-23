import { FC, useEffect, useState } from "react";
import {
  ButtonItem,
  DropdownItem,
  Field,
  PanelSection,
  PanelSectionRow,
  Spinner,
  TextField,
  ToggleField,
  showModal,
} from "@decky/ui";
import backend from "../util/backend";
import { ensureShortcuts, launchShortcut, onShortcutEnded } from "../util/steam";
import { PcWebUiModal } from "./PcWebUiModal";

// The client (PC -> Deck) side. Solstice keeps Moonlight's own UI for pairing
// and browsing; this panel only saves the PC host, installs Moonlight, lists
// the apps a paired PC offers, and launches a stream through Steam so it runs
// in Game Mode the way a game in the library would.
export const ClientPanel: FC = () => {
  const [host, setHost] = useState<string>("");
  const [app, setApp] = useState<string>("Desktop");
  const [exclusive, setExclusive] = useState<boolean>(true);
  const [moonlightInstalled, setMoonlightInstalled] = useState<boolean | null>(null);
  const [scriptPath, setScriptPath] = useState<string | null>(null);
  const [apps, setApps] = useState<string[] | null>(null);
  const [isLoading, setIsLoading] = useState<boolean>(true);
  const [isInstalling, setIsInstalling] = useState<boolean>(false);
  const [isFindingApps, setIsFindingApps] = useState<boolean>(false);
  const [isBusy, setIsBusy] = useState<boolean>(false);
  const [message, setMessage] = useState<string | null>(null);

  useEffect(() => {
    const initialize = async () => {
      const [settings, installed, path] = await Promise.all([
        backend.getClientSettings(),
        backend.isMoonlightInstalled(),
        backend.getClientScriptPath(),
      ]);
      if (settings) {
        setHost(settings.host);
        setApp(settings.app);
        setExclusive(settings.exclusive);
      }
      setMoonlightInstalled(installed);
      setScriptPath(path);
      setIsLoading(false);
    };

    initialize();
  }, []);

  const saveSettings = async (exclusiveOverride?: boolean): Promise<boolean> => {
    const saved = await backend.setClientSettings(host, app, exclusiveOverride ?? exclusive);
    if (!saved) {
      setMessage("Could not save the PC settings.");
    }
    return saved;
  };

  const installMoonlight = async () => {
    setIsInstalling(true);
    setMessage(null);
    try {
      const installed = await backend.installMoonlight();
      setMoonlightInstalled(installed);
      setMessage(installed
        ? "Moonlight is installed."
        : "Could not install Moonlight. Check the network; if it keeps failing, try from Desktop Mode.");
    } finally {
      setIsInstalling(false);
    }
  };

  const findApps = async () => {
    const target = host.trim();
    if (!target) {
      setMessage("Enter your PC's address first.");
      return;
    }

    setIsFindingApps(true);
    setMessage(null);
    try {
      if (!(await saveSettings())) {
        return;
      }
      const found = await backend.listMoonlightApps(target);
      if (!found || found.length === 0) {
        setApps(null);
        setMessage("Could not get the app list. Make sure the PC is paired and its Sunshine server is running.");
        return;
      }
      setApps(found);
      const preferred = found.find((name) => name.toLowerCase() === app.trim().toLowerCase())
        ?? found.find((name) => name.toLowerCase() === "desktop")
        ?? found[0];
      setApp(preferred);
    } finally {
      setIsFindingApps(false);
    }
  };

  const openMoonlight = async () => {
    if (!scriptPath) {
      return;
    }

    setIsBusy(true);
    setMessage(null);
    try {
      const shortcuts = await ensureShortcuts(scriptPath);
      if (shortcuts.moonlight === null || !(await launchShortcut(shortcuts.moonlight))) {
        setMessage("Could not launch Moonlight. Try opening it from Desktop Mode once.");
      }
    } finally {
      setIsBusy(false);
    }
  };

  const streamFromPc = async () => {
    const target = host.trim();
    if (!target) {
      setMessage("Enter your PC's address first.");
      return;
    }
    if (!scriptPath) {
      return;
    }

    setIsBusy(true);
    setMessage(null);
    try {
      if (!(await saveSettings())) {
        return;
      }
      const shortcuts = await ensureShortcuts(scriptPath);
      if (shortcuts.stream === null) {
        setMessage("Could not add the stream shortcut to Steam.");
        return;
      }

      // On the same Deck both ends cannot usefully be active at once: a
      // client connected to this Deck's Sunshine would stream the Moonlight
      // window. Pause the host for the stream and bring it back afterwards.
      const wasHostRunning = await backend.isSunshineRunning();
      const pauseHost = exclusive && wasHostRunning;
      if (pauseHost) {
        await backend.stopSunshine();
      }

      const launched = await launchShortcut(shortcuts.stream);
      if (!launched) {
        if (pauseHost) {
          await backend.startSunshine();
        }
        setMessage("Could not start the stream from Steam.");
        return;
      }

      if (pauseHost) {
        onShortcutEnded(shortcuts.stream, async () => {
          await backend.startSunshine();
        });
      }
    } finally {
      setIsBusy(false);
    }
  };

  const statusText = isLoading
    ? "Checking..."
    : moonlightInstalled ? "Installed" : "Not installed";
  const canStream = !isLoading && moonlightInstalled === true && host.trim().length > 0 && !isBusy && !isInstalling;
  const pcUrl = host.trim() ? `https://${host.trim()}:47990` : null;

  return (
    <>
      <PanelSection title="Stream from my PC">
        <PanelSectionRow>
          <Field label="Moonlight" focusable={false} bottomSeparator="none">
            {isLoading
              ? <Spinner style={{ width: 14, height: 14 }} />
              : <span style={{ color: moonlightInstalled ? "#2eaa4f" : "orange" }}>{statusText}</span>}
          </Field>
          {!isLoading && !moonlightInstalled &&
            <ButtonItem layout="below" disabled={isInstalling} onClick={() => installMoonlight()}>
              {isInstalling ? "Installing Moonlight..." : "Install Moonlight"}
            </ButtonItem>
          }
        </PanelSectionRow>
        {message &&
          <PanelSectionRow>
            <Field focusable={false} bottomSeparator="none">
              <span style={{ color: "orange" }}>{message}</span>
            </Field>
          </PanelSectionRow>
        }
        {moonlightInstalled &&
          <PanelSectionRow>
            <div style={{ display: "contents" }}>
              <TextField
                label="PC address"
                description="Your PC's IP address or hostname, running Sunshine."
                value={host}
                onChange={(event) => setHost(event.target.value)}
              />
              <TextField
                label="App to stream"
                description="A Sunshine app name, for example Desktop."
                value={app}
                onChange={(event) => setApp(event.target.value)}
              />
              <ButtonItem layout="below" disabled={isFindingApps || isBusy || !host.trim()} onClick={() => findApps()}>
                {isFindingApps ? "Finding apps..." : "Find apps on PC"}
              </ButtonItem>
              {apps && apps.length > 0 &&
                <DropdownItem
                  menuLabel={app}
                  rgOptions={apps.map((name) => ({ data: name, label: name }))}
                  selectedOption={app}
                  onChange={(option) => setApp(String(option.data))}
                />
              }
            </div>
          </PanelSectionRow>
        }
      </PanelSection>

      {moonlightInstalled &&
        <PanelSection title="Start streaming">
          <PanelSectionRow>
            <div style={{ display: "contents" }}>
              <ButtonItem layout="below" disabled={!canStream} onClick={() => streamFromPc()}>
                {isBusy ? "Starting..." : `Stream ${app.trim() || "Desktop"} from PC`}
              </ButtonItem>
              <ButtonItem layout="below" disabled={isBusy || !scriptPath} onClick={() => openMoonlight()}>
                Open Moonlight (pair / browse)
              </ButtonItem>
              <ButtonItem
                layout="below"
                disabled={isBusy || !pcUrl}
                onClick={() => showModal(<PcWebUiModal host={host.trim()} />, window)}
              >
                Show PC Web UI & pairing help
              </ButtonItem>
            </div>
          </PanelSectionRow>
        </PanelSection>
      }

      {moonlightInstalled &&
        <PanelSection title="Deck improvements">
          <PanelSectionRow>
            <ToggleField
              label="Pause local host while streaming from my PC"
              description={exclusive
                ? "Stops Sunshine on this Deck while Moonlight streams, then starts it again when the stream ends."
                : undefined}
              checked={exclusive}
              onChange={async (value: boolean) => {
                setExclusive(value);
                await backend.setSetting("clientExclusive", value);
              }}
            />
          </PanelSectionRow>
        </PanelSection>
      }
    </>
  );
};
