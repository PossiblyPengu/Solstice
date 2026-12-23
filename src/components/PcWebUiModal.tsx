import { FC } from "react";
import { DialogButton, ModalRoot } from "@decky/ui";
import { QRCodeSVG } from "qrcode.react";

const WEB_UI_PORT = 47990;

/**
 * The PC's Sunshine Web UI is what shows its PIN page and its pairing
 * controls. Show the address and a QR code so another device on the network
 * can open it without typing.
 */
export const PcWebUiModal: FC<{
    host: string;
    closeModal?: () => void;
}> = ({ host, closeModal }) => {
    const url = `https://${host}:${WEB_UI_PORT}`;

    return (
      <ModalRoot onCancel={closeModal}>
        <div style={{ display: "flex", alignItems: "center", gap: "1.2em" }}>
          {/* The white padding keeps the quiet zone scanners need, independent of theme */}
          <div style={{ background: "#ffffff", padding: "0.8em", lineHeight: 0, borderRadius: "0.4em", flexShrink: 0 }}>
            <QRCodeSVG value={url} size={140} bgColor="#ffffff" fgColor="#000000" />
          </div>
          <div style={{ display: "flex", flexDirection: "column", gap: "0.6em" }}>
            <span>Open your PC's Sunshine Web UI in a browser on another device on the same network:</span>
            <span style={{ fontWeight: 600, fontSize: "1.1em", userSelect: "text", overflowWrap: "anywhere" }}>{url}</span>
            <span style={{ fontSize: "0.9em", opacity: 0.8 }}>
              Your browser will warn about the certificate - choose to proceed anyway.
            </span>
            <span style={{ fontSize: "0.9em", opacity: 0.8 }}>
              To pair this Deck: open Moonlight here and select your PC. It shows a PIN.
              Enter that PIN in your PC's Sunshine Web UI under PIN.
            </span>
          </div>
        </div>
        <DialogButton style={{ marginTop: "1em" }} onClick={() => { closeModal?.(); }}>Close</DialogButton>
      </ModalRoot>
    );
};
