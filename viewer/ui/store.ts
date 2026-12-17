import {useSyncExternalStore} from 'react';
import {type Cloud, defaults, type Place, type Settings, T, viewer} from './bridge';

/// The two classes of noise: hidden until asked for.
export const noise = [7, 18];
export type Sheet = 'colours' | 'light' | 'slice' | 'measure' | 'views' | null;
export interface Toast { id: number; kind: 'error' | 'picture' | 'info'; text: string }
export interface State {
    device: string; places: Place[]; cloud: Cloud | null; opening: {title: string; stage: string; fraction: number} | null;
    gallery: boolean; files: boolean; sheet: Sheet; island: boolean; help: boolean; hidden: boolean; touring: boolean; fullscreen: boolean;
    tool: number; settings: Settings; hiddenClasses: number[]; toasts: Toast[]; flash: number;
}
let state: State = {
    device: '', places: [], cloud: null, opening: null, gallery: true, files: false, sheet: null, island: false, help: false, hidden: false, touring: false, fullscreen: false,
    tool: 0, settings: defaults, hiddenClasses: noise, toasts: [], flash: 0,
};
const listeners = new Set<() => void>();
export const get = () => state;
export const set = (next: Partial<State>) => {
    state = {...state, ...next};
    for (const listener of listeners) listener();
};
const subscribe = (listener: () => void) => { listeners.add(listener); return () => { listeners.delete(listener); }; };
export const useStore = <R>(select: (state: State) => R): R => useSyncExternalStore(subscribe, () => select(state));

// The numbers of each frame do not go through React: whoever draws them listens here.
let frame: ArrayLike<number> = new Float64Array(T.labels);
const frameListeners = new Set<(frame: ArrayLike<number>) => void>();
export const currentFrame = () => frame;
export const onFrame = (listener: (frame: ArrayLike<number>) => void) => { frameListeners.add(listener); return () => { frameListeners.delete(listener); }; };
export const publishFrame = (next: ArrayLike<number>) => {
    frame = next;
    for (const listener of frameListeners) listener(next);
};

let toastId = 0;
export const toast = (kind: Toast['kind'], text: string) => {
    const id = ++toastId;
    set({toasts: [...state.toasts.slice(-2), {id, kind, text}]});
    setTimeout(() => set({toasts: state.toasts.filter((t) => t.id !== id)}), kind === 'error' ? 8000 : 4500);
};

// Sliders move faster than frames: the last value of each frame is sent.
let pending = 0;
export const change = (next: Partial<Settings>) => {
    set({settings: {...state.settings, ...next}});
    pending ||= requestAnimationFrame(() => { pending = 0; void viewer.set(state.settings); });
};
export const open = (uri: string, title = '') => {
    set({opening: {title: title || uri.replace(/[/\\]+$/, '').split(/[/\\]/).pop() || uri, stage: 'open', fraction: 0}, gallery: false, files: false, sheet: null, touring: false, tool: 0, hiddenClasses: noise});
    void viewer.measure(0);
    void viewer.open(uri, title);
};
export const setTool = (tool: number) => { set({tool}); void viewer.measure(tool); };
export const toggleSheet = (sheet: Exclude<Sheet, null>) => {
    const next = state.sheet === sheet ? null : sheet;
    if (state.sheet === 'measure' && state.tool) setTool(0);
    set({sheet: next});
    if (next === 'measure') setTool(1);
};
export const toggleTour = () => { const touring = !state.touring; set({touring, sheet: null}); void viewer.tour(touring); };
export const takePicture = async () => {
    const path = await viewer.picture();
    if (!path) return;
    set({flash: state.flash + 1});
    toast('picture', path);
};
