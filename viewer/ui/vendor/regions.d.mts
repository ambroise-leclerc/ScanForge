export interface Region {
    x: number;
    y: number;
    width: number;
    height: number;
    kind: 'page' | 'scene';
}

export interface RegionDescription {
    viewportWidth: number;
    viewportHeight: number;
    /** An open menu or modal: the whole view is the page's. */
    modal: boolean;
    /** From the bottom to the top. */
    regions: Region[];
}

export interface CollectOptions {
    /** The elements of the page, `[data-webfront-region]` by default. */
    selector?: string;
    /** The menus and modals that take the whole view while they are shown. */
    modal?: string;
    viewport?: {offsetLeft: number; offsetTop: number; width: number; height: number} | null;
}

export function collectRegions(view?: Window, options?: CollectOptions): RegionDescription;

export interface RegionPublisher {
    /** Settles when the host accepted the page as the one of its view; rejects elsewhere, as in a system browser. */
    readonly ready: Promise<unknown>;
    refresh(): void;
    dispose(): void;
}

export interface RegionOptions extends CollectOptions {
    target?: Window;
    onError?: (error: unknown) => void;
}

export function publishRegions(
    webFront: {
        ready: PromiseLike<unknown>;
        cppFunction(name: string): (...args: any[]) => Promise<unknown>;
        onReconnect?(handler: () => void): () => void;
    },
    options?: RegionOptions): RegionPublisher;
