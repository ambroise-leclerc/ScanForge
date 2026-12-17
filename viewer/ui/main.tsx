import {AnimatePresence, MotionConfig} from 'motion/react';
import {useEffect} from 'react';
import {createRoot} from 'react-dom/client';
import './style.css';
import {onFailure, toCloud, viewer} from './bridge';
import {Dock} from './components/Dock';
import {Gallery} from './components/Gallery';
import {Arrival, Flash, Help, Labels, Navigator, Toasts} from './components/Hud';
import {Island} from './components/Island';
import {accents, Sheets} from './components/Sheets';
import {onPanelsMoved, startGlass} from './glass';
import {change, currentFrame, get, noise, publishFrame, set, takePicture, toast, toggleSheet, toggleTour, useStore} from './store';
import {publishRegions} from './vendor/regions.mjs';

// What C++ calls in the page.
globalThis.scanforge = {
    onFrame: publishFrame,
    /// The numbers of the last frame, for a scenario (docs/CAPTURE.md).
    frame: () => Array.from(currentFrame()),
    change,
    onCloud: (values) => {
        const cloud = toCloud(values), before = get().cloud;
        if (before?.uri !== cloud.uri) {
            set({cloud, opening: null, hiddenClasses: noise});
            void viewer.settings().then((settings) => settings && set({settings}));
        } else set({cloud});
        if (cloud.uri && before?.uri !== cloud.uri) set({gallery: false});
    },
    onProgress: (stage: string, fraction: number) => { const {opening} = get(); if (opening) set({opening: {...opening, stage, fraction}}); },
    onError: (message: string) => { set({opening: null, gallery: !get().cloud?.uri}); toast('error', message); },
};
onFailure((message) => toast('error', message));

const held = new Set<string>();
const directions: Record<string, [number, number, number]> = {KeyW: [0, 1, 0], KeyS: [0, -1, 0], KeyA: [-1, 0, 0], KeyD: [1, 0, 0], KeyQ: [0, 0, -1], PageUp: [0, 0, 1], PageDown: [0, 0, -1]};
const walk = () => {
    const sum = [0, 0, 0];
    for (const code of held) directions[code].forEach((v, i) => { sum[i] += v; });
    void viewer.walk(sum[0], sum[1], sum[2]);
};
const keyDown = (e: KeyboardEvent) => {
    if (e.target instanceof HTMLInputElement || e.ctrlKey || e.metaKey || e.altKey) return;
    const s = get();
    if (e.key === 'Escape') {
        if (s.files) set({files: false});
        else if (s.help) set({help: false});
        else if (s.sheet) toggleSheet(s.sheet);
        else if (s.island) set({island: false});
        else if (s.gallery && s.cloud?.uri) set({gallery: false});
        else if (s.hidden) set({hidden: false});
        return;
    }
    if (s.gallery) return;
    if (directions[e.code]) {
        if (!held.has(e.code)) { held.add(e.code); walk(); }
        return;
    }
    if (e.repeat) return;
    const digit = /^Digit([1-8])$/.exec(e.code);
    if (digit) { const mode = s.cloud?.colourings[Number(digit[1]) - 1]; if (mode !== undefined) change({colour: mode}); return; }
    const actions: Record<string, () => void> = {
        Space: toggleTour, KeyE: () => set({gallery: true, sheet: null}), KeyM: () => toggleSheet('measure'), KeyP: () => void takePicture(), KeyO: () => void viewer.viewpoint('overview'), KeyC: () => toggleSheet('colours'),
        KeyL: () => toggleSheet('light'), KeyH: () => set({hidden: !s.hidden}), KeyF: () => { set({fullscreen: !s.fullscreen}); void viewer.fullscreen(!s.fullscreen); }, Backspace: () => void viewer.undoMeasure(),
    };
    if (actions[e.code]) { e.preventDefault(); actions[e.code](); }
};
addEventListener('keydown', keyDown);
addEventListener('keyup', (e) => { if (held.delete(e.code)) walk(); });
addEventListener('blur', () => { if (held.size) { held.clear(); walk(); } });
addEventListener('contextmenu', (e) => e.preventDefault());
addEventListener('dragover', (e) => e.preventDefault());

function App() {
    const gallery = useStore((s) => s.gallery), hidden = useStore((s) => s.hidden), cloud = useStore((s) => s.cloud), theme = useStore((s) => s.settings.theme);
    const ready = Boolean(cloud?.uri) && !gallery && !hidden;
    useEffect(() => { document.documentElement.style.setProperty('--accent', accents[theme]); }, [theme]);
    return <MotionConfig reducedMotion="user">
        <Arrival /><Labels />
        <AnimatePresence>{ready && <Navigator key="navigator" />}</AnimatePresence>
        <AnimatePresence>{ready && <Dock key="dock" />}</AnimatePresence>
        {ready && <Sheets />}
        {!hidden && <Island />}
        <AnimatePresence>{gallery && <Gallery key="gallery" />}</AnimatePresence>
        <Toasts /><Help /><Flash />
    </MotionConfig>;
}

const start = async () => {
    await globalThis.webFront.ready;
    const [device, places] = await Promise.all([viewer.attach(), viewer.catalogue()]);
    set({device: device ?? '', places});
    const regions = publishRegions(globalThis.webFront, {onError: (error) => console.warn(error)});
    onPanelsMoved(() => regions.refresh());
    startGlass();
};
createRoot(document.getElementById('root') ?? document.body.appendChild(document.createElement('div'))).render(<App />);
void start();
