import {AnimatePresence, motion} from 'motion/react';
import {type ReactNode, useEffect, useRef, useState} from 'react';
import {defaults, T, viewer} from '../bridge';
import {Glass, soft, spring} from '../glass';
import {decimal, length, t} from '../i18n';
import * as Icon from '../icons';
import {change, currentFrame, set, setTool, type Sheet, useStore} from '../store';
import {Range, Slider} from './Controls';

export const palettes = [
    '#1B3A4B,#2F6B5E 10%,#6FA05A 28%,#C9BE7B 46%,#B98552 62%,#8C6A5D 80%,#fff', '#30123B,#4662D7,#36AAF9,#1AE4B6,#72FE5E,#C8EF34,#FABA39,#F66B19,#9E1010', '#440154,#3B528B,#21918C,#5EC962,#FDE725',
    '#10081F,#51127C,#B73779,#FC8961,#FCFDBF', '#0A1440,#0E5A8A 22%,#14B8A6 42%,#8BF0A8 60%,#FFD166 78%,#FF5D8F', '#0C0C0E,#FAFAFA', '#2B4C9B,#9CC4E4 35%,#F3EFE7,#F2A97B 65%,#A5202F', '#05060A,#3B1E6D 35%,#D7377E 60%,#FF9E4A 82%,#FFF3C4',
].map((stops) => `linear-gradient(90deg,${stops})`);
const classColours: Record<number, string> = {0: '#8A8F98', 1: '#9AA1AC', 2: '#B9926A', 3: '#9BD08A', 4: '#5DBB63', 5: '#2E8B57', 6: '#FF8A65', 7: '#FF2D55', 8: '#D4B483', 9: '#3FA9F5', 10: '#A0A7B4', 11: '#6E7683', 13: '#FFD54F', 14: '#FFC400',
    15: '#E0B0FF', 16: '#FFE082', 17: '#C792EA', 18: '#FF2D55', 64: '#F6C177', 65: '#7F5AF0', 66: '#56CFE1', 67: '#F28482'};
const modeLooks = ['conic-gradient(from 40deg,#7fb069,#c9b79c,#8fb8de,#e6e1c5,#7fb069)', '', 'linear-gradient(135deg,#111,#eee)', 'conic-gradient(#2E8B57 0 30%,#B9926A 0 62%,#FF8A65 0 84%,#3FA9F5 0)', 'linear-gradient(135deg,#8d99ae 35%,#36AAF9 0 60%,#FABA39 0)',
    'repeating-linear-gradient(115deg,#e07a5f 0 9px,#81b29a 0 18px,#f2cc8f 0 27px,#6d9dc5 0 36px)', 'linear-gradient(135deg,#440154,#21918C,#FDE725)', ''];
const themes = ['radial-gradient(circle at 50% 78%,#2b4d86,#0a1020 62%)', 'radial-gradient(circle at 50% 80%,#ff9d6c,#4a2a5c 70%)', 'linear-gradient(#4f86d6,#cfe1f2 70%,#8fa0ad 72%)', 'radial-gradient(circle at 35% 30%,#1c2a25,#020303 70%)', 'radial-gradient(circle at 60% 75%,#c0397f,#1a0b33 68%)'];
export const accents = ['#6fc3ff', '#ff9a5c', '#3d8bff', '#5cf2b8', '#ff6fb1'];

const Title = ({children, action}: {children: ReactNode; action?: ReactNode}) => <div className="sheet-title"><h2>{children}</h2>{action}</div>;

function Colours() {
    const {cloud, settings, hiddenClasses} = useStore((s) => s);
    if (!cloud) return null;
    const ramp = palettes[settings.palette];
    const toggle = (code: number) => {
        const next = hiddenClasses.includes(code) ? hiddenClasses.filter((c) => c !== code) : [...hiddenClasses, code];
        set({hiddenClasses: next});
        void viewer.hideClasses(next);
    };
    const classes = cloud.classes.filter(([, share]) => share > 0.0002).slice(0, 9);
    return <>
        <Title>{t.colours}</Title>
        <div className="modes">{cloud.colourings.map((mode, i) => <motion.button key={mode} id={`mode-${mode}`} aria-pressed={settings.colour === mode} className={settings.colour === mode ? 'on' : ''} whileHover={{y: -3}} whileTap={{scale: 0.93}}
            initial={{opacity: 0, y: 16, scale: 0.9}} animate={{opacity: 1, y: 0, scale: 1}} transition={{...spring, delay: 0.025 * i}} onClick={() => change({colour: mode})}>
            <span className="mode-look" style={{background: modeLooks[mode] || ramp.replace('90deg', '0deg')}}>{settings.colour === mode && <motion.i layoutId="mode-on" transition={spring} />}</span>{t.modes[mode]}</motion.button>)}</div>
        <AnimatePresence mode="popLayout" initial={false}>
            {(settings.colour === 1 || settings.colour === 7) && <motion.div key="ramps" className="ramps" initial={{opacity: 0, y: 12}} animate={{opacity: 1, y: 0}} exit={{opacity: 0}} transition={spring}>
                {palettes.map((p, i) => <motion.button key={i} id={`palette-${i}`} aria-label={t.palettes[i]} title={t.palettes[i]} aria-pressed={settings.palette === i} whileHover={{scaleY: 1.35}} whileTap={{scale: 0.94}} transition={spring} className={settings.palette === i ? 'on' : ''} style={{background: p}} onClick={() => change({palette: i})} />)}
            </motion.div>}
            {settings.colour === 3 && classes.length > 0 && <motion.ul key="classes" className="classes" initial={{opacity: 0, y: 12}} animate={{opacity: 1, y: 0}} exit={{opacity: 0}} transition={spring}>
                {classes.map(([code, share]) => { const off = hiddenClasses.includes(code); return <li key={code}><button id={`class-${code}`} aria-pressed={!off} className={off ? 'off' : ''} onClick={() => toggle(code)}>
                    <i style={{background: classColours[code] ?? '#aaa'}} /><span>{t.classes[code] ?? `${t.classN} ${code}`}</span><em style={{width: `${Math.sqrt(share) * 90}px`, background: classColours[code] ?? '#aaa'}} /><small>{decimal(share * 100, share < 0.01 ? 1 : 0)} %</small></button></li>; })}
            </motion.ul>}
        </AnimatePresence>
    </>;
}

function Light() {
    const {settings: s} = useStore((state) => state);
    return <>
        <Title action={<button id="light-reset" className="quiet" onClick={() => change({...defaults, colour: s.colour, palette: s.palette, sliceLow: s.sliceLow, sliceHigh: s.sliceHigh})}>{t.reset}</button>}>{t.light}</Title>
        <div className="orbs">{themes.map((look, i) => <motion.button key={i} id={`theme-${i}`} aria-label={t.themes[i]} aria-pressed={s.theme === i} whileHover={{scale: 1.12}} whileTap={{scale: 0.9}} transition={spring} onClick={() => change({theme: i})}>
            <span style={{background: look}}>{s.theme === i && <motion.i layoutId="orb" transition={spring} />}</span><small>{t.themes[i]}</small></motion.button>)}</div>
        <div className="sliders">
            <Slider id="relief" label={t.relief} value={s.shade} low={0} high={2} onChange={(shade) => change({shade})} />
            <Slider id="size" label={t.size} value={s.pointSize} low={0.3} high={2.5} show={(v) => `× ${decimal(v, 1)}`} onChange={(pointSize) => change({pointSize})} />
            <Slider id="miniature" label={t.miniature} value={s.tiltShift} low={0} high={1} onChange={(tiltShift) => change({tiltShift})} />
            <Slider id="saturation" label={t.saturation} value={s.saturation} low={0} high={2} onChange={(saturation) => change({saturation})} />
            <Slider id="haze" label={t.haze} value={s.haze} low={0} high={1} onChange={(haze) => change({haze})} />
            <Slider id="rotation" label={t.rotation} value={s.rotation} low={-20} high={20} show={(v) => `${decimal(v, 0)}°/s`} onChange={(v) => change({rotation: Math.abs(v) < 1 ? 0 : v})} />
        </div>
    </>;
}

function SliceSheet() {
    const {cloud, settings: s} = useStore((state) => state);
    const parts: [string, number, number][] = [[t.whole, 0, 1], [t.top, 0.6, 1], [t.middle, 0.3, 0.6], [t.ground, 0, 0.3]];
    return <>
        <Title>{t.slice}</Title>
        <div className="slice"><Range low={s.sliceLow} high={s.sliceHigh} background={palettes[s.palette].replace('90deg', '0deg')} onChange={(sliceLow, sliceHigh) => change({sliceLow, sliceHigh})} />
            <div className="slice-side"><p>{t.sliceHint}</p>{parts.map(([name, low, high]) => <motion.button key={name} className="chip" whileTap={{scale: 0.95}} onClick={() => change({sliceLow: low, sliceHigh: high})}>{name}</motion.button>)}
                <output>{cloud ? length((s.sliceHigh - s.sliceLow) * cloud.height) : ''}</output></div></div>
    </>;
}

function MeasureSheet() {
    const tool = useStore((s) => s.tool);
    return <>
        <Title action={<div className="row"><button className="round" id="measure-undo" aria-label={t.undo} onClick={() => void viewer.undoMeasure()}><Icon.Undo size={18} /></button><button className="round" id="measure-clear" aria-label={t.clear} onClick={() => void viewer.clearMeasures()}><Icon.Trash size={18} /></button></div>}>{t.measure}</Title>
        <div className="segments">{[t.distance, t.heightTool].map((name, i) => <button key={name} id={`tool-${i + 1}`} aria-pressed={tool === i + 1} onClick={() => setTool(i + 1)}>{tool === i + 1 && <motion.i layoutId="segment" transition={spring} />}<span>{name}</span></button>)}</div>
        <p className="hint">{tool === 2 ? t.heightHint : t.measureHint}</p>
    </>;
}

function ViewsSheet() {
    const [budget, setBudget] = useState(() => currentFrame()[T.budget] / 1e6 || 100);
    const views: [string, string][] = [['overview', t.overview], ['all', t.all], ['top', t.above], ['north', t.north], ['low', t.low]];
    return <>
        <Title action={<button className="round" id="help" aria-label={t.help} onClick={() => set({help: true, sheet: null})}><Icon.Help size={18} /></button>}>{t.views}</Title>
        <div className="chips">{views.map(([name, label]) => <motion.button key={name} id={`view-${name}`} className="chip" whileHover={{y: -2}} whileTap={{scale: 0.94}} onClick={() => void viewer.viewpoint(name)}>{label}</motion.button>)}</div>
        <Slider id="budget" label={t.budget} value={Math.sqrt(budget)} low={2} high={22} show={(v) => `${Math.round(v * v)} ${t.million}`} onChange={(v) => { setBudget(v * v); void viewer.budget(v * v); }} />
    </>;
}

const sheets: Record<Exclude<Sheet, null>, () => ReactNode> = {colours: Colours, light: Light, slice: SliceSheet, measure: MeasureSheet, views: ViewsSheet};

/// One panel above the dock, that changes its shape to what it holds.
export function Sheets() {
    const sheet = useStore((s) => s.sheet);
    const content = useRef<HTMLDivElement>(null);
    const [height, setHeight] = useState(0);
    useEffect(() => {
        if (!content.current) return;
        const watch = new ResizeObserver(([entry]) => setHeight(entry.contentRect.height));
        watch.observe(content.current);
        return () => watch.disconnect();
    }, [sheet]);
    const Content = sheet && sheets[sheet];
    return <AnimatePresence>
        {Content && <Glass key="sheet" radius={32} className="sheet" refraction={30} initial={{opacity: 0, y: 46, scale: 0.92}} animate={{opacity: 1, y: 0, scale: 1, height: height + 44}} exit={{opacity: 0, y: 40, scale: 0.94}} transition={soft}>
            <AnimatePresence mode="popLayout" initial={false}>
                <motion.div key={sheet} ref={content} className="sheet-content" initial={{opacity: 0, x: 26, filter: 'blur(8px)'}} animate={{opacity: 1, x: 0, filter: 'blur(0px)'}} exit={{opacity: 0, x: -26, filter: 'blur(8px)'}} transition={spring}><Content /></motion.div>
            </AnimatePresence>
        </Glass>}
    </AnimatePresence>;
}
