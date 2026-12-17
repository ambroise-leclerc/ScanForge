// What the C++ side offers, with types. A structure crosses the bridge as the array of its fields (src/Host.cpp describes them).
interface Bridge {
    ready: Promise<unknown>;
    cppFunction(name: string): (...args: unknown[]) => Promise<any>;
    list(items: unknown[]): unknown;
}
declare global {
    var webFront: Bridge;
    var scanforge: Record<string, (...args: any[]) => unknown>;
}

export interface Place {
    id: string; title: string; place: string; description: string; uri: string; format: string; licence: string; thumbnail: string; points: number; tags: string[];
}
export interface FileEntry { name: string; path: string; directory: boolean; cloud: boolean; size: number }
export interface Cloud {
    name: string; title: string; format: string; crs: string; credit: string; uri: string; points: number;
    width: number; depth: number; height: number; lowest: number; parts: number; colourings: number[]; classes: [number, number][];
}
export interface Settings {
    colour: number; palette: number; theme: number; pointSize: number; shade: number; saturation: number; gamma: number; haze: number; tiltShift: number; glow: number;
    sliceLow: number; sliceHigh: number; rotation: number;
}
export const defaults: Settings = {
    colour: 0, palette: 4, theme: 0, pointSize: 1, shade: 0.75, saturation: 1, gamma: 1, haze: 0.12, tiltShift: 0, glow: 0.35, sliceLow: 0, sliceHigh: 1, rotation: 0,
};

const named = <T>(keys: (keyof T)[]) => (values: any[]) => Object.fromEntries(keys.map((key, i) => [key, values[i]])) as T;
const settingKeys = Object.keys(defaults) as (keyof Settings)[];
const toPlace = named<Place>(['id', 'title', 'place', 'description', 'uri', 'format', 'licence', 'thumbnail', 'points', 'tags']);
const toFile = named<FileEntry>(['name', 'path', 'directory', 'cloud', 'size']);
const cloudOf = named<Cloud>(['name', 'title', 'format', 'crs', 'credit', 'uri', 'points', 'width', 'depth', 'height', 'lowest', 'parts', 'colourings', 'classes']);
// A vector of numbers arrives as a typed array, whose map() only makes numbers.
export const toCloud = (values: any[]): Cloud => { const c = cloudOf(values); return {...c, colourings: Array.from(c.colourings), classes: Array.from(c.classes)}; };
export const toSettings = named<Settings>(settingKeys);

/// Where each number of a frame is: the fields of `Telemetry`, in order, then five numbers for each label.
export const T = {
    time: 0, fps: 1, gpu: 2, points: 3, cpu: 4, drawn: 5, resident: 6, nodes: 7, known: 8, loading: 9, waiting: 10, memory: 11, rate: 12, received: 13, cached: 14, samples: 15,
    yaw: 16, pitch: 17, distance: 18, metresPerPixel: 19, detail: 20, hover: 21, x: 22, y: 23, z: 24, width: 25, height: 26, budget: 27, flying: 28, progress: 29, state: 30,
    presented: 31, onScene: 32, labels: 33,
} as const;

let report: (message: string) => void = () => {};
export const onFailure = (handler: (message: string) => void) => { report = handler; };
const call = async <R = void>(name: string, ...args: unknown[]): Promise<R | undefined> => {
    try {
        return await globalThis.webFront.cppFunction(name)(...args) as R;
    } catch (error) {
        report(error instanceof Error ? error.message : String(error));
        return undefined;
    }
};

export const viewer = {
    attach: () => call<string>('viewer.attach'),
    catalogue: async () => ((await call<any[][]>('viewer.catalogue')) ?? []).map(toPlace),
    files: async (directory: string) => {
        const answer = await call<[string, any[][]]>('viewer.files', directory);
        return answer ? {directory: answer[0], files: answer[1].map(toFile)} : undefined;
    },
    settings: async () => { const s = await call<any[]>('viewer.settings'); return s && toSettings(s); },
    set: (settings: Settings) => call('viewer.set', settingKeys.map((key) => settings[key])),
    open: (uri: string, title = '') => call('viewer.open', uri, title),
    home: () => call('viewer.home'),
    hideClasses: (codes: number[]) => call('viewer.hideClasses', new Int32Array(codes)),
    panels: (values: Float32Array) => call('viewer.panels', values),
    walk: (right: number, ahead: number, up: number) => call('viewer.walk', right, ahead, up),
    viewpoint: (name: string) => call('viewer.viewpoint', name),
    tour: (playing: boolean) => call('viewer.tour', playing),
    measure: (tool: number) => call('viewer.measure', tool),
    clearMeasures: () => call('viewer.clearMeasures'),
    undoMeasure: () => call('viewer.undoMeasure'),
    budget: (millions: number) => call('viewer.budget', millions),
    picture: () => call<string>('viewer.picture'),
    fullscreen: (on: boolean) => call('viewer.fullscreen', on),
};
