export interface SunshineVersionInfo {
    current_version: string | null;
    // Set independently of update_version, which stays null when the remote
    // has no version string to offer. Key the update UI off this, not off it.
    update_available: boolean;
    update_version: string | null;
}

export interface WebUiInfo {
    ip: string | null;
    editing_ready: boolean;
}

// A pairing request a client has opened and that waits for its PIN
export interface PendingPairing {
    id: string;
    name: string;
    address: string;
}

// Settings of the client (PC -> Deck) side, kept by the backend
export interface ClientSettings {
    host: string;
    app: string;
    exclusive: boolean;
}

// Which preset a stream uses; "auto" follows Moonlight's own settings
export type StreamMode = "auto" | "handheld" | "docked";

// The stream settings handed to Moonlight's CLI for one preset
export interface StreamPreset {
    resolution: string;
    fps: number;
    // Kbps, as Moonlight's --bitrate takes it
    bitrate: number;
    videoCodec: string;
    hdr: boolean;
}

export interface StreamPresets {
    mode: StreamMode;
    presets: {
        handheld: StreamPreset;
        docked: StreamPreset;
    };
}

