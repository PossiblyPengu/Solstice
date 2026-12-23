import { useState, useEffect, FC } from "react";
import { DropdownItem, Field, PanelSection, PanelSectionRow, Spinner, staticClasses } from "@decky/ui";
import { definePlugin } from "@decky/api";
import { FaAdjust } from "react-icons/fa";
import backend from "./util/backend";
import { HostPanel } from "./components/HostPanel";
import { ClientPanel } from "./components/ClientPanel";

type Mode = "host" | "client";

const Content: FC = () => {
  const [mode, setMode] = useState<Mode | null>(null);

  useEffect(() => {
    backend.getSetting<Mode>("mode", "host").then((stored) => {
      setMode(stored === "client" ? "client" : "host");
    });
  }, []);

  if (mode === null) {
    return (
      <PanelSection>
        <PanelSectionRow>
          <Spinner style={{ width: 14, height: 14 }} />
        </PanelSectionRow>
      </PanelSection>
    );
  }

  return (
    <>
      <PanelSection title="Mode">
        <PanelSectionRow>
          <DropdownItem
            menuLabel={mode === "host" ? "Host — stream to other devices" : "Client — stream from my PC"}
            rgOptions={[
              { data: "host", label: "Host — stream to other devices" },
              { data: "client", label: "Client — stream from my PC" },
            ]}
            selectedOption={mode}
            onChange={async (option) => {
              const next: Mode = option.data === "client" ? "client" : "host";
              setMode(next);
              await backend.setSetting("mode", next);
            }}
          />
        </PanelSectionRow>
        <PanelSectionRow>
          <Field focusable={false} bottomSeparator="none">
            <span style={{ fontSize: "0.85em", opacity: 0.75 }}>
              {mode === "host"
                ? "Sunshine on this Deck streams it to Moonlight on other devices."
                : "Moonlight on this Deck streams from Sunshine on your PC."}
            </span>
          </Field>
        </PanelSectionRow>
      </PanelSection>
      {mode === "host" ? <HostPanel /> : <ClientPanel />}
    </>
  );
};

export default definePlugin(() => {
  return {
    name: "Solstice",
    titleView: <div className={staticClasses.Title}>Solstice</div>,
    content: <Content />,
    icon: <FaAdjust />,
  };
});
